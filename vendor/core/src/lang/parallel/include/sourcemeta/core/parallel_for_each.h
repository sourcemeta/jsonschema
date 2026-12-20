#ifndef SOURCEMETA_CORE_PARALLEL_FOR_EACH_H_
#define SOURCEMETA_CORE_PARALLEL_FOR_EACH_H_

#include <sourcemeta/core/parallel_error.h>

#include <algorithm>  // std::max
#include <climits>    // UINT_MAX
#include <concepts>   // std::copyable, std::invocable
#include <exception>  // std::exception_ptr, std::current_exception,
                      // std::rethrow_exception
#include <functional> // std::function
#include <iterator>   // std::input_iterator, std::forward_iterator,
                      // std::iter_reference_t, std::ranges::next
#include <mutex>      // std::mutex, std::scoped_lock, std::unique_lock
#include <optional>   // std::optional, std::nullopt
#include <queue>      // std::queue
#include <thread>     // std::thread
#include <utility>    // std::forward
#include <vector>     // std::vector

#if defined(_WIN32)
#include <process.h> // _beginthreadex
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h> // HANDLE, WaitForSingleObject, CloseHandle, INFINITE
#else
#include <pthread.h> // pthread_*
#endif

namespace sourcemeta::core {

#ifndef DOXYGEN
#if defined(_WIN32)
// See
// https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/beginthread-beginthreadex?view=msvc-170
inline unsigned __stdcall
parallel_for_each_windows_thread_start(void *argument) {
  auto *function_ptr = static_cast<std::function<void()> *>(argument);
  (*function_ptr)();
  delete function_ptr;
  return 0;
}
#endif
#endif

// The first exception a worker runs into is the one the caller is handed, so
// one that arrives after it is dropped rather than replacing it
inline auto hold_first_exception(std::mutex &mutex, std::exception_ptr &holder,
                                 const std::exception_ptr &pointer) -> void {
  std::scoped_lock lock{mutex};
  if (!holder) {
    holder = pointer;
  }
}

/// @ingroup parallel
///
/// Process a collection in parallel. By default, parallelism uses the
/// available number of cores. Setting parallelism to zero runs sequentially.
/// When worker threads are created, a stack size of zero uses the platform
/// default, and an unsupported stack size throws. Sequential execution uses
/// the calling thread's stack. Single-pass iterators run sequentially and
/// report an effective parallelism of one to the callback. For example:
///
/// ```c++
/// #include <sourcemeta/core/parallel.h>
/// #include <vector>
/// #include <mutex>
/// #include <iostream>
///
/// std::vector<std::size_t> input;
/// for (std::size_t index = 0; index < 20; index++) {
///   input.push_back(index);
/// }
///
/// std::mutex mutex;
/// std::vector<std::size_t> result;
///
/// sourcemeta::core::parallel_for_each(
///     input.cbegin(), input.cend(),
///     [&mutex, &result](const auto value,
///                       const auto parallelism,
///                       const auto cursor) {
///       std::scoped_lock lock{mutex};
///       result.push_back(value);
///       std::cerr << "Processing " << cursor
///                 << " with parallelism " << parallelism << "\n";
///     });
/// ```
template <typename Iterator, typename Callback>
  requires std::input_iterator<Iterator> && std::copyable<Iterator> &&
           std::invocable<Callback, std::iter_reference_t<Iterator>,
                          std::size_t, std::size_t>
auto parallel_for_each(
    const Iterator &first, const Iterator &last, Callback &&callback,
    const std::size_t parallelism = std::thread::hardware_concurrency(),
    const std::size_t stack_size_bytes = 0) -> void {
  const auto effective_parallelism{
      std::forward_iterator<Iterator> ? (std::max)(parallelism, 1uz) : 1uz};

  // Empty list
  if (first == last) {
    return;
  }

  // If it is a single element or there is no parallelism,
  // just do a normal loop without dealing with threads
  if (effective_parallelism == 1 || std::ranges::next(first) == last) {
    std::size_t cursor{1};
    for (auto iterator = first; iterator != last; ++iterator, ++cursor) {
      callback(*iterator, effective_parallelism, cursor);
    }

    return;
  }

  std::queue<Iterator> tasks;
  for (auto iterator = first; iterator != last; ++iterator) {
    tasks.push(iterator);
  }

  std::mutex queue_mutex;
  std::mutex exception_mutex;

  auto effective_callback = std::forward<Callback>(callback);

  std::exception_ptr exception = nullptr;

  std::vector<std::thread> workers;
  workers.reserve(effective_parallelism);

  const auto total{tasks.size()};

  // Worker function that runs the actual per-item work and captures the
  // environment by reference. It will be heap-copied into the native thread
  // API.
  // NOLINTNEXTLINE(custom-avoid-named-lambda)
  auto worker_callable = [&tasks, &queue_mutex, &effective_callback, &exception,
                          &exception_mutex,
                          worker_parallelism = effective_parallelism, total] {
    try {
      while (true) {
        // The lock is given up before the work runs, as holding it across the
        // callback would leave the other workers waiting on the queue for as
        // long as this one takes
        std::unique_lock lock{queue_mutex};
        if (tasks.empty()) {
          return;
        }

        const auto iterator{tasks.front()};
        const auto cursor{total - tasks.size() + 1};
        tasks.pop();
        lock.unlock();
        effective_callback(*iterator, worker_parallelism, cursor);
      }
    } catch (...) {
      hold_first_exception(exception_mutex, exception,
                           std::current_exception());
    }
  };

  std::optional<StaticString> creation_error;

  // TODO: Replace std::function with std::move_only_function once
  // Apple Clang ships libc++ 19+ (__cpp_lib_move_only_function)
#if defined(_WIN32)
  for (std::size_t index = 0; index < effective_parallelism; ++index) {
    auto *heap_function = new std::function<void()>(worker_callable);
    if (stack_size_bytes > static_cast<std::size_t>(UINT_MAX)) {
      delete heap_function;
      creation_error =
          StaticString{"The requested stack size is too large for this "
                       "platform"};
      break;
    }

    auto raw_handle = _beginthreadex(
        nullptr, static_cast<unsigned>(stack_size_bytes),
        &parallel_for_each_windows_thread_start, heap_function, 0, nullptr);
    if (raw_handle == 0) {
      delete heap_function;
      creation_error = StaticString{"Could not create thread"};
      break;
    }

    HANDLE thread_handle = reinterpret_cast<HANDLE>(raw_handle);
    workers.emplace_back([thread_handle] {
      WaitForSingleObject(thread_handle, INFINITE);
      CloseHandle(thread_handle);
    });
  }
#else
  for (std::size_t index = 0; index < effective_parallelism; ++index) {
    // We can't use std::thread, as it doesn't let us tweak the thread stack
    // size
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    // A stack size the platform cannot honour, such as one below its minimum
    // or one that is not a multiple of its page size, must be reported rather
    // than dropped in favour of the default, as the caller asked for it to
    // bound how deep the work it hands over may recurse
    if (stack_size_bytes > 0 &&
        pthread_attr_setstacksize(&attr, stack_size_bytes) != 0) {
      pthread_attr_destroy(&attr);
      creation_error =
          StaticString{"The requested stack size is not supported by this "
                       "platform"};
      break;
    }

    auto *heap_function = new std::function<void()>(worker_callable);
    pthread_t pthread_handle;
    auto raw_handle = pthread_create(
        &pthread_handle, &attr,
        [](void *arg) -> void * {
          auto *function_ptr = static_cast<std::function<void()> *>(arg);
          (*function_ptr)();
          delete function_ptr;
          return nullptr;
        },
        heap_function);
    if (raw_handle != 0) {
      pthread_attr_destroy(&attr);
      delete heap_function;
      creation_error = StaticString{"Could not create thread"};
      break;
    }
    workers.emplace_back(
        [pthread_handle] { pthread_join(pthread_handle, nullptr); });
    pthread_attr_destroy(&attr);
  }
#endif

  // If thread creation failed after some workers have already started, those
  // workers keep referencing the stack locals of this frame, so unwinding past
  // them must be avoided. Drain the remaining tasks so the running workers stop
  // pulling new work and exit, then join every already-created worker before
  // propagating the failure
  if (creation_error.has_value()) {
    std::scoped_lock lock{queue_mutex};
    std::queue<Iterator> empty;
    tasks.swap(empty);
  }

  for (auto &worker_thread : workers) {
    worker_thread.join();
  }

  if (creation_error.has_value()) {
    throw ParallelThreadError{creation_error.value()};
  }

  if (exception) {
    std::rethrow_exception(exception);
  }
}

} // namespace sourcemeta::core

#endif
