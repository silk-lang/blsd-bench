#include "commands.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

struct Settings {
    bool isPadded = false;
    std::string separator = "\n";
};

/// Reads the options and returns what follows. A `-` before a digit does not start one.
Args takeOptions(Args args, Settings& settings) {
    while (!args.empty()) {
        const std::string& arg = args[0];
        if (arg == "--") return args.subspan(1);
        if (arg.size() < 2 || arg[0] != '-' || isDigit(arg[1])) return args;
        for (std::size_t i = 1; i < arg.size(); i++) {
            if (arg[i] == 'w') {
                settings.isPadded = true;
                continue;
            }
            if (arg[i] != 's') usage("invalid option: ", std::string{'-', arg[i]});
            settings.separator = arg.substr(i + 1);
            if (settings.separator.empty()) {
                args = args.subspan(1);
                if (args.empty()) usage("missing argument: ", "-s");
                settings.separator = args[0];
            }
            break;
        }
        args = args.subspan(1);
    }
    return args;
}

}  // namespace

int runSeq(Args args) {
    Settings settings;
    const Args operands = takeOptions(args, settings);
    expectOperands(operands, 1, 3);
    std::vector<std::int64_t> numbers;
    for (const std::string& operand : operands) {
        const auto v = parseInteger(operand);
        if (!v) usage("invalid number: ", operand);
        numbers.push_back(*v);
    }
    const std::int64_t first = numbers.size() > 1 ? numbers[0] : 1, step = numbers.size() > 2 ? numbers[1] : 1, last = numbers.back();
    if (step == 0) usage("invalid argument: ", operands[1]);

    const std::size_t width = settings.isPadded ? std::max(std::to_string(first).size(), std::to_string(last).size()) : 0;
    const auto isWithin = [&](std::int64_t v) { return step > 0 ? v <= last : v >= last; };
    for (std::int64_t v = first; isWithin(v); v += step) {
        if (v != first) out.write(settings.separator);
        std::string digits = std::to_string(v);
        if (digits.size() < width) digits.insert(v < 0, width - digits.size(), '0');
        out.write(digits);
    }
    if (isWithin(first)) out.put('\n');
    return 0;
}

}  // namespace toolb
