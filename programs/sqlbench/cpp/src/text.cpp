#include "text.hpp"

#include <sys/stat.h>

#include <charconv>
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
  // Room for the whole file and the read that finds its end. Something without a size comes in pieces.
  struct stat st{};
  const std::size_t expected = ::fstat(::fileno(file.get()), &st) == 0 && st.st_size > 0 ? static_cast<std::size_t>(st.st_size) : 65536;
  std::string data;
  std::size_t size = 0;
  for (;;) {
    if (data.size() == size) data.resize(size == 0 ? expected + 1 : size * 2);
    const std::size_t got = std::fread(data.data() + size, 1, data.size() - size, file.get());
    if (got == 0) break;
    size += got;
  }
  data.resize(size);
  if (std::ferror(file.get())) throw ioError("cannot read ", path);
  return data;
}

}  // namespace sqlb
