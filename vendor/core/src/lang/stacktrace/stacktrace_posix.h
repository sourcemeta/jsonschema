#ifndef SOURCEMETA_CORE_STACKTRACE_POSIX_H_
#define SOURCEMETA_CORE_STACKTRACE_POSIX_H_

#include <sourcemeta/core/stacktrace.h>

#include <dlfcn.h>        // dladdr, Dl_info
#include <sys/ucontext.h> // ucontext_t
#include <unistd.h>       // write, getpid, STDERR_FILENO
#include <unwind.h>       // _Unwind_*, _URC_*

#include <array>            // std::array
#include <atomic>           // std::atomic
#include <csignal>          // sigaction, struct sigaction, SIG*, raise,
                            // sigaltstack, stack_t, SA_ONSTACK
#include <cstddef>          // std::size_t
#include <cstdint>          // std::uintptr_t
#include <cstring>          // std::strlen
#include <initializer_list> // std::initializer_list

namespace {

constexpr int MAXIMUM_FRAMES{128};
constexpr std::size_t HEX_BUFFER_SIZE{2 + (sizeof(std::uintptr_t) * 2)};
constexpr std::size_t DECIMAL_BUFFER_SIZE{24};

auto raw_write(int file_descriptor, const char *data, std::size_t size)
    -> void {
  [[maybe_unused]] const auto result{::write(file_descriptor, data, size)};
}

auto write_text(int file_descriptor, const char *text) -> void {
  raw_write(file_descriptor, text, std::strlen(text));
}

auto write_hex(int file_descriptor, std::uintptr_t value) -> void {
  constexpr const char *DIGITS{"0123456789abcdef"};
  std::array<char, HEX_BUFFER_SIZE> buffer{{'0', 'x'}};
  std::size_t index{2};
  if (value == 0) {
    buffer[index++] = '0';
  } else {
    std::array<char, sizeof(std::uintptr_t) * 2> temporary{};
    std::size_t length{0};
    while (value != 0) {
      temporary[length++] = DIGITS[value & 0xF];
      value >>= 4;
    }
    while (length > 0) {
      buffer[index++] = temporary[--length];
    }
  }
  raw_write(file_descriptor, buffer.data(), index);
}

auto write_decimal(int file_descriptor, unsigned long value) -> void {
  std::array<char, DECIMAL_BUFFER_SIZE> buffer{};
  std::size_t length{0};
  if (value == 0) {
    buffer[length++] = '0';
  } else {
    std::array<char, DECIMAL_BUFFER_SIZE> temporary{};
    std::size_t temporary_length{0};
    while (value != 0) {
      temporary[temporary_length++] = static_cast<char>('0' + (value % 10));
      value /= 10;
    }
    while (temporary_length > 0) {
      buffer[length++] = temporary[--temporary_length];
    }
  }
  raw_write(file_descriptor, buffer.data(), length);
}

auto write_frame(int file_descriptor, int frame_index, void *address) -> void {
  Dl_info information{};
  const int resolved{::dladdr(address, &information)};

  write_text(file_descriptor, "#");
  write_decimal(file_descriptor, static_cast<unsigned long>(frame_index));
  write_text(file_descriptor, " ");
  write_hex(file_descriptor, reinterpret_cast<std::uintptr_t>(address));
  write_text(file_descriptor, " ");

  const char *symbol_name{(resolved != 0 && information.dli_sname != nullptr)
                              ? information.dli_sname
                              : "<unknown>"};
  write_text(file_descriptor, symbol_name);

  if (resolved != 0 && information.dli_saddr != nullptr) {
    // Subtract as integers. Pointer subtraction across unrelated objects is
    // undefined behavior in C++
    const auto offset{reinterpret_cast<std::uintptr_t>(address) -
                      reinterpret_cast<std::uintptr_t>(information.dli_saddr)};
    write_text(file_descriptor, " +");
    write_hex(file_descriptor, offset);
  }

  if (resolved != 0 && information.dli_fname != nullptr) {
    write_text(file_descriptor, "\n  in ");
    write_text(file_descriptor, information.dli_fname);
  }
  write_text(file_descriptor, "\n");
}

struct FrameBuffer {
  std::array<void *, MAXIMUM_FRAMES> frames{};
  int count{0};
};

auto collect_frame(_Unwind_Context *context, void *argument)
    -> _Unwind_Reason_Code {
  auto *buffer{static_cast<FrameBuffer *>(argument)};
  const auto program_counter{_Unwind_GetIP(context)};
  if (program_counter == 0) {
    return _URC_END_OF_STACK;
  }

  const auto index{static_cast<std::size_t>(buffer->count)};
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  buffer->frames[index] = reinterpret_cast<void *>(program_counter);
  buffer->count = buffer->count + 1;
  return buffer->count == MAXIMUM_FRAMES ? _URC_NORMAL_STOP : _URC_NO_REASON;
}

// We walk the stack through the unwinder that the C++ exception machinery
// already links in on every platform, rather than through `<execinfo.h>`. The
// latter is a GNU extension that musl based systems like Alpine Linux do not
// ship, and where it does exist it is implemented on top of this same unwinder
__attribute__((noinline)) auto write_backtrace(int file_descriptor,
                                               int frames_to_skip,
                                               void *crash_pc = nullptr)
    -> void {
  FrameBuffer buffer{};
  _Unwind_Backtrace(&collect_frame, &buffer);

  int frame_index{0};
  void *suppress_saddr{nullptr};
  if (crash_pc != nullptr) {
    write_frame(file_descriptor, frame_index, crash_pc);
    frame_index = frame_index + 1;
    Dl_info crash_information{};
    if (::dladdr(crash_pc, &crash_information) != 0 &&
        crash_information.dli_saddr != nullptr) {
      suppress_saddr = crash_information.dli_saddr;
    }
  }

  for (int index{frames_to_skip}; index < buffer.count; ++index) {
    void *address{buffer.frames[static_cast<std::size_t>(index)]};
    if (suppress_saddr != nullptr) {
      Dl_info frame_information{};
      if (::dladdr(address, &frame_information) != 0 &&
          frame_information.dli_saddr == suppress_saddr) {
        suppress_saddr = nullptr;
        continue;
      }
    }
    write_frame(file_descriptor, frame_index, address);
    frame_index = frame_index + 1;
  }
}

auto extract_crash_pc(void *context) -> void * {
  if (context == nullptr) {
    return nullptr;
  }
  [[maybe_unused]] const auto *user_context{
      static_cast<const ucontext_t *>(context)};
  std::uintptr_t program_counter{0};
#if defined(__APPLE__) && defined(__aarch64__)
  program_counter = user_context->uc_mcontext->__ss.__pc;
#elif defined(__APPLE__) && defined(__x86_64__)
  program_counter = user_context->uc_mcontext->__ss.__rip;
#elif defined(__linux__) && defined(__aarch64__)
  program_counter = user_context->uc_mcontext.pc;
#elif defined(__linux__) && defined(__x86_64__)
  program_counter =
      static_cast<std::uintptr_t>(user_context->uc_mcontext.gregs[REG_RIP]);
#endif
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  return reinterpret_cast<void *>(program_counter);
}

constexpr const char *SEPARATOR{"========================================"
                                "========================================\n"};

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
std::atomic<bool> crash_handler_installed{false};

// A stack-overflow fault arrives on an already-exhausted stack, so the handler
// must run on a separate region to be able to produce a trace. This is sized
// generously to leave room for the backtrace machinery
constexpr std::size_t ALTERNATE_STACK_SIZE{1 << 16};
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
alignas(16) std::array<unsigned char, ALTERNATE_STACK_SIZE> alternate_stack{};

} // namespace

