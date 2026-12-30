#include "commands.hpp"

#include <algorithm>
#include <optional>
#include <string>

#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// Fills lines with words.
class Filler {
public:
    Filler(std::string_view indent, std::uint64_t width) : indent_(indent), width_(width) {}

    void add(std::string_view word) {
        if (used_ > 0 && used_ + 1 + word.size() <= width_) {
            out.put(' ');
            used_ += 1 + word.size();
        } else {
            if (used_ > 0) out.put('\n');
            out.write(indent_);
            used_ = indent_.size() + word.size();
        }
        out.write(word);
    }

private:
    std::string_view indent_;
    std::uint64_t width_, used_ = 0;
};

constexpr std::string_view Blanks = " \t";

}  // namespace

int runFmt(Args args) {
    Options options(args, "w:");
    std::optional<std::string> widthText;
    while (options.next()) widthText = options.value();
    const auto width = static_cast<std::uint64_t>(widthText ? positiveArgument(*widthText) : 75);
    const std::string data = readInput(inputOperand(options.operands()));

    // Paragraphs are separated by lines that are blank, and are indented like their first line.
    std::optional<Filler> paragraph;
    for (std::string_view line : splitLines(data)) {
        line = withoutLf(line);
        std::size_t begin = line.find_first_not_of(Blanks);
        if (begin == line.npos) {
            if (paragraph) out.put('\n');
            out.put('\n');
            paragraph.reset();
            continue;
        }
        if (!paragraph) paragraph.emplace(line.substr(0, begin), width);
        while (begin != line.npos) {
            const std::size_t end = std::min(line.find_first_of(Blanks, begin), line.size());
            paragraph->add(line.substr(begin, end - begin));
            begin = line.find_first_not_of(Blanks, end);
        }
    }
    if (paragraph) out.put('\n');
    return 0;
}

}  // namespace toolb
