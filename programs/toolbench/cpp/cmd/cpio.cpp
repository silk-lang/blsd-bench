// Archives in the `newc` format of SVR4.
#include "commands.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "archive.hpp"
#include "codec.hpp"
#include "diag.hpp"
#include "files.hpp"
#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

constexpr std::string_view Magic = "070701", Trailer = "TRAILER!!!";

/// The numbers in a header, in their order.
enum Field { Inode, Mode, User, Group, Links, Time, FileSize, DeviceMajor, DeviceMinor, TypeMajor, TypeMinor, NameSize, Check, FieldCount };
using Fields = std::array<std::uint32_t, FieldCount>;

constexpr std::size_t HeaderSize = Magic.size() + FieldCount * 8;

constexpr std::size_t roundedUp(std::size_t n, std::size_t unit) { return (n + unit - 1) / unit * unit; }

// ---------------------------------------------------------------- creation

void append(std::string& archive, Fields fields, std::string_view name, std::string_view body) {
    fields[FileSize] = static_cast<std::uint32_t>(body.size());
    fields[NameSize] = static_cast<std::uint32_t>(name.size() + 1);
    archive += Magic;
    for (std::uint32_t v : fields)
        for (int shift = 28; shift >= 0; shift -= 4) archive += "0123456789ABCDEF"[v >> shift & 15];
    archive += name;
    archive += '\0';
    archive.resize(roundedUp(archive.size(), 4));
    archive += body;
    archive.resize(roundedUp(archive.size(), 4));
}

/// Makes an archive of the files that standard input names.
int create(bool isVerbose) {
    const std::string names = readInput("-");
    std::string archive;
    std::uint32_t files = 0;
    bool isWell = true;
    for (std::string_view line : splitLines(names)) {
        const std::string name(withoutLf(line));
        isWell &= reported([&] {
            const Status status = statusOf(name);
            std::string body;
            if (S_ISREG(status.st_mode)) {
                body = readInput(name);
            } else if (S_ISLNK(status.st_mode)) {
                const auto target = readLink(name);
                if (!target) throw FileError(name, errno);
                body = *target;
            }
            Fields fields{};
            fields[Inode] = ++files;
            fields[Mode] = static_cast<std::uint32_t>(status.st_mode);
            fields[Links] = S_ISDIR(status.st_mode) ? 2 : 1;
            fields[Time] = static_cast<std::uint32_t>(status.st_mtime);
            append(archive, fields, name, body);
            if (isVerbose) note(name);
        });
    }
    Fields fields{};
    fields[Links] = 1;
    append(archive, fields, Trailer, {});
    archive.resize(roundedUp(archive.size(), 512));
    out.write(archive);
    return isWell ? 0 : 2;
}

// ---------------------------------------------------------------- extraction

struct InvalidData {};

struct Member {
    std::string name;
    std::uint32_t mode, time;
    std::string_view body;
};

class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}

    /// Nothing at the end.
    std::optional<Member> next() {
        const std::string_view header = take(HeaderSize);
        if (!header.starts_with(Magic)) throw InvalidData{};
        Fields fields;
        for (std::size_t i = 0; i < fields.size(); i++) fields[i] = number(header.substr(Magic.size() + 8 * i, 8));
        if (fields[NameSize] == 0) throw InvalidData{};
        std::string_view name = take(fields[NameSize]);
        name.remove_suffix(1);
        if (name == Trailer) return std::nullopt;
        align();
        const std::string_view body = take(fields[FileSize]);
        align();
        return Member{std::string(name.substr(0, name.find('\0'))), fields[Mode], fields[Time], body};
    }

private:
    std::string_view take(std::size_t size) {
        if (at_ > data_.size() || size > data_.size() - at_) throw InvalidData{};
        at_ += size;
        return data_.substr(at_ - size, size);
    }
    void align() { at_ = roundedUp(at_, 4); }

    static std::uint32_t number(std::string_view digits) {
        const auto bytes = decodeHex(digits);
        if (!bytes) throw InvalidData{};
        std::uint32_t v = 0;
        for (char c : *bytes) v = v << 8 | static_cast<unsigned char>(c);
        return v;
    }

    std::string_view data_;
    std::size_t at_ = 0;
};

std::optional<Extractor::Kind> kindOf(const Member& member) {
    const auto mode = static_cast<mode_t>(member.mode);
    if (S_ISREG(mode)) return Extractor::Kind::File;
    if (S_ISDIR(mode)) return Extractor::Kind::Directory;
    if (S_ISLNK(mode)) return Extractor::Kind::Link;
    return std::nullopt;
}

int extract(bool onlyLists, bool makesParents, bool isVerbose) {
    const std::string data = readInput("-");
    Reader reader(data);
    Extractor extractor;
    bool isWell = true;
    try {
        while (const auto member = reader.next()) {
            const std::string& name = member->name;
            if (onlyLists) {
                out.print(name, '\n');
                if (isVerbose) note(name);
                continue;
            }
            const auto kind = kindOf(*member);
            if (!kind) continue;
            isWell &= reported([&] {
                if (isUnsafeName(name)) throw FileError(name, "unsafe path");
                int code = makesParents ? extractor.makeParents(name) : 0;
                if (code == 0) code = extractor.extract(*kind, name, member->mode, member->time, member->body);
                if (code != 0) throw FileError(name, code);
                if (isVerbose) note(name);
            });
        }
    } catch (const InvalidData&) {
        throw FileError("-", "invalid input");
    }
    return isWell ? 0 : 2;
}

}  // namespace

int runCpio(Args args) {
    Options options(args, "oitdv");
    std::string modes;
    bool makesParents = false, isVerbose = false;
    while (const char option = options.next()) {
        if (option == 'd') makesParents = true;
        else if (option == 'v') isVerbose = true;
        else if (modes.find(option) == modes.npos) modes += option;
    }
    if (modes.size() > 1) usage("conflicting options");
    if (modes.empty()) usage("missing option");
    expectOperands(options.operands(), 0, 0);
    return modes == "o" ? create(isVerbose) : extract(modes == "t", makesParents, isVerbose);
}

}  // namespace toolb