// NOTE: `_Unwind_Backtrace`, `dladdr`, and `strlen` are not on POSIX's strict
// async-signal-safe list but are reentrant in practice for the synchronous
// faults we care about (null derefs, bad casts, divide-by-zero). We
// deliberately do not demangle. `__cxa_demangle` allocates, which is the one
// operation that would actually risk a deadlock.
//
// Outside any anonymous namespace so `dladdr` reliably resolves the symbol
// name across platforms. `extern "C"` inside an unnamed namespace does NOT
// grant external linkage per C++11
extern "C" __attribute__((visibility("default"))) auto
// NOLINTNEXTLINE(misc-definitions-in-headers)
sourcemeta_core_stacktrace_crash_handler(int signal_number,
                                         [[maybe_unused]] siginfo_t *info,
                                         void *context) -> void {
  const int file_descriptor{STDERR_FILENO};
  write_text(file_descriptor, "\n");
  write_text(file_descriptor, SEPARATOR);
  write_text(file_descriptor, "signal:  ");
  write_decimal(file_descriptor, static_cast<unsigned long>(signal_number));
  write_text(file_descriptor, " (");
  const char *signal_name{"UNKNOWN"};
  switch (signal_number) {
    case SIGSEGV:
      signal_name = "SIGSEGV";
      break;
    case SIGABRT:
      signal_name = "SIGABRT";
      break;
    case SIGFPE:
      signal_name = "SIGFPE";
      break;
    case SIGBUS:
      signal_name = "SIGBUS";
      break;
    case SIGILL:
      signal_name = "SIGILL";
      break;
    default:
      break;
  }
  write_text(file_descriptor, signal_name);
  write_text(file_descriptor, ")\n");
  write_text(file_descriptor, "pid:     ");
  write_decimal(file_descriptor, static_cast<unsigned long>(::getpid()));
  write_text(file_descriptor, "\n\n");
  write_backtrace(file_descriptor, 1, extract_crash_pc(context));
  write_text(file_descriptor, SEPARATOR);

  struct sigaction default_action{};
  default_action.sa_handler = SIG_DFL;
  sigemptyset(&default_action.sa_mask);
  ::sigaction(signal_number, &default_action, nullptr);
  // NOLINTNEXTLINE(cert-err33-c)
  ::raise(signal_number);
}

