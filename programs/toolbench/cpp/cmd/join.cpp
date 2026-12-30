#include "commands.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// A line in fields. The key is empty if the line has too few.
struct Row {
    std::string_view key;
    std::vector<std::string_view> others;
};
using Table = std::vector<Row>;

std::vector<std::string_view> splitFields(std::string_view line, std::optional<char> separator) {
    std::vector<std::string_view> fields;
    for (;;) {
        if (!separator) line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
        if (!separator && line.empty()) return fields;
        const std::size_t end = separator ? line.find(*separator) : line.find_first_of(" \t");
        fields.push_back(line.substr(0, end));
        if (end == line.npos) return fields;
        line.remove_prefix(end + 1);
    }
}

Table makeTable(std::string_view data, std::int64_t keyField, std::optional<char> separator) {
    Table table;
    while (const auto line = takeLine(data)) {
        Row row{{}, splitFields(withoutLf(*line), separator)};
        if (const auto at = static_cast<std::size_t>(keyField - 1); at < row.others.size()) {
            row.key = row.others[at];
            row.others.erase(row.others.begin() + static_cast<std::ptrdiff_t>(at));
        }
        table.push_back(std::move(row));
    }
    return table;
}

/// The rows of a table with the same key, one group after the other.
class Groups {
public:
    explicit Groups(const Table& table) : rest_(table) { next(); }
    std::span<const Row> current() const { return group_; }
    bool isAtEnd() const { return group_.empty(); }
    std::string_view key() const { return group_[0].key; }
    void next() {
        rest_ = rest_.subspan(group_.size());
        std::size_t size = 0;
        while (size < rest_.size() && rest_[size].key == rest_[0].key) size++;
        group_ = rest_.first(size);
    }

private:
    std::span<const Row> rest_, group_;
};

}  // namespace

int runJoin(Args args) {
    Options options(args, "t:1:2:a:v:");
    std::vector<std::pair<char, std::string>> given;
    while (const char option = options.next()) given.emplace_back(option, options.value());
    std::optional<char> separator;
    std::array<std::int64_t, 2> keyFields{1, 1};
    std::array showsUnpaired{false, false};
    bool showsPairs = true;
    for (const auto& [option, value] : given) {
        if (option == 't') {
            separator = byteArgument(value);
        } else if (option == '1' || option == '2') {
            keyFields[static_cast<std::size_t>(option - '1')] = positiveArgument(value);
        } else {
            if (value != "1" && value != "2") usage("invalid argument: ", value);
            showsUnpaired[static_cast<std::size_t>(value[0] - '1')] = true;
            if (option == 'v') showsPairs = false;
        }
    }
    const Args operands = options.operands();
    expectOperands(operands, 2, 2);
    const std::string first = readInput(operands[0]), second = readInput(operands[1]);
    const Table table1 = makeTable(first, keyFields[0], separator), table2 = makeTable(second, keyFields[1], separator);

    const char gap = separator.value_or(' ');
    const auto printOthers = [&](const Row& row) {
        for (std::string_view field : row.others) out.print(gap, field);
    };
    const auto printUnpaired = [&](Groups& groups, std::size_t file) {
        if (showsUnpaired[file]) {
            for (const Row& row : groups.current()) {
                out.write(row.key);
                printOthers(row);
                out.put('\n');
            }
        }
        groups.next();
    };
    Groups a(table1), b(table2);
    while (!a.isAtEnd() && !b.isAtEnd()) {
        const auto order = a.key() <=> b.key();
        if (order < 0) {
            printUnpaired(a, 0);
        } else if (order > 0) {
            printUnpaired(b, 1);
        } else {
            if (showsPairs) {
                for (const Row& left : a.current()) {
                    for (const Row& right : b.current()) {
                        out.write(left.key);
                        printOthers(left);
                        printOthers(right);
                        out.put('\n');
                    }
                }
            }
            a.next();
            b.next();
        }
    }
    while (!a.isAtEnd()) printUnpaired(a, 0);
    while (!b.isAtEnd()) printUnpaired(b, 1);
    return 0;
}

}  // namespace toolb
