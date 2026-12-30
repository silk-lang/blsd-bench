#include "commands.hpp"

#include <compare>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "diag.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// A text, or an operator with two operands.
struct Node {
    std::string text;
    std::unique_ptr<Node> left, right;
};
using Tree = std::unique_ptr<Node>;

constexpr int Levels = 5;

/// How strongly an operator binds, or -1 if it is none.
int levelOf(std::string_view token) {
    if (token == "|") return 0;
    if (token == "&") return 1;
    if (token == "=" || token == "!=" || token == "<" || token == "<=" || token == ">" || token == ">=") return 2;
    if (token == "+" || token == "-") return 3;
    if (token == "*" || token == "/" || token == "%") return 4;
    return -1;
}

class Parser {
public:
    explicit Parser(Args tokens) : tokens_(tokens) {}

    Tree run() {
        Tree tree = parse(0);
        if (!tokens_.empty()) fail();
        return tree;
    }

private:
    [[noreturn]] static void fail() { usage("syntax error"); }

    const std::string& next() {
        if (tokens_.empty()) fail();
        const std::string& token = tokens_[0];
        tokens_ = tokens_.subspan(1);
        return token;
    }

    Tree parse(int level) {
        if (level == Levels) {
            const std::string& token = next();
            if (token == ")") fail();
            if (token != "(") return std::make_unique<Node>(Node{token, nullptr, nullptr});
            Tree inner = parse(0);
            if (next() != ")") fail();
            return inner;
        }
        Tree left = parse(level + 1);
        while (!tokens_.empty() && levelOf(tokens_[0]) == level) {
            const std::string& operation = next();
            Tree right = parse(level + 1);
            left = std::make_unique<Node>(Node{operation, std::move(left), std::move(right)});
        }
        return left;
    }

    Args tokens_;
};

bool isNull(std::string_view s) { return s.empty() || parseInteger(s) == 0; }

/// Nothing if the operator does not compare.
std::optional<bool> compare(std::string_view operation, std::strong_ordering order) {
    if (operation == "=") return order == 0;
    if (operation == "!=") return order != 0;
    if (operation == "<") return order < 0;
    if (operation == "<=") return order <= 0;
    if (operation == ">") return order > 0;
    if (operation == ">=") return order >= 0;
    return std::nullopt;
}

std::int64_t calculate(char operation, std::int64_t x, std::int64_t y) {
    // Both have at most 18 digits, so only a product can be too large.
    switch (operation) {
    case '+': return x + y;
    case '-': return x - y;
    case '*': {
        std::int64_t product;
        if (__builtin_mul_overflow(x, y, &product)) usage("integer overflow");
        return product;
    }
    default:
        if (y == 0) usage("division by zero");
        return operation == '/' ? x / y : x % y;
    }
}

std::string evaluate(const Node& node) {
    if (!node.left) return node.text;
    const std::string a = evaluate(*node.left), b = evaluate(*node.right);
    if (node.text == "|") return !isNull(a) ? a : !isNull(b) ? b : "0";
    if (node.text == "&") return !isNull(a) && !isNull(b) ? a : "0";
    const auto x = parseInteger(a), y = parseInteger(b);
    if (const auto result = compare(node.text, x && y ? *x <=> *y : a <=> b)) return *result ? "1" : "0";
    if (!x || !y) usage("non-integer argument");
    return std::to_string(calculate(node.text[0], *x, *y));
}

}  // namespace

int runExpr(Args args) {
    const std::string result = evaluate(*Parser(args).run());
    out.print(result, '\n');
    return isNull(result) ? 1 : 0;
}

}  // namespace toolb
