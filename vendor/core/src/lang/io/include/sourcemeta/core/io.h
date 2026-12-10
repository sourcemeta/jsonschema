#ifndef SOURCEMETA_CORE_IO_H_
#define SOURCEMETA_CORE_IO_H_

#ifndef SOURCEMETA_CORE_IO_EXPORT
#include <sourcemeta/core/io_export.h>
#endif

#include <sourcemeta/core/io_atomic.h>
#include <sourcemeta/core/io_binary.h>
#include <sourcemeta/core/io_bytestream.h>
#include <sourcemeta/core/io_error.h>
#include <sourcemeta/core/io_fileview.h>
#include <sourcemeta/core/io_temporary.h>

#include <cstddef>      // std::byte, std::size_t
#include <filesystem>   // std::filesystem
#include <fstream>      // std::basic_ifstream
#include <functional>   // std::function
#include <ios>          // std::ios, std::streamoff, std::streampos,
                        // std::streamsize
#include <iostream>     // std::cin
#include <istream>      // std::basic_istream
#include <limits>       // std::numeric_limits
#include <ostream>      // std::ostream
#include <span>         // std::span
#include <sstream>      // std::basic_ostringstream
#include <string>       // std::basic_string, std::char_traits, std::string,
                        // std::getline
#include <string_view>  // std::string_view
#include <system_error> // std::error_code

/// @defgroup io I/O
/// @brief A growing collection of I/O utilities
///
/// This functionality is included as follows:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// ```

