#include "commands.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// Positions from 1 on.
struct Range {
    std::size_t first = 1, last = SIZE_MAX;
};

/// A list like `1,3-5,7-`. Returns its ranges in order, without any that overlap or touch.
std::vector<Range> parseList(const std::string& list) {
    const auto position = [&](std::string_view s) {
        const auto v = parseCount(s);
        if (!v || *v == 0) usage("invalid argument: ", list);
        return static_cast<std::size_t>(*v);
    };
    std::vector<Range> ranges;
    for (std::string_view rest = list;;) {
        const std::size_t comma = rest.find(',');
        const std::string_view part = rest.substr(0, comma);
        const std::size_t dash = part.find('-');
        const std::string_view first = part.substr(0, dash);
        Range range;
        if (dash == part.npos) {
            range.first = range.last = position(first);
        } else {
            const std::string_view last = part.substr(dash + 1);
            if (part.size() == 1) usage("invalid argument: ", list);
            if (!first.empty()) range.first = position(first);
            if (!last.empty()) range.last = position(last);
            if (range.first > range.last) usage("invalid argument: ", list);
        }
        ranges.push_back(range);
        if (comma == rest.npos) break;
        rest.remove_prefix(comma + 1);
    }
    std::ranges::sort(ranges, {}, &Range::first);
    std::vector<Range> merged;
    for (const Range& r : ranges) {
        if (!merged.empty() && r.first - 1 <= merged.back().last) merged.back().last = std::max(merged.back().last, r.last);
        else merged.push_back(r);
    }
    return merged;
}

void cutBytes(std::string_view text, const std::vector<Range>& ranges) {
    for (const Range& r : ranges) {
        if (r.first > text.size()) break;
        out.write(text.substr(r.first - 1, r.last - r.first + 1));
    }
}

void cutFields(std::string_view text, const std::vector<Range>& ranges, char separator) {
    bool isFirst = true;
    auto range = ranges.begin();
    for (std::size_t field = 1;; field++) {
        const std::size_t end = text.find(separator);
        while (range != ranges.end() && range->last < field) ++range;
        if (range == ranges.end()) return;
        if (range->first <= field) {
            if (!std::exchange(isFirst, false)) out.put(separator);
            out.write(text.substr(0, end));
        }
        if (end == text.npos) return;
        text.remove_prefix(end + 1);
    }
}

}  // namespace

int runCut(Args args) {
    Options options(args, "sb:f:d:");
    std::optional<std::string> bytes, fields, separatorText;
    bool skipsOthers = false;
    while (const char option = options.next()) {
        if (option == 's') skipsOthers = true;
        if (option == 'b') bytes = options.value();
        if (option == 'f') fields = options.value();
        if (option == 'd') separatorText = options.value();
    }
    if (bytes && fields) usage("conflicting options");
    if (!bytes && !fields) usage("missing option");
    const std::vector<Range> ranges = parseList(bytes ? *bytes : *fields);
    const char separator = separatorText ? byteArgument(*separatorText) : '\t';
    LineReader in(inputOperand(options.operands()));

    while (const auto line = in.next()) {
        const std::string_view text = withoutLf(*line);
        if (bytes) cutBytes(text, ranges);
        else if (text.find(separator) != text.npos) cutFields(text, ranges, separator);
        else if (skipsOthers) continue;
        else out.write(text);
        out.put('\n');
    }
    return 0;
}

}  // namespace toolb
