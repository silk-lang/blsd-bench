#include "stream.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>

#include "diag.hpp"

namespace toolb {
namespace {

void drain(std::string_view s) {
    if (writeAll(1, s)) return;
    diag("write error");
    ::_exit(2);
}

}  // namespace

Output out;

void Output::write(std::string_view s) {
    if (s.size() > buffer_.size() - used_) flush();
    if (s.size() >= buffer_.size()) return drain(s);
    s.copy(buffer_.data() + used_, s.size());
    used_ += s.size();
}

void Output::number(std::uint64_t v) {
    std::array<char, 20> digits;
    const char* end = std::to_chars(digits.data(), digits.data() + digits.size(), v).ptr;
    write({digits.data(), end});
}

void Output::padded(std::uint64_t v, std::uint64_t width) {
    const std::string digits = std::to_string(v);
    if (width > digits.size()) repeat(' ', width - digits.size());
    write(digits);
}

void Output::flush() { drain({buffer_.data(), std::exchange(used_, 0)}); }

void Descriptor::close() {
    if (fd_ > 0) ::close(fd_);
    fd_ = -1;
}

Input::Input(const std::string& name) : name_(name), fd_(0) {
    if (name == "-") return;
    int fd;
    do fd = ::open(name.c_str(), O_RDONLY);
    while (fd < 0 && errno == EINTR);
    if (fd < 0) throw FileError(name, errno);
    fd_ = Descriptor(fd);
}

std::string_view Input::read(std::span<char> buffer) {
    for (;;) {
        const ssize_t n = ::read(fd_.get(), buffer.data(), buffer.size());
        if (n >= 0) return {buffer.data(), static_cast<std::size_t>(n)};
        if (errno != EINTR) throw FileError(name_, errno);
    }
}

void Input::readAll(std::string& to) {
    constexpr std::size_t Room = 65536;
    std::size_t size = to.size();
    for (;;) {
        if (to.size() - size < Room) to.resize(std::max(size + Room, to.size() * 2));
        std::size_t n;
        try {
            n = read(std::span(to).subspan(size)).size();
        } catch (...) {
            to.resize(size);
            throw;
        }
        if (n == 0) break;
        size += n;
    }
    to.resize(size);
}

std::string readInput(const std::string& name) {
    std::string data;
    Input(name).readAll(data);
    return data;
}

bool writeAll(int fd, std::string_view data) {
    while (!data.empty()) {
        const ssize_t n = ::write(fd, data.data(), data.size());
        if (n >= 0) data.remove_prefix(static_cast<std::size_t>(n));
        else if (errno != EINTR) return false;
    }
    return true;
}

}  // namespace toolb