namespace sourcemeta::core {

/// @ingroup io
///
/// A safe variant of `std::filesystem::canonical` that takes into account
/// platform-specific oddities like FIFO on GNU/Linux. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <cassert>
///
/// const auto output{sourcemeta::core::canonical("/tmp/../foo.json")};
/// assert(output == "/foo.json");
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto canonical(const std::filesystem::path &path) -> std::filesystem::path;

/// @ingroup io
///
/// A safe variant of `std::filesystem::weakly_canonical` that takes into
/// account platform-specific oddities like FIFO on GNU/Linux, always resolving
/// relative paths against the current working directory. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <cassert>
///
/// const auto output{sourcemeta::core::weakly_canonical("/tmp/../foo.json")};
/// assert(output == "/foo.json");
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto weakly_canonical(const std::filesystem::path &path)
    -> std::filesystem::path;

/// @ingroup io
///
/// Check whether a path lies under another path, comparing component by
/// component after weak canonicalisation. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_under_path("/foo/bar/baz", "/foo"));
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto is_under_path(const std::filesystem::path &path,
                   const std::filesystem::path &prefix) -> bool;

/// @ingroup io
///
/// Check whether a path lies under another path lexically, comparing component
/// by component without resolving against the filesystem. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_lexically_under_path("foo/bar/baz", "foo"));
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto is_lexically_under_path(const std::filesystem::path &path,
                             const std::filesystem::path &prefix) -> bool;

/// @ingroup io
///
/// Return the portion of a path that follows a given prefix, or the path
/// unchanged if it does not lie under the prefix. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::strip_path_prefix("/foo/bar/baz", "/foo") ==
/// "bar/baz");
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto strip_path_prefix(const std::filesystem::path &path,
                       const std::filesystem::path &prefix)
    -> std::filesystem::path;

/// @ingroup io
///
/// A convenience function to open a stream from a file in binary mode, so that
/// its positions are byte offsets on every platform. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <cassert>
///
/// auto stream{sourcemeta::core::read_file("/tmp/foo.json")};
/// assert(stream.is_open());
/// ```
template <typename CharT = char, typename Traits = std::char_traits<CharT>>
auto read_file(const std::filesystem::path &path)
    -> std::basic_ifstream<CharT, Traits> {
  if (std::filesystem::is_directory(path)) {
    throw IOIsADirectoryError{path};
  }

  const auto canonical_path{sourcemeta::core::canonical(path)};
  // Text mode translates line endings on some platforms, which desynchronises
  // character offsets from byte offsets and makes the stream impossible to
  // reposition by arithmetic
  std::basic_ifstream<CharT, Traits> stream{canonical_path, std::ios::binary};
  if (!stream.is_open()) {
    throw IOFilePermissionError{canonical_path};
  }

  stream.exceptions(std::basic_ifstream<CharT, Traits>::badbit);
  return stream;
}

/// @ingroup io
///
/// Drain an input stream into a string. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <sstream>
/// #include <cassert>
///
/// std::istringstream stream{"hello"};
/// const auto contents{sourcemeta::core::read_to_string(stream)};
/// assert(contents == "hello");
/// ```
template <typename CharT = char, typename Traits = std::char_traits<CharT>>
auto read_to_string(std::basic_istream<CharT, Traits> &stream)
    -> std::basic_string<CharT, Traits> {
  const auto start{stream.tellg()};
  if (start != static_cast<std::streampos>(-1)) {
    stream.seekg(0, std::ios::end);
    const auto end{stream.tellg()};
    stream.seekg(start);
    if (end > start) {
      std::basic_string<CharT, Traits> result;
      result.resize(static_cast<std::size_t>(end - start));
      stream.read(result.data(), static_cast<std::streamsize>(result.size()));
      // Text-mode reads may return fewer characters than the byte count
      // (i.e. CRLF collapses to LF on Windows), so trim to actual.
      result.resize(static_cast<std::size_t>(stream.gcount()));
      return result;
    }
  }

  std::basic_ostringstream<CharT, Traits> buffer;
  buffer << stream.rdbuf();
  return buffer.str();
}

/// @ingroup io
///
/// Position an input stream a given number of characters after a position it
/// previously reported, leaving a stream that could not report one untouched.
/// The stream must address its contents in bytes, as one opened in binary mode
/// does. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <sstream>
/// #include <cassert>
///
/// std::istringstream stream{"foobar"};
/// const auto start{stream.tellg()};
/// sourcemeta::core::resume_stream(stream, start, 3);
/// assert(stream.peek() == 'b');
/// ```
template <typename CharT = char, typename Traits = std::char_traits<CharT>>
auto resume_stream(std::basic_istream<CharT, Traits> &stream,
                   const std::streampos start, const std::streamsize count)
    -> void {
  if (start == static_cast<std::streampos>(-1)) {
    return;
  }

  stream.clear();
  stream.seekg(start + static_cast<std::streamoff>(count));
}

/// @ingroup io
///
/// Read an entire file into a string. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <cassert>
///
/// const auto contents{sourcemeta::core::read_file_to_string("/tmp/foo.json")};
/// assert(!contents.empty());
/// ```
template <typename CharT = char, typename Traits = std::char_traits<CharT>>
auto read_file_to_string(const std::filesystem::path &path)
    -> std::basic_string<CharT, Traits> {
  if (std::filesystem::is_directory(path)) {
    throw IOIsADirectoryError{path};
  }

  const auto canonical_path{sourcemeta::core::canonical(path)};
  // Binary, so that the result is the bytes the file holds. Text mode collapses
  // CRLF to LF on some platforms, which silently makes the contents, its size
  // and every offset into it disagree with the file itself
  std::basic_ifstream<CharT, Traits> stream{canonical_path, std::ios::binary};
  if (!stream.is_open()) {
    throw IOFilePermissionError{canonical_path};
  }

  stream.exceptions(std::basic_ifstream<CharT, Traits>::badbit);

  // `file_size` only works on regular files, so when it cannot determine a
  // size (FIFOs from process substitution, sockets, pipes, or any other
  // stat failure) fall back to a streaming read on the already-open stream.
  std::error_code file_size_error;
  const auto size{std::filesystem::file_size(canonical_path, file_size_error)};
  if (file_size_error) {
    return read_to_string<CharT, Traits>(stream);
  }

  // On 32-bit targets the file size can exceed what an in-memory string can
  // hold, in which case fall back to a streaming read that grows as needed
  if constexpr (std::numeric_limits<decltype(size)>::max() >
                std::numeric_limits<std::size_t>::max()) {
    if (size > std::numeric_limits<std::size_t>::max()) {
      return read_to_string<CharT, Traits>(stream);
    }
  }

  std::basic_string<CharT, Traits> result;
  result.resize(static_cast<std::size_t>(size));
  stream.read(result.data(), static_cast<std::streamsize>(result.size()));
  // The size was taken before the read, so a file that shrank in between hands
  // back fewer bytes than were asked for
  result.resize(static_cast<std::size_t>(stream.gcount()));
  return result;
}

/// @ingroup io
///
/// Drain `std::cin` fully into a string. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
///
/// const auto input{sourcemeta::core::read_stdin()};
/// ```
inline auto read_stdin() -> std::string {
  return read_to_string(std::cin);
}

/// @ingroup io
///
/// Iterate the lines of `stream`, invoking `callback` with each line. A
/// trailing carriage return is dropped so that Windows line endings produce
/// the same line as Unix ones. The line view is only valid for the duration
/// of the callback. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <iostream>
/// #include <sstream>
///
/// std::istringstream stream{"alpha\nbeta\ngamma\n"};
/// sourcemeta::core::for_each_line(stream,
///     [](const std::string_view line) {
///       std::cout << line << '\n';
///     });
/// ```
template <typename Callback>
auto for_each_line(std::istream &stream, Callback callback) -> void {
  std::string line;
  while (std::getline(stream, line)) {
    std::string_view view{line};
    if (!view.empty() && view.back() == '\r') {
      view.remove_suffix(1);
    }

    callback(view);
  }
}

/// @ingroup io
///
/// Recursively mirror a directory tree using hard links for regular files.
/// Directories are created, regular files are hard-linked. Both paths must
/// reside on the same filesystem. The destination must not be inside the
/// source tree, as that would cause infinite recursion.
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
///
/// sourcemeta::core::hardlink_directory("/source", "/destination");
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto hardlink_directory(const std::filesystem::path &source,
                        const std::filesystem::path &destination) -> void;

/// @ingroup io
///
/// Non-atomically write `contents` to `path`. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
///
/// sourcemeta::core::write_file("/tmp/foo.json", "{\"a\":1}");
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto write_file(const std::filesystem::path &path,
                const std::string_view contents) -> void;

/// @ingroup io
///
/// Non-atomically write a byte span to `path`. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <array>
///
/// constexpr std::array<std::byte, 3> bytes{
///     std::byte{0x41}, std::byte{0x42}, std::byte{0x43}};
/// sourcemeta::core::write_file("/tmp/foo.bin", std::span{bytes});
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto write_file(const std::filesystem::path &path,
                const std::span<const std::byte> contents) -> void;

/// @ingroup io
///
/// Callback variant of `write_file`. For example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
/// #include <sourcemeta/core/json.h>
///
/// sourcemeta::core::write_file("/tmp/foo.json",
///     [&](std::ostream &stream) {
///       sourcemeta::core::prettify(document, stream);
///       stream << "\n";
///     });
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto write_file(const std::filesystem::path &path,
                const std::function<void(std::ostream &)> &writer) -> void;

/// @ingroup io
///
/// Flush an existing file to disk, beyond just to the operating system. For
/// example:
///
/// ```cpp
/// #include <sourcemeta/core/io.h>
///
/// sourcemeta::core::flush("/foo/bar.txt");
/// ```
SOURCEMETA_CORE_IO_EXPORT
auto flush(const std::filesystem::path &path) -> void;

} // namespace sourcemeta::core

#endif
