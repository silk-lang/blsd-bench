#include "commands.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "diag.hpp"
#include "files.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// Whether a set like `a-z_` or `!a-z` has a byte.
bool isInSet(std::string_view set, unsigned char c) {
    const bool isNegated = set.starts_with('!') || set.starts_with('^');
    set.remove_prefix(isNegated);
    bool isFound = false;
    for (std::size_t i = 0; i < set.size(); i++) {
        const auto first = static_cast<unsigned char>(set[i]);
        auto last = first;
        if (i + 2 < set.size() && set[i + 1] == '-') last = static_cast<unsigned char>(set[i += 2]);
        isFound |= first <= c && c <= last;
    }
    return isFound != isNegated;
}

/// Where the set at the start of a pattern ends. A `]` at the start of a set is part of it. If there is no end, the `[`
/// stands for itself.
std::size_t endOfSet(std::string_view pattern) {
    std::size_t begin = 1;
    if (begin < pattern.size() && (pattern[begin] == '!' || pattern[begin] == '^')) begin++;
    if (begin < pattern.size() && pattern[begin] == ']') begin++;
    return pattern.find(']', begin);
}

bool matchesGlob(std::string_view pattern, std::string_view name) {
    while (!pattern.empty()) {
        if (pattern[0] == '*') {
            pattern.remove_prefix(std::min(pattern.find_first_not_of('*'), pattern.size()));
            if (pattern.empty()) return true;
            for (std::size_t i = 0; i <= name.size(); i++)
                if (matchesGlob(pattern, name.substr(i))) return true;
            return false;
        }
        if (name.empty()) return false;
        const char c = name[0];
        name.remove_prefix(1);
        if (pattern[0] == '[') {
            if (const std::size_t end = endOfSet(pattern); end != pattern.npos) {
                if (!isInSet(pattern.substr(1, end - 1), static_cast<unsigned char>(c))) return false;
                pattern.remove_prefix(end + 1);
                continue;
            }
        }
        const bool isAny = pattern[0] == '?';
        if (pattern[0] == '\\' && pattern.size() > 1) pattern.remove_prefix(1);
        if (!isAny && pattern[0] != c) return false;
        pattern.remove_prefix(1);
    }
    return name.empty();
}

class Finder {
public:
    explicit Finder(Args expression) {
        while (!expression.empty()) {
            const std::string& test = expression[0];
            expression = expression.subspan(1);
            if (test == "-print") continue;
            if (test == "-empty") {
                onlyEmpty_ = true;
                continue;
            }
            if (test != "-name" && test != "-type" && test != "-maxdepth" && test != "-mindepth") usage("invalid argument: ", test);
            if (expression.empty()) usage("missing argument: ", test);
            const std::string& value = expression[0];
            expression = expression.subspan(1);
            if (test == "-name") {
                names_.push_back(value);
            } else if (test == "-type") {
                if (value != "f" && value != "d" && value != "l") usage("invalid argument: ", value);
                types_.push_back(value == "f" ? S_IFREG : value == "d" ? S_IFDIR : S_IFLNK);
            } else {
                (test == "-maxdepth" ? most_ : least_) = countArgument(value);
            }
        }
    }

    bool run(const std::string& path) {
        reported_ = true;
        check([&] { visit({path, lastPart(path), statusOf(path)}, 0); });
        return reported_;
    }

private:
    struct Place {
        const std::string& path;
        std::string_view name;
        const Status& status;
    };

    bool matches(const Place& p) const {
        const mode_t type = p.status.st_mode & S_IFMT;
        return std::ranges::all_of(names_, [&](std::string_view pattern) { return matchesGlob(pattern, p.name); })
            && std::ranges::all_of(types_, [&](mode_t wanted) { return type == wanted; }) && (!onlyEmpty_ || isEmpty(p));
    }

    static bool isEmpty(const Place& p) {
        if (S_ISREG(p.status.st_mode)) return p.status.st_size == 0;
        if (!S_ISDIR(p.status.st_mode)) return false;
        try {
            return listDirectory(p.path).empty();
        } catch (const FileError&) {
            return false;
        }
    }

    void visit(const Place& place, std::int64_t depth) {
        if (depth >= least_ && matches(place)) out.print(place.path, '\n');
        if (!S_ISDIR(place.status.st_mode) || depth >= most_) return;
        check([&] {
            ChildPaths children(place.path);
            for (const std::string& name : listDirectory(place.path)) {
                const std::string& path = children.of(name);
                check([&] { visit({path, name, statusOf(path)}, depth + 1); });
            }
        });
    }

    template <typename Action>
    void check(Action&& action) {
        reported_ &= reported(action);
    }

    std::vector<std::string_view> names_;  // Patterns.
    std::vector<mode_t> types_;
    bool onlyEmpty_ = false;
    std::int64_t least_ = 0, most_ = INT64_MAX;
    bool reported_ = true;  // Whether there were no errors.
};

}  // namespace

int runFind(Args args) {
    const auto expression = std::ranges::find_if(args, [](const std::string& arg) { return arg.starts_with('-'); });
    const auto paths = static_cast<std::size_t>(expression - args.begin());
    Finder finder(args.subspan(paths));
    const std::string here = ".";
    int status = 0;
    for (const std::string& path : operandsOr(args.first(paths), here))
        if (!finder.run(path)) status = 2;
    return status;
}

}  // namespace toolb
