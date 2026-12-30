// Standard output and inputs.
#pragma once

#include <array>
#include <concepts>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace toolb {

/// Buffered standard output. If writing fails, the program ends.
class Output {
public:
    void write(std::string_view s);
    void put(char c) {
        if (used_ == buffer_.size()) flush();
        buffer_[used_++] = c;
    }
    void repeat(char c, std::uint64_t n) {
        while (n-- > 0) put(c);
    }
    /// A number with spaces in front, so that it takes at least `width` columns.
    void padded(std::uint64_t v, std::uint64_t width);
    void flush();

    /// Writes texts, characters and numbers.
    template <typename... Parts>
    void print(const Parts&... parts) {
        (add(parts), ...);
    }

private:
    void add(std::string_view s) { write(s); }
    void add(char c) { put(c); }
    template <std::integral T>
    void add(T v) {
        if (std::in_range<std::uint64_t>(v)) number(static_cast<std::uint64_t>(v));
        else {
            put('-');
            number(0 - static_cast<std::uint64_t>(v));
        }
    }
    void number(std::uint64_t v);

    std::array<char, 65536> buffer_;
    std::size_t used_ = 0;
};

extern Output out;

/// A file descriptor that gets closed, unless it is standard input.
class Descriptor {
public:
    explicit Descriptor(int fd = -1) : fd_(fd) {}
    Descriptor(Descriptor&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    Descriptor& operator=(Descriptor&& other) noexcept {
        std::swap(fd_, other.fd_);
        return *this;
    }
    ~Descriptor() { close(); }

    int get() const { return fd_; }
    explicit operator bool() const { return fd_ >= 0; }
    void close();

private:
    int fd_;
};

using Chunk = std::array<char, 65536>;

/// A file to read, or standard input if its name is `-`. Throws `FileError`.
class Input {
public:
    explicit Input(const std::string& name);

    /// The next bytes, or none at the end.
    std::string_view read(std::span<char> buffer);
    /// Adds all bytes that are left.
    void readAll(std::string& to);
    const std::string& name() const { return name_; }

private:
    std::string name_;
    Descriptor fd_;
};

/// The whole content of an input.
std::string readInput(const std::string& name);
/// Writes everything. False with errno if that fails.
bool writeAll(int fd, std::string_view data);

}  // namespace toolb
