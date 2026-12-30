#include "commands.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "archive.hpp"
#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

struct Settings {
    std::string archive = "-";
    std::optional<std::string> directory;
    bool isVerbose = false;

    void enterDirectory() const {
        if (directory && ::chdir(directory->c_str()) != 0) throw FileError(*directory, errno);
    }
};

/// Adds zeros until the size is a multiple of `unit`.
void fillUp(std::string& data, std::size_t unit) { data.resize((data.size() + unit - 1) / unit * unit); }

class Packer {
public:
    explicit Packer(bool isVerbose) : isVerbose_(isVerbose) {}

    /// Adds a file or a directory with all that is in it.
    void add(const std::string& path) {
        isWell_ &= reported([&] {
            const Status status = statusOf(path);
            TarMember member{path, {}, '0', status.st_mode & 07777u, 0, static_cast<std::uint64_t>(status.st_mtime), {}};
            std::string body;
            if (S_ISDIR(status.st_mode)) {
                member.type = '5';
                if (!path.ends_with('/')) member.name += '/';
            } else if (S_ISLNK(status.st_mode)) {
                member.type = '2';
                const auto target = readLink(path);
                if (!target) throw FileError(path, errno);
                member.link = *target;
            } else if (S_ISREG(status.st_mode)) {
                body = readInput(path);
            } else {
                throw FileError(path, EIO);
            }
            member.size = body.size();
            isWell_ &= reported([&] {
                const auto header = tarHeader(member);
                if (!header) throw FileError(path, "name too long");
                data_.append(header->begin(), header->end());
                data_ += body;
                fillUp(data_, header->size());
                if (isVerbose_) note(member.name);
            });
            if (member.type != '5') return;
            for (const std::string& name : listDirectory(path)) add(childPath(path, name));
        });
    }

    /// Two empty blocks at the end, and then records of 20 blocks.
    std::string finish() {
        data_.append(2 * TarBlock().size(), '\0');
        fillUp(data_, 20 * TarBlock().size());
        return std::move(data_);
    }
    bool isWell() const { return isWell_; }

private:
    std::string data_;
    bool isVerbose_, isWell_ = true;
};

int create(const Settings& settings, Args paths) {
    expectOperands(paths, 1, SIZE_MAX);
    Descriptor file;
    if (settings.archive != "-") {
        file = Descriptor(::open(settings.archive.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666));
        if (!file) throw FileError(settings.archive, errno);
    }
    settings.enterDirectory();
    Packer packer(settings.isVerbose);
    for (const std::string& path : paths) packer.add(path);
    const std::string data = packer.finish();
    if (!file) out.write(data);
    else if (!writeAll(file.get(), data)) throw FileError(settings.archive, errno);
    return packer.isWell() ? 0 : 2;
}

std::string_view withoutSlashes(std::string_view name) { return name.substr(0, name.find_last_not_of('/') + 1); }

/// The names of what to list or to extract. All, if there are none.
class Selection {
public:
    explicit Selection(Args names) {
        for (const std::string& name : names) choices_.push_back({name});
    }

    bool has(std::string_view member) {
        member = withoutSlashes(member);
        bool isSelected = choices_.empty();
        for (Choice& choice : choices_) {
            const std::string_view name = withoutSlashes(choice.name);
            if (!member.starts_with(name) || (member.size() > name.size() && member[name.size()] != '/')) continue;
            choice.isFound = true;
            isSelected = true;
        }
        return isSelected;
    }

    /// Reports names that were not there. Returns whether there were none.
    bool check() const {
        for (const Choice& choice : choices_)
            if (!choice.isFound) FileError(choice.name, "not found").report();
        return std::ranges::all_of(choices_, &Choice::isFound);
    }

private:
    struct Choice {
        std::string name;
        bool isFound = false;
    };
    std::vector<Choice> choices_;
};

std::optional<Extractor::Kind> kindOf(const TarMember& member) {
    switch (member.type) {
    case '\0':
    case '0': return Extractor::Kind::File;
    case '5': return Extractor::Kind::Directory;
    case '2': return Extractor::Kind::Link;
    default: return std::nullopt;
    }
}

void list(const TarMember& member, Extractor::Kind kind, bool isVerbose) {
    if (isVerbose) {
        const mode_t type = kind == Extractor::Kind::File ? S_IFREG : kind == Extractor::Kind::Directory ? S_IFDIR : S_IFLNK;
        out.print(modeString(type | static_cast<mode_t>(member.mode & 0777)), ' ', member.size, ' ');
    }
    out.print(member.name);
    if (isVerbose && kind == Extractor::Kind::Link) out.print(" -> ", member.link);
    out.put('\n');
}

/// Lists the members, or extracts them.
int readArchive(const Settings& settings, Args names, bool extracts) {
    const std::string data = readInput(settings.archive);
    settings.enterDirectory();
    Selection selection(names);
    Extractor extractor;
    bool isWell = true;
    try {
        for (std::string_view rest = data; const auto member = takeTarMember(rest);) {
            const auto kind = kindOf(*member);
            if (!kind || !selection.has(member->name)) continue;
            if (!extracts) {
                list(*member, *kind, settings.isVerbose);
                continue;
            }
            isWell &= reported([&] {
                if (isUnsafeName(member->name)) throw FileError(member->name, "unsafe path");
                int code = extractor.makeParents(member->name);
                if (code == 0) code = extractor.extract(*kind, member->name, member->mode, static_cast<std::int64_t>(member->time), *kind == Extractor::Kind::Link ? std::string_view(member->link) : member->body);
                if (code != 0) throw FileError(member->name, code);
                if (settings.isVerbose) note(member->name);
            });
        }
    } catch (const BadArchive&) {
        throw FileError(settings.archive, "invalid input");
    }
    return selection.check() && isWell ? 0 : 2;
}

}  // namespace

int runTar(Args args) {
    Options options(args, "ctxvf:C:");
    Settings settings;
    std::string modes;
    while (const char option = options.next()) {
        switch (option) {
        case 'v': settings.isVerbose = true; break;
        case 'f': settings.archive = options.value(); break;
        case 'C': settings.directory = options.value(); break;
        default:
            if (modes.find(option) == modes.npos) modes += option;
        }
    }
    if (modes.size() > 1) usage("conflicting options");
    if (modes.empty()) usage("missing option");
    if (modes == "c") return create(settings, options.operands());
    return readArchive(settings, options.operands(), modes == "x");
}

}  // namespace toolb
