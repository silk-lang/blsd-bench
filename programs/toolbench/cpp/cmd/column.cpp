#include "commands.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
namespace {

using Lines = std::vector<std::string_view>;

void printTable(const Lines& lines, std::string_view separators, std::string_view gap) {
    std::vector<Lines> rows;
    std::vector<std::size_t> widths;
    for (std::string_view line : lines) {
        Lines& row = rows.emplace_back();
        for (std::size_t end = 0;;) {
            const std::size_t begin = line.find_first_not_of(separators, end);
            if (begin == line.npos) break;
            end = std::min(line.find_first_of(separators, begin), line.size());
            row.push_back(line.substr(begin, end - begin));
        }
        if (row.size() > widths.size()) widths.resize(row.size());
        for (std::size_t i = 0; i < row.size(); i++) widths[i] = std::max(widths[i], row[i].size());
    }
    for (const Lines& row : rows) {
        for (std::size_t i = 0; i < row.size(); i++) {
            out.write(row[i]);
            if (i + 1 == row.size()) {
                out.put('\n');
            } else {
                out.repeat(' ', widths[i] - row[i].size());
                out.write(gap);
            }
        }
    }
}

/// Fills columns from top to bottom.
void printColumns(const Lines& lines, std::size_t width) {
    if (lines.empty()) return;
    const std::size_t longest = std::ranges::max(lines, {}, &std::string_view::size).size();
    const std::size_t columnWidth = (longest + 7) / 8 * 8;
    const std::size_t columns = std::max<std::size_t>(width / columnWidth, 1);
    const std::size_t rows = (lines.size() + columns - 1) / columns;
    for (std::size_t row = 0; row < rows; row++) {
        for (std::size_t i = row; i < lines.size(); i += rows) {
            out.write(lines[i]);
            if (i + rows < lines.size()) out.repeat(' ', columnWidth - lines[i].size());
        }
        out.put('\n');
    }
}

}  // namespace

int runColumn(Args args) {
    Options options(args, "ts:o:c:");
    bool isTable = false;
    std::optional<std::string> separators, gap, widthText;
    while (const char option = options.next()) {
        if (option == 't') isTable = true;
        if (option == 's') separators = options.value();
        if (option == 'o') gap = options.value();
        if (option == 'c') widthText = options.value();
    }
    if (!isTable && (separators || gap)) usage("missing option");
    const auto width = static_cast<std::size_t>(widthText ? positiveArgument(*widthText) : 80);
    if (separators && separators->empty()) usage("invalid argument: ", "");
    const std::string data = readInput(inputOperand(options.operands()));
    Lines lines = splitLines(data);
    for (std::string_view& line : lines) line = withoutLf(line);
    std::erase_if(lines, [](std::string_view line) { return line.empty(); });
    if (isTable) printTable(lines, separators.value_or(" \t"), gap.value_or("  "));
    else printColumns(lines, width);
    return 0;
}

}  // namespace toolb
