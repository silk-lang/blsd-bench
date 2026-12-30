#include "files.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <map>
#include <memory>

#include "diag.hpp"
#include "stream.hpp"

namespace toolb {

std::optional<Status> findStatus(const std::string& path, bool follow) {
    Status s;
    if ((follow ? ::stat(path.c_str(), &s) : ::lstat(path.c_str(), &s)) != 0) return std::nullopt;
    return s;
}

Status statusOf(const std::string& path, bool follow) {
    Status s;
    if ((follow ? ::stat(path.c_str(), &s) : ::lstat(path.c_str(), &s)) != 0) throw FileError(path, errno);
    return s;
}

bool isDirectory(const std::string& path) {
    const auto s = findStatus(path, true);
    return s && S_ISDIR(s->st_mode);
}

std::string_view typeName(mode_t mode) {
    if (S_ISREG(mode)) return "regular file";
    if (S_ISDIR(mode)) return "directory";
    if (S_ISLNK(mode)) return "symbolic link";
    if (S_ISFIFO(mode)) return "fifo";
    return "other";
}

std::string modeString(mode_t mode) {
    std::string s = "?rwxrwxrwx";
    if (S_ISREG(mode)) s[0] = '-';
    else if (S_ISDIR(mode)) s[0] = 'd';
    else if (S_ISLNK(mode)) s[0] = 'l';
    else if (S_ISFIFO(mode)) s[0] = 'p';
    for (std::size_t i = 0; i < 9; i++)
        if (!(mode & 0400u >> i)) s[1 + i] = '-';
    return s;
}

// ---------------------------------------------------------------- paths

std::string childPath(std::string_view parent, std::string_view name) {
    std::string path(parent);
    if (!parent.ends_with('/')) path += '/';
    return path += name;
}

std::string lastPart(std::string_view path) {
    const std::size_t end = path.find_last_not_of('/');
    if (end == path.npos) return path.empty() ? "" : "/";
    path = path.substr(0, end + 1);
    return std::string(path.substr(path.rfind('/') + 1));
}

namespace {

/// Calls a function that fills a buffer, with larger ones until it fits.
template <typename Fill>
std::optional<std::string> withBuffer(Fill fill) {
    for (std::string buffer(256, '\0');; buffer.resize(buffer.size() * 2)) {
        const auto n = fill(buffer);
        if (!n) return std::nullopt;
        if (*n < buffer.size()) return buffer.substr(0, *n);
    }
}

}  // namespace

std::optional<std::string> readLink(const std::string& path) {
    return withBuffer([&](std::string& buffer) -> std::optional<std::size_t> {
        const ssize_t n = ::readlink(path.c_str(), buffer.data(), buffer.size());
        return n < 0 ? std::nullopt : std::optional(static_cast<std::size_t>(n));
    });
}

std::optional<std::string> currentDirectory() {
    return withBuffer([&](std::string& buffer) -> std::optional<std::size_t> {
        if (::getcwd(buffer.data(), buffer.size())) return buffer.find('\0');
        return errno == ERANGE ? std::optional(buffer.size()) : std::nullopt;
    });
}

namespace {

/// Follows a path part by part. What a link points to comes before the parts that are left.
class PathResolver {
public:
    PathResolver(const std::string& path, bool isStrict) : whole_(path), isStrict_(isStrict) {}

    std::string run() {
        if (whole_[0] == '/') done_ = "/";
        else if (auto directory = currentDirectory()) done_ = std::move(*directory);
        else fail();
        push(whole_);
        while (partsLeft_ > 0) {
            Step step = std::move(steps_.back());
            steps_.pop_back();
            if (step.endsLink) {
                links_[step.text] = done_;
                continue;
            }
            partsLeft_--;
            if (step.text == "..") done_.resize(std::max<std::size_t>(done_.rfind('/'), 1));
            else if (!step.text.empty() && step.text != ".") enter(childPath(done_, step.text));
        }
        return done_;
    }

private:
    struct Step {
        std::string text;  // The next part of the path, or the link that ends here.
        bool endsLink;
    };

