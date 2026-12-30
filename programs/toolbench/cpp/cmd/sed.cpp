#include "commands.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "regex.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

struct InvalidScript {};

// ---------------------------------------------------------------- the script

struct LineNumber {
    std::uint64_t value;
};
struct LastLine {};
/// `monostate` if there is none.
using Address = std::variant<std::monostate, LineNumber, LastLine, Regex>;

/// Text, or the number of a group. Group 0 is the whole match.
using Part = std::variant<std::string, std::size_t>;

struct Substitution {
    Regex regex;
    std::vector<Part> replacement;
    std::uint64_t first = 1;  // The first match to replace.
    bool replacesAll = false, prints = false;
};

struct Command {
    Address begin, end;
    bool isNegated = false, isActive = false;
    char name = '\0';  // `p`, `d`, `q`, `=` or `s`.
    std::optional<Substitution> substitution;
};

class ScriptParser {
public:
    explicit ScriptParser(std::string_view script) : rest_(script) {}

    std::vector<Command> run() {
        std::vector<Command> commands;
        for (;;) {
            skipBlanks();
            if (rest_.empty()) return commands;
            if (isAtEndOfCommand()) rest_.remove_prefix(1);
            else commands.push_back(command());
        }
    }

private:
    bool isAtEndOfCommand() const { return rest_.empty() || rest_[0] == ';' || rest_[0] == '\n'; }
    void skipBlanks() {
        while (!rest_.empty() && isBlank(rest_[0])) rest_.remove_prefix(1);
    }
    bool accept(char c) {
        const bool isThere = rest_.starts_with(c);
        rest_.remove_prefix(isThere);
        return isThere;
    }
    char take() {
        if (rest_.empty()) throw InvalidScript{};
        const char c = rest_[0];
        rest_.remove_prefix(1);
        return c;
    }

    std::uint64_t number() {
        const std::string_view digits = rest_.substr(0, rest_.find_first_not_of("0123456789"));
        const auto v = parseCount(digits);
        if (!v) throw InvalidScript{};
        rest_.remove_prefix(digits.size());
        return static_cast<std::uint64_t>(*v);
    }

    /// The text up to a delimiter, which is taken too.
    std::string_view delimited(char delimiter) {
        const std::string_view start = rest_;
        for (;;) {
            char c = take();
            if (c == delimiter && c != '\\' && c != '\n') return start.substr(0, start.size() - rest_.size() - 1);
            if (c == '\\') c = take();
            if (c == '\n') throw InvalidScript{};
        }
    }

    static Regex regex(std::string_view pattern, char delimiter) {
        auto regex = Regex::parse(pattern, delimiter);
        if (!regex) throw InvalidScript{};
        return std::move(*regex);
    }

    Address address() {
        if (rest_.empty()) return {};
        if (isDigit(rest_[0])) return LineNumber{number()};
        if (accept('$')) return LastLine{};
        if (accept('/')) return regex(delimited('/'), '/');
        return {};
    }

    static std::vector<Part> replacement(std::string_view text, char delimiter, std::size_t groups) {
        std::vector<Part> parts;
        std::string literal;
        const auto addGroup = [&](std::size_t group) {
            parts.push_back(std::exchange(literal, {}));
            parts.push_back(group);
        };
        for (std::size_t i = 0; i < text.size(); i++) {
            if (text[i] == '&') {
                addGroup(0);
                continue;
            }
            if (text[i] != '\\') {
                literal += text[i];
                continue;
            }
            const char escaped = text[++i];
            if (escaped == delimiter || escaped == '&' || escaped == '\\') literal += escaped;
            else if (escaped == 'n') literal += '\n';
            else if (escaped >= '1' && escaped <= '9' && static_cast<std::size_t>(escaped - '0') <= groups) addGroup(static_cast<std::size_t>(escaped - '0'));
            else throw InvalidScript{};
        }
        parts.push_back(std::move(literal));
        return parts;
    }

    Substitution substitution() {
        const char delimiter = take();
        if (delimiter == '\\' || delimiter == '\n') throw InvalidScript{};
        Substitution s{regex(delimited(delimiter), delimiter), {}};
        s.replacement = replacement(delimited(delimiter), delimiter, s.regex.groups());
        bool hasNumber = false;
        while (!isAtEndOfCommand() && !isBlank(rest_[0])) {
            if (!s.replacesAll && accept('g')) {
                s.replacesAll = true;
            } else if (!s.prints && accept('p')) {
                s.prints = true;
            } else if (!hasNumber && isDigit(rest_[0])) {
                s.first = number();
                if (s.first == 0) throw InvalidScript{};
                hasNumber = true;
            } else {
                throw InvalidScript{};
            }
        }
        return s;
    }

