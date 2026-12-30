// `gzip`, `gunzip` and `zcat`.
#include "commands.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <array>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "deflate.hpp"
#include "diag.hpp"
#include "digest.hpp"
#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

// ---------------------------------------------------------------- the format (RFC 1952)

struct InvalidData {};

enum Flag : unsigned { HasHeaderSum = 2, HasExtra = 4, HasName = 8, HasComment = 16, Reserved = 0xe0 };

std::string_view take(std::string_view& data, std::size_t size) {
    if (data.size() < size) throw InvalidData{};
    const std::string_view part = data.substr(0, size);
    data.remove_prefix(size);
    return part;
}

template <typename Number>
Number takeNumber(std::string_view& data) {
    return loadWord<Number, std::endian::little>(reinterpret_cast<const Byte*>(take(data, sizeof(Number)).data()));
}

void skipHeader(std::string_view& data) {
    const std::string_view header = take(data, 10);
    if (!header.starts_with("\x1f\x8b\x08")) throw InvalidData{};
    const auto flags = static_cast<unsigned char>(header[3]);
    if (flags & Reserved) throw InvalidData{};
    if (flags & HasExtra) take(data, takeNumber<std::uint16_t>(data));
    for (Flag text : {HasName, HasComment}) {
        if (!(flags & text)) continue;
        const std::size_t end = data.find('\0');
        if (end == data.npos) throw InvalidData{};
        data.remove_prefix(end + 1);
    }
    if (flags & HasHeaderSum) take(data, 2);
}

/// Unpacks all members.
std::string decompress(std::string_view data) {
    std::string result;
    do {
        skipHeader(data);
        const std::size_t start = result.size();
        const auto used = inflate(data, result);
        if (!used) throw InvalidData{};
        take(data, *used);
        const std::string_view content = std::string_view(result).substr(start);
        const auto sum = takeNumber<std::uint32_t>(data), size = takeNumber<std::uint32_t>(data);
        if (sum != crc32(0, content) || size != static_cast<std::uint32_t>(content.size())) throw InvalidData{};
    } while (!data.empty());
    return result;
}

std::string compress(std::string_view data) {
    using namespace std::string_view_literals;
    std::string result("\x1f\x8b\x08\0\0\0\0\0\0\xff"sv);
    deflate(data, result);
    for (std::uint32_t number : {crc32(0, data), static_cast<std::uint32_t>(data.size())}) {
        std::array<Byte, 4> bytes;
        storeWord<std::endian::little>(bytes.data(), number);
        result.append(bytes.begin(), bytes.end());
    }
    return result;
}

// ---------------------------------------------------------------- files

struct Settings {
    bool decompresses, toOutput, keeps = false, isForced = false;
};

constexpr std::string_view Suffix = ".gz";

/// Makes a file with the mode and the time of another one.
void writeLike(const std::string& path, std::string_view data, const Status& status) {
    const Descriptor to(::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600));
    if (!to || !writeAll(to.get(), data) || ::fchmod(to.get(), status.st_mode & 07777) != 0) throw FileError(path, errno);
    const std::array<timespec, 2> times{modificationTime(status), modificationTime(status)};
    if (::utimensat(AT_FDCWD, path.c_str(), times.data(), 0) != 0) throw FileError(path, errno);
}

void convert(const std::string& name, const Settings& settings) {
    const bool toOutput = settings.toOutput || name == "-";
    if (settings.decompresses && !toOutput && !name.ends_with(Suffix)) throw FileError(name, "unknown suffix");
    std::string data = readInput(name);
    try {
        data = settings.decompresses ? decompress(data) : compress(data);
    } catch (const InvalidData&) {
        throw FileError(name, "invalid input");
    }
    if (toOutput) return out.write(data);

    const Status status = statusOf(name, true);
    const std::string target = settings.decompresses ? name.substr(0, name.size() - Suffix.size()) : name + std::string(Suffix);
    if (!settings.isForced && findStatus(target)) throw FileError(target, "File exists");
    writeLike(target, data, status);
    if (!settings.keeps && ::unlink(name.c_str()) != 0) throw FileError(name, errno);
}

int run(Args args, std::string_view letters, Settings settings) {
    Options options(args, letters);
    while (const char option = options.next()) {
        if (option == 'c') settings.toOutput = true;
        if (option == 'd') settings.decompresses = true;
        if (option == 'k') settings.keeps = true;
        if (option == 'f') settings.isForced = true;
    }
    int status = 0;
    for (const std::string& name : inputOperands(options.operands()))
        if (!reported([&] { convert(name, settings); })) status = 2;
    return status;
}

}  // namespace

int runGzip(Args args) { return run(args, "cdkf", {.decompresses = false, .toOutput = false}); }
int runGunzip(Args args) { return run(args, "ckf", {.decompresses = true, .toOutput = false}); }
int runZcat(Args args) { return run(args, "", {.decompresses = true, .toOutput = true}); }

}  // namespace toolb
