#include "commands.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// Each delimiter has one byte or none.
std::vector<std::string> parseDelimiters(const std::string& list) {
    std::vector<std::string> delimiters;
    for (std::size_t i = 0; i < list.size(); i++) {
        if (list[i] != '\\') {
            delimiters.emplace_back(1, list[i]);
            continue;
        }
        switch (++i < list.size() ? list[i] : 0) {
        case '\\': delimiters.emplace_back("\\"); break;
        case 'n': delimiters.emplace_back("\n"); break;
        case 't': delimiters.emplace_back("\t"); break;
        case '0': delimiters.emplace_back(); break;
        default: usage("invalid argument: ", list);
        }
    }
    if (delimiters.empty()) usage("invalid argument: ", list);
    return delimiters;
}

}  // namespace

int runPaste(Args args) {
    Options options(args, "sd:");
    bool isSerial = false;
    std::string list = "\t";
    while (const char option = options.next()) {
        if (option == 's') isSerial = true;
        if (option == 'd') list = options.value();
    }
    const std::vector<std::string> delimiters = parseDelimiters(list);
    const Args names = inputOperands(options.operands());
    if (std::ranges::count(names, "-") > 1) usage("invalid argument: ", "-");

    std::vector<Input> inputs;
    bool isWell = true;
    for (const std::string& name : names) isWell &= reported([&] { inputs.emplace_back(name); });
    if (!isWell) return 2;
    std::vector<std::string> data(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); i++) inputs[i].readAll(data[i]);

    // The delimiter before each part but the first of a line.
    const auto delimit = [&](std::size_t part) {
        if (part > 0) out.write(delimiters[(part - 1) % delimiters.size()]);
    };
    if (isSerial) {
        for (std::string_view rest : data) {
            for (std::size_t i = 0; const auto line = takeLine(rest); i++) {
                delimit(i);
                out.write(withoutLf(*line));
            }
            out.put('\n');
        }
        return 0;
    }
    std::vector<std::string_view> rests(data.begin(), data.end());
    while (!std::ranges::all_of(rests, &std::string_view::empty)) {
        for (std::size_t i = 0; i < rests.size(); i++) {
            delimit(i);
            if (const auto line = takeLine(rests[i])) out.write(withoutLf(*line));
        }
        out.put('\n');
    }
    return 0;
}

}  // namespace toolb
