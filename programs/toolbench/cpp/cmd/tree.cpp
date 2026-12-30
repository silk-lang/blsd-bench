#include "commands.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

class TreePrinter {
public:
    TreePrinter(bool showsHidden, bool onlyDirectories) : showsHidden_(showsHidden), onlyDirectories_(onlyDirectories) {}

    void walk(const std::string& path) {
        std::vector<Entry> entries;
        try {
            for (const std::string& name : listDirectory(path)) {
                if (name.starts_with('.') && !showsHidden_) continue;
                Entry entry{name, childPath(path, name), {}};
                const auto status = findStatus(entry.path);
                if (!status || (onlyDirectories_ && !S_ISDIR(status->st_mode))) continue;
                entry.mode = status->st_mode;
                entries.push_back(std::move(entry));
            }
        } catch (const FileError&) {
            return;  // It is shown without content.
        }
        for (std::size_t i = 0; i < entries.size(); i++) {
            const Entry& entry = entries[i];
            const bool isLast = i + 1 == entries.size();
            out.print(prefix_, isLast ? "└── " : "├── ", entry.name);
            if (S_ISLNK(entry.mode))
                if (const auto target = readLink(entry.path)) out.print(" -> ", *target);
            out.put('\n');
            if (!S_ISDIR(entry.mode)) {
                files_++;
                continue;
            }
            directories_++;
            const std::size_t length = prefix_.size();
            prefix_ += isLast ? "    " : "│   ";
            walk(entry.path);
            prefix_.resize(length);
        }
    }

    void printSummary() const {
        out.print('\n', directories_, directories_ == 1 ? " directory" : " directories");
        if (!onlyDirectories_) out.print(", ", files_, files_ == 1 ? " file" : " files");
        out.put('\n');
    }

private:
    struct Entry {
        std::string name, path;
        mode_t mode;
    };

    bool showsHidden_, onlyDirectories_;
    std::string prefix_;
    std::uint64_t directories_ = 0, files_ = 0;
};

}  // namespace

int runTree(Args args) {
    Options options(args, "ad");
    bool showsHidden = false, onlyDirectories = false;
    while (const char option = options.next()) {
        if (option == 'a') showsHidden = true;
        if (option == 'd') onlyDirectories = true;
    }
    expectOperands(options.operands(), 0, 1);
    const std::string root = options.operands().empty() ? "." : options.operands()[0];
    TreePrinter printer(showsHidden, onlyDirectories);
    const auto status = findStatus(root);
    const bool isDirectory = status && S_ISDIR(status->st_mode);
    out.print(root, isDirectory ? "\n" : "  [error opening dir]\n");
    if (isDirectory) printer.walk(root);
    printer.printSummary();
    return isDirectory ? 0 : 2;
}

}  // namespace toolb
