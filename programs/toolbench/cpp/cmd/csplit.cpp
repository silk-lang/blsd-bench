#include "commands.hpp"

#include <unistd.h>

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "diag.hpp"
#include "files.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// Writes the pieces of a file and prints their sizes.
class Splitter {
public:
    Splitter(std::string prefix, std::size_t digits) : prefix_(std::move(prefix)), digits_(digits) {}

    void add(std::span<const std::string_view> lines) {
        const std::string_view piece = lines.empty() ? std::string_view() : std::string_view(lines.front().begin(), lines.back().end());
        std::string number = std::to_string(names_.size());
        if (number.size() < digits_) number.insert(0, digits_ - number.size(), '0');
        writeFile(prefix_ + number, piece);
        names_.push_back(prefix_ + number);
        out.print(piece.size(), '\n');
    }

    /// Ends the command without leaving any pieces.
    [[noreturn]] void fail(const std::string& pattern, std::string_view problem) const {
        for (const std::string& name : names_) ::unlink(name.c_str());
        usage(pattern, problem);
    }

private:
    std::string prefix_;
    std::size_t digits_;
    std::vector<std::string> names_;
};

bool isText(const std::string& pattern) { return pattern.size() >= 2 && pattern.front() == '/' && pattern.back() == '/'; }

}  // namespace

int runCsplit(Args args) {
    Options options(args, "f:n:");
    std::string prefix = "xx";
    std::optional<std::string> digitsText;
    while (const char option = options.next()) {
        if (option == 'f') prefix = options.value();
        if (option == 'n') digitsText = options.value();
    }
    Splitter splitter(prefix, static_cast<std::size_t>(digitsText ? positiveArgument(*digitsText) : 2));
    const Args operands = options.operands();
    expectOperands(operands, 2, SIZE_MAX);
    const Args patterns = operands.subspan(1);
    for (const std::string& pattern : patterns)
        if (parseCount(pattern).value_or(0) == 0 && !isText(pattern)) usage("invalid argument: ", pattern);
    const std::string data = readInput(operands[0]);
    const std::vector<std::string_view> all = splitLines(data);
    const std::span<const std::string_view> lines(all);

    std::size_t at = 0;
    bool isFirst = true;
    for (const std::string& pattern : patterns) {
        std::size_t next;
        if (const auto number = parseCount(pattern)) {
            next = static_cast<std::size_t>(*number) - 1;
            if (next < at || next > lines.size() || (next == at && !isFirst)) splitter.fail(pattern, ": line number out of range");
        } else {
            const std::string text = pattern.substr(1, pattern.size() - 2);
            next = isFirst ? at : at + 1;
            while (next < lines.size() && withoutLf(lines[next]).find(text) == std::string_view::npos) next++;
            if (next >= lines.size()) splitter.fail(pattern, ": match not found");
        }
        splitter.add(lines.subspan(at, next - at));
        at = next;
        isFirst = false;
    }
    splitter.add(lines.subspan(at));
    return 0;
}

}  // namespace toolb