    void push(std::string_view path) {
        for (;;) {
            const std::size_t slash = path.rfind('/');
            steps_.push_back({std::string(path.substr(slash + 1)), false});
            partsLeft_++;
            if (slash == path.npos) return;
            path = path.substr(0, slash);
        }
    }

    void enter(std::string path) {
        const auto status = findStatus(path);
        if (!status) {
            if (isStrict_) fail();
        } else if (!S_ISLNK(status->st_mode)) {
            if (isStrict_ && partsLeft_ > 0 && !S_ISDIR(status->st_mode)) throw FileError(whole_, ENOTDIR);
        } else if (const auto known = links_.find(path); known != links_.end()) {
            if (known->second) {
                done_ = *known->second;
                return;
            }
            // The link is part of its own target.
            if (isStrict_ && !findStatus(path, true)) fail();
        } else if (const auto target = readLink(path)) {
            if (target->starts_with('/')) done_ = "/";
            links_.emplace(path, std::nullopt);
            steps_.push_back({std::move(path), true});
            push(*target);
            return;
        } else if (isStrict_) {
            fail();
        }
        done_ = std::move(path);
    }

    [[noreturn]] void fail() const { throw FileError(whole_, errno); }

    const std::string& whole_;
    bool isStrict_;
    std::string done_;
    std::vector<Step> steps_;  // The next one is the last.
    std::size_t partsLeft_ = 0;
    std::map<std::string, std::optional<std::string>> links_;  // Those seen so far, and where they lead once that is known.
};

}  // namespace

std::string resolvePath(const std::string& path, bool isStrict) { return PathResolver(path, isStrict).run(); }

// ---------------------------------------------------------------- content

std::vector<std::string> listDirectory(const std::string& path) {
    struct Close {
        void operator()(DIR* d) const { ::closedir(d); }
    };
    const std::unique_ptr<DIR, Close> directory(::opendir(path.c_str()));
    if (!directory) throw FileError(path, errno);
    std::vector<std::string> names;
    while (errno = 0, true) {
        const dirent* entry = ::readdir(directory.get());
        if (!entry) break;
        const std::string_view name = entry->d_name;
        if (name != "." && name != "..") names.emplace_back(name);
    }
    if (errno != 0) throw FileError(path, errno);
    std::ranges::sort(names);
    return names;
}

void writeFile(const std::string& path, std::string_view data) {
    int fd;
    do fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    while (fd < 0 && errno == EINTR);
    if (fd < 0) throw FileError(path, errno);
    const Descriptor file(fd);
    if (!writeAll(fd, data)) throw FileError(path, errno);
}

// ---------------------------------------------------------------- changes

std::optional<ModeChange> ModeChange::parse(std::string_view s) {
    ModeChange change;
    if (!s.empty() && s.size() <= 4 && s.find_first_not_of("01234567") == s.npos) {
        mode_t value = 0;
        for (char c : s) value = value * 8 + static_cast<mode_t>(c - '0');
        change.value_ = value;
        return change;
    }
    for (std::size_t i = 0;; i++) {
        Clause clause{};
        for (; i < s.size(); i++) {
            if (s[i] == 'u') clause.who |= 0700;
            else if (s[i] == 'g') clause.who |= 0070;
            else if (s[i] == 'o') clause.who |= 0007;
            else if (s[i] == 'a') clause.who |= 0777;
            else break;
        }
        if (clause.who == 0) clause.who = 0777;
        if (i == s.size() || (s[i] != '+' && s[i] != '-' && s[i] != '=')) return std::nullopt;
        clause.operation = s[i++];
        for (; i < s.size() && s[i] != ','; i++) {
            if (s[i] == 'r') clause.permissions |= 0444;
            else if (s[i] == 'w') clause.permissions |= 0222;
            else if (s[i] == 'x') clause.permissions |= 0111;
            else if (s[i] == 'X') clause.hasCapitalX = true;
            else return std::nullopt;
        }
        change.clauses_.push_back(clause);
        if (i == s.size()) return change;
    }
}

mode_t ModeChange::apply(mode_t mode, bool isDirectory) const {
    if (value_) return *value_;
    for (const Clause& c : clauses_) {
        mode_t bits = c.permissions;
        if (c.hasCapitalX && (isDirectory || mode & 0111)) bits |= 0111;
        bits &= c.who;
        if (c.operation == '+') mode |= bits;
        else if (c.operation == '-') mode &= ~bits;
        else mode = (mode & ~c.who) | bits;
    }
    return mode;
}

std::vector<std::string> destinationsFor(Args operands) {
    if (operands.size() < 2) usage("missing operand");
    const std::string& last = operands.back();
    if (!isDirectory(last)) {
        if (operands.size() > 2) throw FileError(last, ENOTDIR);
        return {last};
    }
    std::vector<std::string> destinations;
    for (const std::string& source : operands.first(operands.size() - 1)) destinations.push_back(childPath(last, lastPart(source)));
    return destinations;
}

namespace {

void copyAttributes(const std::string& to, const Status& from) {
    const timespec times[2] = {modificationTime(from), modificationTime(from)};
    if (::chmod(to.c_str(), from.st_mode & 07777) != 0 || ::utimensat(AT_FDCWD, to.c_str(), times, 0) != 0) throw FileError(to, errno);
}

/// Whether `inner` is `outer` or in it.
bool isInside(const std::string& inner, const std::string& outer) {
    try {
        const std::string in = resolvePath(inner, false), out = resolvePath(outer, false);
        return in == out || in.starts_with(out.ends_with('/') ? out : out + '/');
    } catch (const FileError&) {
        return false;  // There is no current directory.
    }
}

bool copyDirectory(const std::string& from, const std::string& to, const Status& status, bool keepsAttributes) {
    if (isInside(to, from)) {
        diag(from + ": cannot copy a directory into itself");
        return false;
    }
    if (::mkdir(to.c_str(), status.st_mode & 0777) != 0) {
        const int code = errno;
        if (code != EEXIST || !isDirectory(to)) throw FileError(to, code);
    }
    bool isWell = true;
    isWell &= reported([&] {
        for (const std::string& name : listDirectory(from)) isWell &= copyPath(childPath(from, name), childPath(to, name), true, keepsAttributes);
    });
    if (keepsAttributes) copyAttributes(to, status);
    return isWell;
}

void copyOther(const std::string& from, const std::string& to, const Status& status, bool isRecursive, bool keepsAttributes) {
    if (S_ISREG(status.st_mode)) {
        const auto old = findStatus(to, true);
        if (old && old->st_dev == status.st_dev && old->st_ino == status.st_ino) throw FileError(from, "same file");
        writeFile(to, readInput(from));
    } else if (isRecursive && S_ISLNK(status.st_mode)) {
        const auto target = readLink(from);
        if (!target || ::symlink(target->c_str(), to.c_str()) != 0) throw FileError(to, errno);
        return;
    } else if (isRecursive && S_ISFIFO(status.st_mode)) {
        if (::mkfifo(to.c_str(), 0666) != 0) throw FileError(to, errno);
    } else {
        throw FileError(from, EIO);
    }
    if (keepsAttributes) copyAttributes(to, status);
}

}  // namespace

bool copyPath(const std::string& from, const std::string& to, bool isRecursive, bool keepsAttributes) {
    bool isWell = true;
    isWell &= reported([&] {
        const Status status = statusOf(from, !isRecursive);
        if (!S_ISDIR(status.st_mode)) copyOther(from, to, status, isRecursive, keepsAttributes);
        else if (isRecursive) isWell = copyDirectory(from, to, status, keepsAttributes);
        else throw FileError(from, EISDIR);
    });
    return isWell;
}

bool removeTree(const std::string& path, bool isForced) {
    bool isWell = true;
    const bool isListed = reported([&] {
        ChildPaths children(path);
        for (const std::string& name : listDirectory(path)) {
            const std::string& child = children.of(name);
            const bool isGone = reported([&] {
                const auto status = findStatus(child);
                if (status && S_ISDIR(status->st_mode)) isWell &= removeTree(child, isForced);
                else if (status ? ::unlink(child.c_str()) != 0 : !(isForced && errno == ENOENT)) throw FileError(child, errno);
            });
            isWell &= isGone;
        }
    });
    if (!isListed) return false;
    if (::rmdir(path.c_str()) == 0) return isWell;
    if (isWell) FileError(path, errno).report();
    return false;
}

}  // namespace toolb
