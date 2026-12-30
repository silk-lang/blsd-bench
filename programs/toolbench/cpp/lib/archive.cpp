#include "archive.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <ranges>
#include <tuple>

#include "files.hpp"
#include "stream.hpp"

namespace toolb {

bool isUnsafeName(std::string_view name) {
    if (name.starts_with('/')) return true;
    for (;;) {
        const std::size_t slash = name.find('/');
        if (name.substr(0, slash) == "..") return true;
        if (slash == name.npos) return false;
        name.remove_prefix(slash + 1);
    }
}

// ---------------------------------------------------------------- tar

namespace {

/// Where the parts of a header are.
struct Field {
    std::size_t at, size;
};
constexpr Field Name{0, 100}, FileMode{100, 8}, Owner{108, 8}, Group{116, 8}, Size{124, 12}, Time{136, 12}, Sum{148, 8}, Type{156, 1}, Link{157, 100},
    Magic{257, 6}, Version{263, 2}, DeviceMajor{329, 8}, DeviceMinor{337, 8}, Prefix{345, 155};
constexpr std::string_view Ustar("ustar\0", 6);

void put(TarBlock& block, Field field, std::string_view s) { std::ranges::copy(s, block.begin() + static_cast<std::ptrdiff_t>(field.at)); }
/// Octal digits that fill the field up to a zero byte.
void putNumber(TarBlock& block, Field field, std::uint64_t v) {
    for (std::size_t i = field.at + field.size - 1; i-- > field.at; v >>= 3) block[i] = static_cast<char>('0' + (v & 7));
    block[field.at + field.size - 1] = '\0';
}

std::string_view text(std::string_view header, Field field) {
    const std::string_view s = header.substr(field.at, field.size);
    return s.substr(0, s.find('\0'));
}
/// Spaces, then octal digits up to a space or a zero byte.
std::uint64_t number(std::string_view header, Field field) {
    std::string_view s = header.substr(field.at, field.size);
    s.remove_prefix(std::min(s.find_first_not_of(' '), s.size()));
    std::uint64_t v = 0;
    for (char c : s) {
        if (c == ' ' || c == '\0') break;
        if (c < '0' || c > '7') throw BadArchive{};
        v = v * 8 + static_cast<std::uint64_t>(c - '0');
    }
    return v;
}

/// The sum of all bytes, with spaces in place of the sum itself.
std::uint64_t sumOf(std::string_view header) {
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < header.size(); i++) sum += i - Sum.at < Sum.size ? ' ' : static_cast<unsigned char>(header[i]);
    return sum;
}

}  // namespace

std::optional<TarBlock> tarHeader(const TarMember& m) {
    std::string_view name = m.name, prefix;
    if (name.size() > Name.size) {
        // What comes before a slash can go into the prefix.
        const std::size_t slash = name.find('/', name.size() - Name.size - 1);
        if (slash == name.npos || slash + 1 == name.size() || slash > Prefix.size) return std::nullopt;
        prefix = name.substr(0, slash);
        name.remove_prefix(slash + 1);
    }
    if (m.link.size() > Link.size) return std::nullopt;
    TarBlock h{};
    put(h, Name, name);
    putNumber(h, FileMode, m.mode);
    putNumber(h, Owner, 0);
    putNumber(h, Group, 0);
    putNumber(h, Size, m.size);
    putNumber(h, Time, m.time);
    h[Type.at] = m.type;
    put(h, Link, m.link);
    put(h, Magic, Ustar);
    put(h, Version, "00");
    putNumber(h, DeviceMajor, 0);
    putNumber(h, DeviceMinor, 0);
    put(h, Prefix, prefix);
    putNumber(h, {Sum.at, Sum.size - 1}, sumOf({h.data(), h.size()}));
    h[Sum.at + Sum.size - 1] = ' ';
    return h;
}