    Command command() {
        Command c;
        c.begin = address();
        if (c.begin.index() != 0 && accept(',')) {
            c.end = address();
            if (c.end.index() == 0) throw InvalidScript{};
        }
        skipBlanks();
        if (accept('!')) {
            c.isNegated = true;
            skipBlanks();
        }
        c.name = take();
        if (c.name == 's') c.substitution = substitution();
        else if (std::string_view("pdq=").find(c.name) == std::string_view::npos) throw InvalidScript{};
        skipBlanks();
        if (!isAtEndOfCommand()) throw InvalidScript{};
        return c;
    }

    std::string_view rest_;
};

// ---------------------------------------------------------------- running it

class Editor {
public:
    Editor(std::vector<Command> commands, bool isQuiet) : commands_(std::move(commands)), isQuiet_(isQuiet) {}

    void run(std::string_view input) {
        while (const auto line = takeLine(input)) {
            number_++;
            isLast_ = input.empty();
            text_ = withoutLf(*line);
            hasLf_ = text_.size() < line->size();
            const Next next = edit();
            if (next != Next::Delete && !isQuiet_) printText();
            if (next == Next::Quit) return;
        }
    }

private:
    enum class Next { Print, Delete, Quit };

    Next edit() {
        for (Command& command : commands_) {
            if (isSelected(command) == command.isNegated) continue;
            switch (command.name) {
            case 'p': printText(); break;
            case '=':
                printOwedLf();
                out.print(number_, '\n');
                break;
            case 'd': return Next::Delete;
            case 'q': return Next::Quit;
            default:
                if (substitute(*command.substitution) && command.substitution->prints) printText();
            }
        }
        return Next::Print;
    }

    bool matches(const Address& address) {
        if (const auto* line = std::get_if<LineNumber>(&address)) return number_ == line->value;
        if (const auto* regex = std::get_if<Regex>(&address)) return regex->search(text_, 0, match_);
        return isLast_;
    }

    bool isSelected(Command& c) {
        if (c.begin.index() == 0) return true;
        if (c.end.index() == 0) return matches(c.begin);
        const auto* lastLine = std::get_if<LineNumber>(&c.end);
        const bool hasReached = lastLine && number_ >= lastLine->value;
        if (c.isActive) {
            c.isActive = !hasReached && (lastLine || !matches(c.end));
            return true;
        }
        if (!matches(c.begin)) return false;
        c.isActive = !hasReached;
        return true;
    }

    bool substitute(const Substitution& s) {
        std::string result;
        std::size_t copied = 0;
        std::uint64_t count = 0;
        bool isChanged = false;
        for (std::size_t from = 0; from <= text_.size() && s.regex.search(text_, from, match_);) {
            const auto [begin, end] = match_[0];
            from = end + (begin == end);
            if (++count < s.first) continue;
            result.append(text_, copied, begin - copied);
            for (const Part& part : s.replacement) {
                if (const auto* literal = std::get_if<std::string>(&part)) result += *literal;
                else if (const Regex::Span span = match_[std::get<std::size_t>(part)]; span.end != Regex::None) result.append(text_, span.begin, span.end - span.begin);
            }
            copied = end;
            isChanged = true;
            if (!s.replacesAll) break;
        }
        if (!isChanged) return false;
        result.append(text_, copied);
        text_ = std::move(result);
        return true;
    }

    /// If the last line has no LF, it gets one only if something follows.
    void printOwedLf() {
        if (std::exchange(owesLf_, false)) out.put('\n');
    }
    void printText() {
        printOwedLf();
        out.write(text_);
        if (hasLf_) out.put('\n');
        else owesLf_ = true;
    }

    std::vector<Command> commands_;
    bool isQuiet_;
    std::string text_;
    std::uint64_t number_ = 0;
    bool isLast_ = false, hasLf_ = false, owesLf_ = false;
    Regex::Match match_;
};

}  // namespace

int runSed(Args args) {
    Options options(args, "n");
    bool isQuiet = false;
    while (options.next()) isQuiet = true;
    const Args operands = options.operands();
    expectOperands(operands, 1, 2);
    std::vector<Command> commands;
    try {
        commands = ScriptParser(operands[0]).run();
    } catch (const InvalidScript&) {
        usage("invalid script");
    }
    const std::string input = readInput(inputOperand(operands.subspan(1)));
    Editor(std::move(commands), isQuiet).run(input);
    return 0;
}

}  // namespace toolb
