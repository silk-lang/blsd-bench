#include "commands.hpp"

#include <algorithm>
#include <compare>
#include <optional>
#include <string>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// A decimal number of any size. Zero has no digits and no sign.
struct Decimal {
    int sign = 0;
    std::string_view whole, fraction;  // Without zeros that do not matter.

    static Decimal parse(std::string_view s) {
        s.remove_prefix(std::min(s.find_first_not_of(" \t"), s.size()));
        const bool isNegative = s.starts_with('-');
        s.remove_prefix(isNegative);
        const auto takeDigits = [&s] {
            const auto end = std::ranges::find_if_not(s, isDigit);
            const std::string_view digits(s.begin(), end);
            s.remove_prefix(digits.size());
            return digits;
        };
        Decimal d;
        d.whole = takeDigits();
        d.whole.remove_prefix(std::min(d.whole.find_first_not_of('0'), d.whole.size()));
        if (s.starts_with('.')) {
            s.remove_prefix(1);
            d.fraction = takeDigits();
            d.fraction = d.fraction.substr(0, d.fraction.find_last_not_of('0') + 1);
        }
        if (!d.whole.empty() || !d.fraction.empty()) d.sign = isNegative ? -1 : 1;
        return d;
    }

    std::strong_ordering operator<=>(const Decimal& other) const {
        if (sign != other.sign || sign == 0) return sign <=> other.sign;
        auto order = whole.size() <=> other.whole.size();
        if (order == 0) order = whole <=> other.whole;
        if (order == 0) order = fraction <=> other.fraction;
        return sign < 0 ? 0 <=> order : order;
    }
};

/// Everything from a field on. Fields are separated by blanks, unless there is a separator. They count from 1, and 0
/// stands for the whole line.
std::string_view fieldKey(std::string_view line, std::int64_t field, std::optional<char> separator) {
    if (field == 0) return line;
    if (separator) {
        for (std::int64_t i = 1; i < field; i++) {
            const std::size_t at = line.find(*separator);
            if (at == line.npos) return {};
            line.remove_prefix(at + 1);
        }
        return line;
    }
    for (std::int64_t i = 1;; i++) {
        line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
        if (i == field || line.empty()) return line;
        line.remove_prefix(std::min(line.find_first_of(" \t"), line.size()));
    }
}

/// A line and what it is sorted by.
template <typename Key>
struct Item {
    std::string_view text;
    Key key;
};

struct Order {
    bool isReverse = false, isUnique = false;
};

/// Sorts the lines by their keys, then as a whole, and prints them.
template <typename KeyOf>
void printSorted(const std::vector<std::string>& inputs, Order wanted, KeyOf keyOf) {
    std::vector<Item<decltype(keyOf(std::string_view()))>> items;
    for (std::string_view rest : inputs) {
        while (const auto line = takeLine(rest)) {
            const std::string_view text = withoutLf(*line);
            items.push_back({text, keyOf(text)});
        }
    }
    // Items that are equal have the same text, so their order does not matter.
    std::ranges::sort(items, [](const auto& a, const auto& b) {
        const auto order = a.key <=> b.key;
        return (order != 0 ? order : a.text <=> b.text) < 0;
    });
    if (wanted.isReverse) std::ranges::reverse(items);

    for (std::size_t i = 0; i < items.size(); i++)
        if (!wanted.isUnique || i == 0 || (items[i - 1].key <=> items[i].key) != 0) out.print(items[i].text, '\n');
}

}  // namespace

int runSort(Args args) {
    Options options(args, "rnuk:t:");
    Order order;
    bool isNumeric = false;
    std::optional<std::string> fieldText, separatorText;
    while (const char option = options.next()) {
        if (option == 'r') order.isReverse = true;
        if (option == 'n') isNumeric = true;
        if (option == 'u') order.isUnique = true;
        if (option == 'k') fieldText = options.value();
        if (option == 't') separatorText = options.value();
    }
    const std::int64_t field = fieldText ? positiveArgument(*fieldText) : 0;
    std::optional<char> separator;
    if (separatorText) separator = byteArgument(*separatorText);

    const Args names = inputOperands(options.operands());
    std::vector<std::string> inputs(names.size());
    bool isWell = true;
    for (std::size_t i = 0; i < names.size(); i++) isWell &= reported([&] { inputs[i] = readInput(names[i]); });
    if (!isWell) return 2;

    const auto textKey = [&](std::string_view line) { return fieldKey(line, field, separator); };
    if (isNumeric) printSorted(inputs, order, [&](std::string_view line) { return Decimal::parse(textKey(line)); });
    else printSorted(inputs, order, textKey);
    return 0;
}

}  // namespace toolb