std::optional<TarMember> takeTarMember(std::string_view& archive) {
    constexpr std::size_t BlockSize = sizeof(TarBlock);
    if (archive.empty()) return std::nullopt;
    if (archive.size() < BlockSize) throw BadArchive{};
    const std::string_view header = archive.substr(0, BlockSize);
    if (header.find_first_not_of('\0') == header.npos) return std::nullopt;
    if (number(header, Sum) != sumOf(header)) throw BadArchive{};
    TarMember m{std::string(text(header, Name)), std::string(text(header, Link)), header[Type.at],
                number(header, FileMode), number(header, Size), number(header, Time), {}};
    const std::uint64_t padded = m.size + (BlockSize - m.size % BlockSize) % BlockSize;
    if (padded > archive.size() - BlockSize) throw BadArchive{};
    if (header.substr(Magic.at, Magic.size) == Ustar)
        if (const std::string_view prefix = text(header, Prefix); !prefix.empty()) m.name = std::string(prefix) + '/' + m.name;
    m.body = archive.substr(BlockSize, m.size);
    archive.remove_prefix(BlockSize + padded);
    return m;
}

// ---------------------------------------------------------------- extraction

namespace {

int setTime(const std::string& path, std::int64_t time) {
    const timespec times[2] = {{static_cast<time_t>(time), 0}, {static_cast<time_t>(time), 0}};
    return ::utimensat(AT_FDCWD, path.c_str(), times, 0) == 0 ? 0 : errno;
}

/// The path up to the last slash and what follows. The first part has no slashes at its end, unless it has nothing else.
std::pair<std::string, std::string> splitPath(const std::string& path) {
    const std::size_t split = path.rfind('/') + 1;
    std::string head = path.substr(0, split);
    if (const std::size_t end = head.find_last_not_of('/'); end != head.npos) head.resize(end + 1);
    return {head, path.substr(split)};
}

/// Makes a directory with all above it, in the way Python's `os.makedirs` does.
int makeDirectories(const std::string& path) {
    auto [head, tail] = splitPath(path);
    if (tail.empty()) std::tie(head, tail) = splitPath(head);
    if (!head.empty() && !tail.empty() && !findStatus(head, true)) {
        const int code = makeDirectories(head);
        if (code != 0 && code != EEXIST) return code;
        if (tail == ".") return 0;
    }
    if (::mkdir(path.c_str(), 0777) == 0) return 0;
    const int code = errno;
    return isDirectory(path) ? 0 : code;
}

/// Removes what is there, unless it is a directory.
int makeRoom(std::string path) {
    if (const std::size_t end = path.find_last_not_of('/'); end != path.npos) path.resize(end + 1);
    const auto status = findStatus(path);
    if (!status) return errno == ENOENT ? 0 : errno;
    return S_ISDIR(status->st_mode) || ::unlink(path.c_str()) == 0 ? 0 : errno;
}

mode_t permissions(std::uint64_t mode) { return static_cast<mode_t>(mode & 07777); }

}  // namespace

Extractor::~Extractor() {
    for (const Made& d : directories_ | std::views::reverse) setTime(d.name, d.time);
}

int Extractor::extract(Kind kind, const std::string& name, std::uint64_t mode, std::int64_t time, std::string_view content) {
    switch (kind) {
    case Kind::Directory: return directory(name, mode, time);
    case Kind::Link: return symbolicLink(name, std::string(content));
    case Kind::File: break;
    }
    return file(name, mode, time, content);
}

int Extractor::makeParents(std::string_view name) {
    name = name.substr(0, name.find_last_not_of('/') + 1);
    const std::size_t slash = name.rfind('/');
    return slash == name.npos || slash == 0 ? 0 : makeDirectories(std::string(name.substr(0, slash)));
}

int Extractor::directory(const std::string& name, std::uint64_t mode, std::int64_t time) {
    if (::mkdir(name.c_str(), 0777) != 0) {
        const int code = errno;
        if (code != EEXIST || !isDirectory(name)) return code;
    }
    if (::chmod(name.c_str(), permissions(mode)) != 0) return errno;
    directories_.push_back({name, time});
    return 0;
}

int Extractor::symbolicLink(const std::string& name, const std::string& target) {
    if (const int code = makeRoom(name)) return code;
    return ::symlink(target.c_str(), name.c_str()) == 0 ? 0 : errno;
}

int Extractor::file(const std::string& name, std::uint64_t mode, std::int64_t time, std::string_view data) {
    if (const int code = makeRoom(name)) return code;
    {
        const Descriptor file(::open(name.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600));
        if (!file || !writeAll(file.get(), data) || ::fchmod(file.get(), permissions(mode)) != 0) return errno;
    }
    return setTime(name, time);
}

}  // namespace toolb
