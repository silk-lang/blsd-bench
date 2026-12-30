#include "commands.hpp"

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>

#include "diag.hpp"
#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// An unsigned number with enough bits for 27 digits and the largest unit.
class Big {
public:
    explicit Big(std::uint32_t v = 0) { limbs_[0] = v; }

    void multiplyAdd(std::uint32_t factor, std::uint32_t summand = 0) {
        std::uint64_t carry = summand;
        for (std::uint32_t& limb : limbs_) {
            carry += std::uint64_t{limb} * factor;
            limb = static_cast<std::uint32_t>(carry);
            carry >>= 32;
        }
    }
    /// Returns the rest.
    std::uint32_t divide(std::uint32_t divisor) {
        std::uint64_t rest = 0;
        for (std::uint32_t& limb : limbs_ | std::views::reverse) {
            rest = rest << 32 | limb;
            limb = static_cast<std::uint32_t>(rest / divisor);
            rest %= divisor;
        }
        return static_cast<std::uint32_t>(rest);
    }
    void divideUp(std::uint32_t divisor) {
        if (divide(divisor) > 0) multiplyAdd(1, 1);
    }

    bool isZero() const { return *this == Big(); }
    bool operator==(const Big&) const = default;
    std::strong_ordering operator<=>(const Big& other) const {
        return std::lexicographical_compare_three_way(limbs_.rbegin(), limbs_.rend(), other.limbs_.rbegin(), other.limbs_.rend());
    }

    std::string toString() const {
        std::string digits;
        Big rest = *this;
        do digits += static_cast<char>('0' + rest.divide(10));
        while (!rest.isZero());
        return {digits.rbegin(), digits.rend()};
    }

private:
    std::array<std::uint32_t, 8> limbs_{};
};

constexpr std::string_view Prefixes = "KMGTPE";

/// `K` and so on, for powers of a base.
struct Unit {
    std::uint32_t base;
    std::string_view ending;

    /// Nothing for `none`.
    static std::optional<Unit> parse(const std::string& name) {
        if (name == "none") return std::nullopt;
        if (name == "si") return Unit{1000, ""};
        if (name == "iec") return Unit{1024, ""};
        if (name == "iec-i") return Unit{1024, "i"};
        usage("invalid argument: ", name);
    }
};

/// An exact decimal number: digits, and how many of them are behind the point.
struct Value {
    bool isNegative = false;
    Big digits;
    std::size_t places = 0;
};

std::optional<Value> parseValue(std::string_view text, const std::optional<Unit>& unit) {
    Value value;
    value.isNegative = text.starts_with('-');
    text.remove_prefix(value.isNegative);
    // Takes between 1 and `most` digits.
    const auto takeDigits = [&](std::size_t most) {
        const std::size_t count = std::min(text.find_first_not_of("0123456789"), text.size());
        for (char c : text.substr(0, count)) value.digits.multiplyAdd(10, static_cast<std::uint32_t>(c - '0'));
        text.remove_prefix(count);
        return count <= most ? count : 0;
    };
    if (takeDigits(18) == 0) return std::nullopt;
    if (text.starts_with('.')) {
        text.remove_prefix(1);
        value.places = takeDigits(9);
        if (value.places == 0) return std::nullopt;
    }
    if (text.empty()) return value;
    const std::size_t prefix = Prefixes.find(text[0]);
    if (!unit || prefix == Prefixes.npos || text.substr(1) != unit->ending) return std::nullopt;
    for (std::size_t i = 0; i <= prefix; i++) value.digits.multiplyAdd(unit->base);
    return value;
}

/// Prints a value with at most three digits before the unit, or one and a tenth. All is rounded up.
void printValue(const Value& value, const std::optional<Unit>& unit) {
    if (value.isNegative && !value.digits.isZero()) out.put('-');
    // `limit` is the unit times ten to the number of places, so it compares with the digits.
    Big limit(1);
    for (std::size_t i = 0; i < value.places; i++) limit.multiplyAdd(10);
    std::size_t power = 0;
    while (unit && power < Prefixes.size()) {
        Big next = limit;
        next.multiplyAdd(unit->base);
        if (value.digits < next) break;
        limit = next;
        power++;
    }
    const auto scaled = [&](std::uint32_t factor) {
        Big result = value.digits;
        result.multiplyAdd(factor);
        for (std::size_t i = 0; i < value.places; i++) result.divideUp(10);
        for (std::size_t i = 0; i < power; i++) result.divideUp(unit->base);
        return result;
    };
    limit.multiplyAdd(10);
    if (power == 0) {
        out.print(scaled(1).toString(), '\n');
        return;
    }
    if (value.digits < limit) {
        Big whole = scaled(10);
        const std::uint32_t tenth = whole.divide(10);
        if (whole >= Big(10)) out.write("10");
        else out.print(whole.toString(), '.', tenth);
    } else if (const Big whole = scaled(1); whole >= Big(unit->base) && power < Prefixes.size()) {
        power++;
        out.write("1.0");
    } else {
        out.write(whole.toString());
    }
    out.print(Prefixes[power - 1], unit->ending, '\n');
}

}  // namespace

int runNumfmt(Args args) {
    Options options(args, "f:t:");
    std::string fromName = "none", toName = "none";
    while (const char option = options.next()) {
        if (option == 'f') fromName = options.value();
        if (option == 't') toName = options.value();
    }
    const auto from = Unit::parse(fromName), to = Unit::parse(toName);
    const auto convert = [&](std::string_view text) {
        const auto value = parseValue(text, from);
        if (!value) usage("invalid number: ", text);
        printValue(*value, to);
    };
    for (const std::string& operand : options.operands()) convert(operand);
    if (options.operands().empty()) {
        const std::string data = readInput("-");
        for (std::string_view line : splitLines(data)) convert(withoutLf(line));
    }
    return 0;
}

}  // namespace toolb
