#include "commands.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <numeric>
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

/// SplitMix64.
class Random {
public:
    explicit Random(std::uint64_t seed) : state_(seed) {}
    std::uint64_t next() {
        std::uint64_t z = state_ += 0x9e3779b97f4a7c15;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9;
        z = (z ^ z >> 27) * 0x94d049bb133111eb;
        return z ^ z >> 31;
    }

private:
    std::uint64_t state_;
};

template <typename Item>
void printShuffled(std::vector<Item> items, Random random, std::uint64_t count) {
    for (std::size_t i = items.size(); i > 1; i--) std::swap(items[i - 1], items[random.next() % i]);
    for (std::size_t i = 0; i < items.size() && i < count; i++) out.print(items[i], '\n');
}

std::vector<std::uint64_t> parseRange(const std::string& text) {
    const std::size_t dash = std::min(text.find('-'), text.size());
    const auto first = parseCount(text.substr(0, dash)), last = parseCount(text.substr(std::min(dash + 1, text.size())));
    if (!first || !last || *first > *last) usage("invalid argument: ", text);
    std::vector<std::uint64_t> numbers(static_cast<std::size_t>(*last - *first + 1));
    std::iota(numbers.begin(), numbers.end(), static_cast<std::uint64_t>(*first));
    return numbers;
}

}  // namespace

int runShuf(Args args) {
    Options options(args, "n:s:i:");
    std::optional<std::string> countText, seedText, rangeText;
    while (const char option = options.next()) {
        if (option == 'n') countText = options.value();
        if (option == 's') seedText = options.value();
        if (option == 'i') rangeText = options.value();
    }
    const std::uint64_t count = countText ? static_cast<std::uint64_t>(countArgument(*countText)) : UINT64_MAX;
    const Random random(seedText ? static_cast<std::uint64_t>(countArgument(*seedText))
                                 : static_cast<std::uint64_t>(std::chrono::system_clock::now().time_since_epoch().count()));
    if (rangeText) {
        const std::vector<std::uint64_t> numbers = parseRange(*rangeText);
        expectOperands(options.operands(), 0, 0);
        printShuffled(numbers, random, count);
        return 0;
    }
    const std::string data = readInput(inputOperand(options.operands()));
    std::vector<std::string_view> lines = splitLines(data);
    for (std::string_view& line : lines) line = withoutLf(line);
    printShuffled(std::move(lines), random, count);
    return 0;
}

}  // namespace toolb
