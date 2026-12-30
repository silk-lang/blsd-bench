#include "options.hpp"

#include <algorithm>
#include <charconv>
#include <system_error>
#include <vector>

#include "files.hpp"

namespace rayb {

void Option::set(std::string_view value) const {
    if (text_) {
        *text_ = value;
    } else if (number_) {
        const bool isNumber = !value.empty() && value.size() <= 20 && std::ranges::all_of(value, [](char c) { return c >= '0' && c <= '9'; });
        if (!isNumber) throw usageFailure("bad value for ", name_);
        const auto error = std::from_chars(value.data(), value.data() + value.size(), *number_).ec;
        if (error != std::errc{} || *number_ < lo_ || *number_ > hi_) throw usageFailure("value out of range for ", name_);
    } else if (!takesValue() || value == yes_) {
        *flag_ = true;
    } else if (value != no_) {
        throw usageFailure("bad value for ", name_);
    }
}

void parseArgs(std::string_view command, Args args, std::size_t paths, std::initializer_list<Option> options) {
    if (args.size() < paths || std::ranges::any_of(args.first(paths), [](std::string_view a) { return a.starts_with("--"); }))
        throw usageFailure(command, " needs " + std::to_string(paths) + " path argument(s)");
    std::vector<const Option*> seen;
    for (std::size_t i = paths; i < args.size(); i++) {
        const Option* option = std::ranges::find(options, args[i], &Option::name);
        if (option == options.end()) throw usageFailure("unknown option ", args[i]);
        if (std::ranges::find(seen, option) != seen.end()) throw usageFailure("duplicate option ", args[i]);
        seen.push_back(option);
        if (!option->takesValue()) {
            option->set({});
            continue;
        }
        if (i + 1 == args.size()) throw usageFailure("missing value for ", args[i]);
        option->set(args[++i]);
    }
    if (std::ranges::find(seen, options.begin()) == seen.end()) throw usageFailure(options.begin()->name(), " is required");
}

}  // namespace rayb
