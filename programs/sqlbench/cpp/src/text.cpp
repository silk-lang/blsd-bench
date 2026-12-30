#include "text.hpp"

#include <charconv>
#include <limits>
#include <memory>

namespace sqlb {

void Output::number(std::int64_t v) {
  char digits[24];
  const auto end = std::to_chars(digits, digits + sizeof digits, v).ptr;
  text({digits, static_cast<std::size_t>(end - digits)});
}

void Output::line(const std::int64_t* values, std::size_t count) {
  for (std::size_t i = 0; i < count; i++) {
    if (i > 0) text(",");
    number(values[i]);
  }
  text("\n");
}

bool Output::flush() {
  if (sink_ && !data_.empty() && std::fwrite(data_.data(), 1, data_.size(), sink_) != data_.size()) failed_ = true;
  data_.clear();
  return !failed_;
}

std::optional<std::int64_t> parseInt(std::string_view s) {
  std::int64_t v = 0;
  const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (error != std::errc{} || end != s.data() + s.size()) return std::nullopt;
  return v;
}

std::string readFile(const std::string& path) {
  const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(std::fopen(path.c_str(), "rb"), std::fclose);
  if (!file) throw ioError("cannot open ", path);
  std::string data;
  constexpr std::size_t Piece = 65536;
  for (;;) {
    const std::size_t size = data.size();
    data.resize(size + Piece);
    const std::size_t got = std::fread(data.data() + size, 1, Piece, file.get());
    data.resize(size + got);
    if (got == 0) break;
  }
  if (std::ferror(file.get())) throw ioError("cannot read ", path);
  return data;
}

std::optional<std::int64_t> addChecked(std::int64_t a, std::int64_t b) {
  using Limits = std::numeric_limits<std::int64_t>;
  if ((b > 0 && a > Limits::max() - b) || (b < 0 && a < Limits::min() - b)) return std::nullopt;
  return a + b;
}

}  // namespace sqlb
