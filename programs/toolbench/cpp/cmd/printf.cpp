#include "commands.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// Prints its arguments as a format says.
class Formatter {
public:
    Formatter(std::string_view format, Args args) : format_(format), args_(args) {}

    /// Uses the format until there are no arguments left. Returns the status of the command.
    int run() {
        std::size_t before;
        do {
            before = args_.size();
            for (rest_ = format_; !rest_.empty();) {
                if (rest_[0] == '\\') escape();
                else if (rest_[0] == '%') directive();
                else out.put(take());
            }
        } while (!args_.empty() && args_.size() < before);
        return status_;
    }

private:
    char take() {
        const char c = rest_[0];
        rest_.remove_prefix(1);
        return c;
    }

    void escape() {
        constexpr std::string_view Letters = "\\abfnrtv\"", Bytes = "\\\a\b\f\n\r\t\v\"";
        take();
        if (rest_.empty()) return out.put('\\');
        if (const std::size_t i = Letters.find(rest_[0]); i != Letters.npos) {
            take();
            return out.put(Bytes[i]);
        }
        const auto isOctal = [&] { return !rest_.empty() && rest_[0] >= '0' && rest_[0] <= '7'; };
        if (!isOctal()) return out.put('\\');
        int value = 0;
        for (int digits = 0; digits < 3 && isOctal(); digits++) value = value * 8 + (take() - '0');
        out.put(static_cast<char>(value));
    }

    std::string_view takeDigits() {
        const std::string_view digits = rest_.substr(0, rest_.find_first_not_of("0123456789"));
        rest_.remove_prefix(digits.size());
        return digits;
    }

    void directive() {
        const std::string_view start = rest_;
        take();
        const std::string_view flags = rest_.substr(0, rest_.find_first_not_of("-0 +"));
        rest_.remove_prefix(flags.size());
        const std::string_view widthText = takeDigits();
        std::optional<std::string_view> precisionText;
        if (rest_.starts_with('.')) {
            take();
            precisionText = takeDigits();
            if (precisionText->size() > 18) rest_ = {};
        }
        if (rest_.empty() || std::string_view("sdiuxXoc%").find(rest_[0]) == std::string_view::npos || widthText.size() > 18)
            usage("invalid argument: ", start.substr(0, start.size() - rest_.size() + !rest_.empty()));
        const char conversion = take();
        const auto number = [](std::string_view digits) { return static_cast<std::uint64_t>(parseCount(digits).value_or(0)); };
        isLeft_ = flags.find('-') != flags.npos;
        width_ = number(widthText);
        const std::optional<std::uint64_t> precision = precisionText ? std::optional(number(*precisionText)) : std::nullopt;

        if (conversion == '%') return out.put('%');
        if (conversion == 's' || conversion == 'c') {
            const std::string_view text = nextArgument();
            return pad(text.substr(0, conversion == 'c' ? 1 : precision.value_or(text.size())));
        }
        const std::int64_t value = nextNumber();
        std::string sign;
        auto magnitude = static_cast<std::uint64_t>(value);
        if (conversion == 'd' || conversion == 'i') {
            if (value < 0) {
                sign = "-";
                magnitude = 0 - magnitude;
            } else if (flags.find('+') != flags.npos) {
                sign = "+";
            } else if (flags.find(' ') != flags.npos) {
                sign = " ";
            }
        }
        const int base = conversion == 'x' || conversion == 'X' ? 16 : conversion == 'o' ? 8 : 10;
        // Zeros fill up to the width only if nothing else says how many digits there are.
        std::uint64_t digits = precision.value_or(0);
        if (!precision && !isLeft_ && flags.find('0') != flags.npos && width_ > sign.size()) digits = width_ - sign.size();
        std::string text = sign + toBase(magnitude, base, digits);
        if (conversion == 'X') std::ranges::transform(text, text.begin(), [](char c) { return c >= 'a' ? static_cast<char>(c - 'a' + 'A') : c; });
        pad(text);
    }

    void pad(std::string_view text) const {
        const std::uint64_t spaces = width_ > text.size() ? width_ - text.size() : 0;
        if (!isLeft_) out.repeat(' ', spaces);
        out.write(text);
        if (isLeft_) out.repeat(' ', spaces);
    }

    std::string_view nextArgument() {
        if (args_.empty()) return {};
        const std::string& argument = args_[0];
        args_ = args_.subspan(1);
        return argument;
    }
    std::int64_t nextNumber() {
        const std::string_view argument = nextArgument();
        const auto v = parseInteger(argument);
        if (v || argument.empty()) return v.value_or(0);
        diag("invalid number: " + std::string(argument));
        status_ = 2;
        return 0;
    }

    std::string_view format_, rest_;
    Args args_;
    bool isLeft_ = false;
    std::uint64_t width_ = 0;
    int status_ = 0;
};

}  // namespace

int runPrintf(Args args) {
    expectOperands(args, 1, SIZE_MAX);
    return Formatter(args[0], args.subspan(1)).run();
}

}  // namespace toolb
