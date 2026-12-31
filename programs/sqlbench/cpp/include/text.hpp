// Text: errors, output and numbers.
#pragma once

#include <concepts>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace sqlb {

inline void append(std::string& out, std::string_view s) { out += s; }
template <std::integral T>
void append(std::string& out, T v) {
  out += std::to_string(v);
}

/// All parts as one text.
template <typename... Parts>
std::string concat(const Parts&... parts) {
  std::string out;
  (append(out, parts), ...);
  return out;
}

/// What went wrong. The code is that of the process: 1 for a mistake in a query, 2 for everything else.
class Error : public std::runtime_error {
 public:
  Error(int code, const std::string& message) : std::runtime_error(message), code_(code) {}
  int code() const { return code_; }

 private:
  int code_;
};

/// A mistake in a query, with its place in the text.
inline Error queryError(std::string_view kind, std::size_t at, std::string_view message) {
  return {1, concat(kind, " at ", at, ": ", message)};
}
template <typename... Parts>
Error formatError(const Parts&... parts) {
  return {2, concat("format: ", parts...)};
}
template <typename... Parts>
Error ioError(const Parts&... parts) {
  return {2, concat("io: ", parts...)};
}

/// Text that grows in memory, or goes to a file in pieces of 64 KiB.
class Output {
 public:
  Output() = default;
  explicit Output(std::FILE* sink) : sink_(sink) { data_.reserve(Chunk); }

  void text(std::string_view s) {
    if (sink_ && data_.size() + s.size() > Chunk) flush();
    data_ += s;
  }
  void number(std::int64_t v);
  /// Decimal numbers with commas between them, then a line feed.
  void line(const std::int64_t* values, std::size_t count);

  /// Whether everything so far got written.
  bool flush();
  std::string_view view() const { return data_; }
  void clear() { data_.clear(); }

 private:
  static constexpr std::size_t Chunk = 65536;
  std::string data_;
  std::FILE* sink_ = nullptr;
  bool failed_ = false;
};

/// -?[0-9]+ that fits.
std::optional<std::int64_t> parseInt(std::string_view s);
std::string readFile(const std::string& path);

/// The sum, or nothing if it does not fit.
inline std::optional<std::int64_t> addChecked(std::int64_t a, std::int64_t b) {
  std::int64_t sum;
  if (__builtin_add_overflow(a, b, &sum)) return std::nullopt;
  return sum;
}

}  // namespace sqlb
