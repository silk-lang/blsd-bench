// Reads and writes the PAM subset (spec/m1.md section 1).
#include "pam.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <optional>
#include <utility>

#include "failure.hpp"

namespace imgb {
namespace {

/// Closes the file when it goes out of scope.
class File {
public:
    explicit File(int fd) : fd_(fd) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() {
        if (fd_ >= 0) ::close(fd_);
    }

    int fd() const { return fd_; }
    bool isOpen() const { return fd_ >= 0; }
    bool close() { return ::close(std::exchange(fd_, -1)) == 0; }

private:
    int fd_;
};

struct Bytes {
    std::unique_ptr<std::uint8_t[]> data;
    std::size_t size = 0;
};

Bytes readFile(const std::string& path) {
    const File file(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    if (!file.isOpen()) throw ioFailure(path, "cannot read");
    struct stat st{};
    std::size_t capacity = 4096;
    if (::fstat(file.fd(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) capacity = static_cast<std::size_t>(st.st_size) + 1;
    Bytes b{std::make_unique_for_overwrite<std::uint8_t[]>(capacity)};
    for (;;) {
        if (b.size == capacity) {
            capacity *= 2;
            auto larger = std::make_unique_for_overwrite<std::uint8_t[]>(capacity);
            std::copy_n(b.data.get(), b.size, larger.get());
            b.data = std::move(larger);
        }
        const ssize_t n = ::read(file.fd(), b.data.get() + b.size, capacity - b.size);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) throw ioFailure(path, "cannot read");
        if (n == 0) return b;
        b.size += static_cast<std::size_t>(n);
    }
}

/// What is left of a header.
class Header {
public:
    explicit Header(std::string_view text) : rest_(text) {}

    std::string_view rest() const { return rest_; }

    bool take(std::string_view literal) {
        if (!rest_.starts_with(literal)) return false;
        rest_.remove_prefix(literal.size());
        return true;
    }

    /// "0" or 1 to 9 digits without a leading zero, then a line feed.
    std::optional<std::uint32_t> number() {
        const auto end = std::min(rest_.find_first_not_of("0123456789"), rest_.size());
        if (end == 0 || end > 9 || end == rest_.size() || rest_[end] != '\n') return std::nullopt;
        if (end > 1 && rest_[0] == '0') return std::nullopt;
        std::uint32_t value = 0;
        for (char c : rest_.substr(0, end)) value = value * 10 + static_cast<std::uint32_t>(c - '0');
        rest_.remove_prefix(end + 1);
        return value;
    }

private:
    std::string_view rest_;
};

View parse(const std::string& path, const Bytes& file) {
    Header h({reinterpret_cast<const char*>(file.data.get()), file.size});
    if (!h.take("P7\n")) throw inputFailure(path, "not a PAM file");
    const auto field = [&](std::string_view name) {
        const auto value = h.take(name) ? h.number() : std::nullopt;
        if (!value) throw inputFailure(path, "unsupported header");
        return *value;
    };
    const std::uint32_t width = field("WIDTH ");
    const std::uint32_t height = field("HEIGHT ");
    if (!h.take("DEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n")) throw inputFailure(path, "unsupported header");
    if (width == 0 || width > MaxDim || height == 0 || height > MaxDim) throw inputFailure(path, "dimension out of range");
    const std::uint64_t area = std::uint64_t{width} * height;
    if (area > MaxArea) throw inputFailure(path, "image too large");
    const std::string_view pixels = h.rest();
    if (pixels.size() < area * 4) throw inputFailure(path, "truncated pixel data");
    if (pixels.size() > area * 4) throw inputFailure(path, "trailing data");
    return {reinterpret_cast<const std::uint8_t*>(pixels.data()), width, height, std::size_t{width} * 4};
}

}  // namespace

Image Image::read(const std::string& path) {
    Bytes file = readFile(path);
    Image image;
    image.view_ = parse(path, file);
    image.file_ = std::move(file.data);
    return image;
}

void writeFile(const std::string& path, std::initializer_list<std::string_view> parts) {
    File file(::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644));
    if (!file.isOpen()) throw ioFailure(path, "cannot write");
    for (std::string_view part : parts) {
        while (!part.empty()) {
            const ssize_t n = ::write(file.fd(), part.data(), part.size());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw ioFailure(path, "cannot write");
            part.remove_prefix(static_cast<std::size_t>(n));
        }
    }
    if (!file.close()) throw ioFailure(path, "cannot write");
}

void writePam(const std::string& path, View view) {
    const std::string header = "P7\nWIDTH " + std::to_string(view.width) + "\nHEIGHT " + std::to_string(view.height) +
                               "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
    writeFile(path, {header, {reinterpret_cast<const char*>(view.data), view.rowBytes() * view.height}});
}

}  // namespace imgb
