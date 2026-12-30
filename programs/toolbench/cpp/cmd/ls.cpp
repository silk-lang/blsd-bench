#include "commands.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

struct Entry {
    std::string path;
    Status status;
};

void printEntry(const std::string& path, std::string_view name, const Status& status, bool isLong) {
    if (!isLong) return out.print(name, '\n');
    out.print(modeString(status.st_mode), ' ');
    if (S_ISDIR(status.st_mode)) out.put('-');
    else out.print(status.st_size);
    out.print(' ', name);
    if (S_ISLNK(status.st_mode))
        if (const auto target = readLink(path)) out.print(" -> ", *target);
    out.put('\n');
}

}  // namespace

int runLs(Args args) {
    Options options(args, "ald");
    bool showsHidden = false, isLong = false, showsDirectories = false;
    while (const char option = options.next()) {
        if (option == 'a') showsHidden = true;
        if (option == 'l') isLong = true;
        if (option == 'd') showsDirectories = true;
    }
    const std::string here = ".";
    const Args operands = operandsOr(options.operands(), here);
    std::vector<Entry> files, directories;
    bool isWell = true;
    for (const std::string& path : operands) {
        isWell &= reported([&] {
            const Status status = statusOf(path);
            (S_ISDIR(status.st_mode) && !showsDirectories ? directories : files).push_back({path, status});
        });
    }
    std::ranges::sort(files, {}, &Entry::path);
    std::ranges::sort(directories, {}, &Entry::path);

    for (const Entry& file : files) printEntry(file.path, file.path, file.status, isLong);
    bool isFirst = files.empty();
    for (const Entry& directory : directories) {
        if (!std::exchange(isFirst, false)) out.put('\n');
        if (operands.size() > 1) out.print(directory.path, ":\n");
        isWell &= reported([&] {
            ChildPaths children(directory.path);
            for (const std::string& name : listDirectory(directory.path)) {
                if (name.starts_with('.') && !showsHidden) continue;
                const std::string& path = children.of(name);
                isWell &= reported([&] { printEntry(path, name, statusOf(path), isLong); });
            }
        });
    }
    return isWell ? 0 : 2;
}

}  // namespace toolb
