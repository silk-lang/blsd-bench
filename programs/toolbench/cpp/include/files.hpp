// Files and directories. Unless noted otherwise, problems are thrown as `FileError`.
#pragma once

#include <sys/stat.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "options.hpp"

namespace toolb {

using Status = struct stat;

/// Follows a symbolic link at the end of the path only if asked to.
Status statusOf(const std::string& path, bool follow = false);
/// The same, but nothing (and errno) if there is a problem.
std::optional<Status> findStatus(const std::string& path, bool follow = false);
bool isDirectory(const std::string& path);

inline timespec modificationTime(const Status& status) {
#ifdef __APPLE__
    return status.st_mtimespec;
#else
    return status.st_mtim;
#endif
}

/// `regular file`, `directory` and so on.
std::string_view typeName(mode_t mode);
/// As in `drwxr-xr-x`.
std::string modeString(mode_t mode);

// ---------------------------------------------------------------- paths

std::string childPath(std::string_view parent, std::string_view name);
/// Makes the paths of what is in a directory, one after the other in the same buffer.
class ChildPaths {
public:
    explicit ChildPaths(std::string_view parent) : path_(parent) {
        if (!parent.ends_with('/')) path_ += '/';
        start_ = path_.size();
    }
    /// Valid until the next call.
    const std::string& of(std::string_view name) {
        path_.resize(start_);
        return path_ += name;
    }

private:
    std::string path_;
    std::size_t start_;  // Where the name begins.
};

/// The last part of a path. `/` if there are only slashes.
std::string lastPart(std::string_view path);
/// Where a symbolic link points to. Nothing (and errno) if it is none.
std::optional<std::string> readLink(const std::string& path);
/// Nothing (and errno) if it is unknown.
std::optional<std::string> currentDirectory();
/// The absolute path without symbolic links. If strict, all of it has to exist.
std::string resolvePath(const std::string& path, bool isStrict);

// ---------------------------------------------------------------- content

/// The names in a directory in the order of their bytes, without `.` and `..`.
std::vector<std::string> listDirectory(const std::string& path);
/// Makes a file or replaces what is in it.
void writeFile(const std::string& path, std::string_view data);

// ---------------------------------------------------------------- changes

/// The mode operand of `chmod` and `mkdir`: octal digits or clauses like `u+rw,go-w`.
class ModeChange {
public:
    static std::optional<ModeChange> parse(std::string_view s);
    mode_t apply(mode_t mode, bool isDirectory) const;

private:
    struct Clause {
        mode_t who;
        char operation;
        mode_t permissions;  // For everybody.
        bool hasCapitalX;    // Execution, if it is a directory or somebody may execute it already.
    };
    std::optional<mode_t> value_;
    std::vector<Clause> clauses_;
};

/// Where the operands before the last one go, which is a directory or, for one source, the new name.
std::vector<std::string> destinationsFor(Args operands);
/// Copies a file or, if recursive, anything. Reports problems, and returns whether there were none.
bool copyPath(const std::string& from, const std::string& to, bool isRecursive, bool keepsAttributes);
/// Removes a directory with everything in it. If forced, it does not matter if something is gone already.
/// Reports problems, and returns whether there were none.
bool removeTree(const std::string& path, bool isForced);

}  // namespace toolb
