#include "options.hpp"

#include <algorithm>
#include <array>
#include <cstdio>

#include "failure.hpp"

namespace imgb {
namespace {

constexpr std::string_view Help =
    "usage: imgb <command> <input>... --out PATH [options]\n"
    "commands:\n"
    "  gray IN           luma to R, G and B; keep alpha\n"
    "  composite BG OV   overlay OV on the opaque background BG\n"
    "  blur IN           5x5 binomial blur of every channel\n"
    "  histogram IN      256-bin luma histogram as text\n"
    "  resize IN         bilinear resize to --size WxH\n"
    "  transpose IN      swap rows and columns\n"
    "  pipeline IN       resize to --size WxH, blur, gray\n"
    "  copy IN           copy the pixels (control)\n"
    "options:\n"
    "  --out PATH        output file (required)\n"
    "  --size WxH        output size for resize and pipeline\n"
    "  --impl KIND       portable (default) or vector\n"
    "  --timings         print the processing time to stderr\n";

struct CommandInfo {
    std::string_view name;
    std::size_t inputs;
};

constexpr std::array<CommandInfo, 8> Commands{{
    {"gray", 1}, {"composite", 2}, {"blur", 1}, {"histogram", 1}, {"resize", 1}, {"transpose", 1}, {"pipeline", 1}, {"copy", 1},
}};

constexpr std::array<std::string_view, 5> OptionNames{"--out", "--size", "--impl", "--timings", "--test-layout"};
enum OptionIndex : std::size_t { Out, SizeOption, Impl, Timings, Layout };

std::optional<std::uint32_t> digits(std::string_view s, std::size_t most) {
    if (s.empty() || s.size() > most) return std::nullopt;
    std::uint32_t value = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + static_cast<std::uint32_t>(c - '0');
    }
    return value;
}

/// [1-9][0-9]{0,4}
std::optional<std::uint32_t> dimension(std::string_view s) {
    if (s.starts_with('0')) return std::nullopt;
    return digits(s, 5);
}

std::optional<std::uint32_t> smallNumber(std::string_view s, std::uint32_t most) {
    auto value = digits(s, 2);
    return value && *value <= most ? value : std::nullopt;
}

Size parseSize(std::string_view s) {
    const auto x = s.find('x');
    if (x == s.npos) throw usageFailure("bad value for --size");
    const auto width = dimension(s.substr(0, x)), height = dimension(s.substr(x + 1));
    if (!width || !height) throw usageFailure("bad value for --size");
    if (*width > MaxDim || *height > MaxDim || std::uint64_t{*width} * *height > MaxArea)
        throw usageFailure("value out of range for --size");
    return {*width, *height};
}

TestLayout parseLayout(std::string_view s) {
    const auto colon = s.find(':');
    if (colon == s.npos) throw usageFailure("bad value for --test-layout");
    const auto offset = smallNumber(s.substr(0, colon), 31), padding = smallNumber(s.substr(colon + 1), 63);
    if (!offset || !padding) throw usageFailure("bad value for --test-layout");
    return {*offset, *padding};
}

bool parseImpl(std::string_view s) {
    if (s == "portable") return false;
    if (s == "vector") return true;
    throw usageFailure("bad value for --impl");
}

}  // namespace

std::string_view commandName(Command command) { return Commands[static_cast<std::size_t>(command)].name; }

std::optional<Options> parseOptions(std::span<char* const> args) {
    if (args.empty()) throw usageFailure("missing command");
    const std::string_view name = args[0];
    if (name == "help" || name == "--help") {
        std::fwrite(Help.data(), 1, Help.size(), stdout);
        return std::nullopt;
    }
    const auto command = std::ranges::find(Commands, name, &CommandInfo::name);
    if (command == Commands.end()) throw usageFailure("unknown command ", name);

    Options o;
    o.command = static_cast<Command>(command - Commands.begin());
    const bool isSized = o.command == Command::Resize || o.command == Command::Pipeline;
    std::array<bool, OptionNames.size()> seen{};
    for (std::size_t i = 1; i < args.size(); i++) {
        const std::string_view arg = args[i];
        if (!arg.starts_with("--")) {
            if (o.inputs.size() == command->inputs) throw usageFailure("unexpected argument ", arg);
            o.inputs.emplace_back(arg);
            continue;
        }
        const auto option = static_cast<std::size_t>(std::ranges::find(OptionNames, arg) - OptionNames.begin());
        if (option == OptionNames.size() || (option == SizeOption && !isSized)) throw usageFailure("unknown option ", arg);
        if (seen[option]) throw usageFailure("duplicate option ", arg);
        seen[option] = true;
        if (option == Timings) {
            o.showTimings = true;
            continue;
        }
        if (i + 1 == args.size()) throw usageFailure("missing value for ", arg);
        const std::string_view value = args[++i];
        switch (option) {
        case Out:
            if (value.empty()) throw usageFailure("bad value for --out");
            o.out = value;
            break;
        case SizeOption: o.size = parseSize(value); break;
        case Impl: o.useVector = parseImpl(value); break;
        default: o.layout = parseLayout(value); break;
        }
    }
    if (o.inputs.size() < command->inputs) throw usageFailure("missing input");
    if (!seen[Out]) throw usageFailure("--out is required");
    if (isSized && !o.size) throw usageFailure("--size is required");
    return o;
}

}  // namespace imgb