namespace sourcemeta::core {

// NOLINTNEXTLINE(misc-definitions-in-headers)
__attribute__((visibility("default"))) auto stacktrace_on_crash() -> void {
  bool expected{false};
  if (!crash_handler_installed.compare_exchange_strong(expected, true)) {
    return;
  }

  stack_t signal_stack{};
  signal_stack.ss_sp = alternate_stack.data();
  signal_stack.ss_size = alternate_stack.size();
  signal_stack.ss_flags = 0;
  const bool alternate_stack_ready{::sigaltstack(&signal_stack, nullptr) == 0};

  struct sigaction action{};
  action.sa_sigaction = &sourcemeta_core_stacktrace_crash_handler;
  // These are unsigned on other platforms, and together they set the top bit,
  // so the conversion has to be spelled out even where it looks redundant
  // NOLINTNEXTLINE(readability-redundant-casting)
  int flags{static_cast<int>(SA_SIGINFO | SA_RESETHAND | SA_NODEFER)};
  if (alternate_stack_ready) {
    flags |= SA_ONSTACK;
  }
  action.sa_flags = flags;
  sigemptyset(&action.sa_mask);

  for (const int signal_number : {SIGSEGV, SIGABRT, SIGFPE, SIGBUS, SIGILL}) {
    ::sigaction(signal_number, &action, nullptr);
  }
}

// NOLINTNEXTLINE(misc-definitions-in-headers)
__attribute__((noinline, visibility("default"))) auto stacktrace() -> void {
  const int file_descriptor{STDERR_FILENO};
  write_text(file_descriptor, SEPARATOR);
  write_text(file_descriptor, "pid:     ");
  write_decimal(file_descriptor, static_cast<unsigned long>(::getpid()));
  write_text(file_descriptor, "\n\n");
  write_backtrace(file_descriptor, 1);
  write_text(file_descriptor, SEPARATOR);
}

} // namespace sourcemeta::core

#endif
