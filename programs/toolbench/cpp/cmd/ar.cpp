#include "commands.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "diag.hpp"
#include "files.hpp"
#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

constexpr std::string_view Magic = "!<arch>\n";

struct Member {
    std::string name, body;
};

struct InvalidData {};

/// Without the spaces at the end of a field.
std::string_view trimmed(std::string_view field) { return field.substr(0, field.find_last_not_of(' ') + 1); }

class Archive {
public:
    static Archive parse(std::string_view data) {
        constexpr std::size_t HeaderSize = 60;
        if (!data.starts_with(Magic)) throw InvalidData{};
        data.remove_prefix(Magic.size());
        Archive archive;
        while (!data.empty()) {
            const std::string_view header = data.substr(0, HeaderSize);
            if (header.size() < HeaderSize || !header.ends_with("`\n")) throw InvalidData{};
            data.remove_prefix(HeaderSize);
            std::string_view name = trimmed(header.substr(0, 16));
            if (name.ends_with('/')) name.remove_suffix(1);
            const std::string_view digits = trimmed(header.substr(48, 10));
            if (digits.empty() || !std::ranges::all_of(digits, isDigit)) throw InvalidData{};
            const std::size_t size = std::stoull(std::string(digits));
            if (size > data.size()) throw InvalidData{};
            archive.members.push_back({std::string(name), std::string(data.substr(0, size))});
            data.remove_prefix(std::min(size + size % 2, data.size()));
        }
        return archive;
    }

    std::string format() const {
        std::string data(Magic);
        const auto field = [&](std::string_view text, std::size_t width) {
            data += text;
            data.append(width - text.size(), ' ');
        };
        for (const auto& [name, body] : members) {
            field(name + '/', 16);
            field("0", 12);
            field("0", 6);
            field("0", 6);
            field("644", 8);
            field(std::to_string(body.size()), 10);
            data += "`\n";
            data += body;
            if (body.size() % 2 == 1) data += '\n';
        }
        return data;
    }

    auto find(std::string_view name) { return std::ranges::find(members, name, &Member::name); }

    std::vector<Member> members;
};

void replace(Archive& archive, const std::string& file, bool isVerbose) {
    const std::string name = file.substr(file.rfind('/') + 1);
    if (name.size() > 15) throw FileError(file, "name too long");
    std::string body = readInput(file);
    if (const auto old = archive.find(name); old != archive.members.end()) old->body = std::move(body);
    else archive.members.push_back({name, std::move(body)});
    if (isVerbose) out.print("a - ", name, '\n');
}

void remove(Archive& archive, const std::string& name, bool isVerbose) {
    const auto member = archive.find(name);
    if (member == archive.members.end()) throw FileError(name, "not found");
    archive.members.erase(member);
    if (isVerbose) out.print("d - ", name, '\n');
}

/// Lists, prints or extracts a member.
void show(const Member& member, char action, bool isVerbose) {
    switch (action) {
    case 't':
        if (isVerbose) out.print("rw-r--r-- 0/0 ", member.body.size(), ' ');
        out.print(member.name, '\n');
        break;
    case 'p': out.write(member.body); break;
    default:
        writeFile(member.name, member.body);
        if (isVerbose) out.print("x - ", member.name, '\n');
    }
}

Archive readArchive(const std::string& path, bool canBeMissing) {
    std::string data(Magic);
    if (!canBeMissing || findStatus(path, true) || errno != ENOENT) data = readInput(path);
    try {
        return Archive::parse(data);
    } catch (const InvalidData&) {
        throw FileError(path, "invalid input");
    }
}

}  // namespace

int runAr(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 1, SIZE_MAX);
    const std::string_view key = operands[0];
    if (key.empty() || std::string_view("rdtxp").find(key[0]) == key.npos || key.find_first_not_of("cv", 1) != key.npos) usage("invalid argument: ", key);
    expectOperands(operands, 2, SIZE_MAX);
    const char action = key[0];
    const bool isVerbose = key.find('v') != key.npos;
    const std::string& path = operands[1];
    const Args names = operands.subspan(2);

    Archive archive = readArchive(path, action == 'r');
    bool isWell = true;
    if (action == 'r' || action == 'd') {
        for (const std::string& name : names) isWell &= reported([&] { (action == 'r' ? replace : remove)(archive, name, isVerbose); });
        writeFile(path, archive.format());
        return isWell ? 0 : 2;
    }
    // For each name, all members that have it.
    std::vector<const Member*> chosen;
    for (const Member& member : archive.members)
        if (names.empty()) chosen.push_back(&member);
    for (const std::string& name : names) {
        const std::size_t before = chosen.size();
        for (const Member& member : archive.members)
            if (member.name == name) chosen.push_back(&member);
        if (chosen.size() > before) continue;
        FileError(name, "not found").report();
        isWell = false;
    }
    for (const Member* member : chosen) isWell &= reported([&] { show(*member, action, isVerbose); });
    return isWell ? 0 : 2;
}

}  // namespace toolb
