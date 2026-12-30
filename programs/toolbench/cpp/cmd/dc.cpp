#include "commands.hpp"

#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// The bytes of all inputs, which are read when it is their turn.
class Source {
public:
    explicit Source(Args names) : names_(names) {}

    /// Nothing at the end.
    std::optional<char> peek() {
        while (at_ == data_.size()) {
            if (names_.empty()) return std::nullopt;
            at_ = 0;
            data_.clear();
            isWell_ &= reported([&] { data_ = readInput(names_[0]); });
            names_ = names_.subspan(1);
        }
        return data_[at_];
    }
    std::optional<char> next() {
        const auto c = peek();
        at_ += c.has_value();
        return c;
    }
    bool isWell() const { return isWell_; }

private:
    Args names_;
    std::string data_;
    std::size_t at_ = 0;
    bool isWell_ = true;
};

/// The end of one command. The next one goes on with the stack as it was.
struct Problem {
    std::string text;
};

class Calculator {
public:
    explicit Calculator(Args names) : source_(names) {}

    /// Returns whether there were no problems.
    bool run() {
        bool isWell = true;
        while (!hasEnded_) {
            const auto c = source_.next();
            if (!c) break;
            try {
                execute(*c);
            } catch (const Problem& problem) {
                diag(problem.text);
                isWell = false;
            }
        }
        return isWell && source_.isWell();
    }

private:
    using Number = std::int64_t;

    static Problem unknown(char c) { return {std::string("unknown command: ") + c}; }
    static Problem overflow() { return {"integer overflow"}; }

    void need(std::size_t count) const {
        if (stack_.size() < count) throw Problem{"stack empty"};
    }
    Number& top() {
        need(1);
        return stack_.back();
    }
    Number pop() {
        const Number v = top();
        stack_.pop_back();
        return v;
    }

    void execute(char c) {
        if (isDigit(c) || c == '_') return number(c);
        switch (c) {
        case ' ':
        case '\t':
        case '\n': break;
        case '+':
        case '-':
        case '*':
        case '/':
        case '%':
        case '^': {
            need(2);
            const Number result = calculate(c, stack_[stack_.size() - 2], stack_.back());
            stack_.pop_back();
            stack_.back() = result;
            break;
        }
        case 'v':
            if (top() < 0) throw Problem{"square root of negative number"};
            top() = squareRoot(top());
            break;
        case 'p': out.print(top(), '\n'); break;
        case 'n': out.print(pop()); break;
        case 'd': stack_.push_back(Number{top()}); break;
        case 'f':
            for (Number v : stack_ | std::views::reverse) out.print(v, '\n');
            break;
        case 'c': stack_.clear(); break;
        case 'r':
            need(2);
            std::swap(stack_.back(), stack_[stack_.size() - 2]);
            break;
        case 'z': stack_.push_back(static_cast<Number>(stack_.size())); break;
        case 's':
        case 'l': {
            const auto name = source_.next();
            hasEnded_ = !name;
            if (!name) throw unknown(c);
            Number& place = registers_[static_cast<unsigned char>(*name)];
            if (c == 'l') stack_.push_back(place);
            else place = pop();
            break;
        }
        case 'q': hasEnded_ = true; break;
        default: throw unknown(c);
        }
    }

    /// Digits, with a `_` in front if the number is negative.
    void number(char first) {
        const bool isNegative = first == '_';
        std::string digits(!isNegative, first);
        while (const auto c = source_.peek()) {
            if (!isDigit(*c)) break;
            digits += *source_.next();
        }
        if (digits.empty()) throw unknown('_');
        if (isNegative) digits.insert(0, 1, '-');
        Number v;
        if (std::from_chars(digits.data(), digits.data() + digits.size(), v).ec != std::errc()) throw overflow();
        stack_.push_back(v);
    }

    static Number calculate(char operation, Number a, Number b) {
        Number result = 0;
        bool isTooLarge = false;
        switch (operation) {
        case '+': isTooLarge = __builtin_add_overflow(a, b, &result); break;
        case '-': isTooLarge = __builtin_sub_overflow(a, b, &result); break;
        case '*': isTooLarge = __builtin_mul_overflow(a, b, &result); break;
        case '^': return power(a, b);
        default:
            if (b == 0) throw Problem{"division by zero"};
            // The smallest number has no opposite.
            if (b == -1) isTooLarge = operation == '/' && __builtin_sub_overflow(Number{0}, a, &result);
            else result = operation == '/' ? a / b : a % b;
        }
        if (isTooLarge) throw overflow();
        return result;
    }

    static Number power(Number base, Number exponent) {
        if (exponent < 0) throw Problem{"negative exponent"};
        // These never get larger, so only whether the exponent is even matters.
        if (base >= -1 && base <= 1 && exponent > 2) exponent = 2 - exponent % 2;
        Number result = 1;
        for (; exponent > 0; exponent--)
            if (__builtin_mul_overflow(result, base, &result)) throw overflow();
        return result;
    }

    static Number squareRoot(Number v) {
        Number low = 0, high = 3037000499;  // The root of the largest number.
        while (low < high) {
            const Number middle = low + (high - low + 1) / 2;
            if (middle * middle <= v) low = middle;
            else high = middle - 1;
        }
        return low;
    }

    Source source_;
    std::vector<Number> stack_;
    std::array<Number, 256> registers_{};
    bool hasEnded_ = false;
};

}  // namespace

int runDc(Args args) { return Calculator(inputOperands(operandsOnly(args))).run() ? 0 : 2; }

}  // namespace toolb
