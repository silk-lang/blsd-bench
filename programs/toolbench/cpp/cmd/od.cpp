#include "commands.hpp"

#include <algorithm>
#include <array>
#include <string>

#include "diag.hpp"
#include "dump.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

struct Type {
    std::string_view name;
    std::size_t size;
    int base;
    std::size_t width;
    char fill;
};
constexpr std::array<Type, 8> Types{{
    {"o1", 1, 8, 3, '0'}, {"x1", 1, 16, 2, '0'}, {"u1", 1, 10, 3, ' '}, {"d1", 1, 10, 4, ' '},
    {"c", 1, 0, 3, ' '}, {"o2", 2, 8, 6, '0'}, {"x2", 2, 16, 4, '0'}, {"u2", 2, 10, 5, ' '},
}};

std::string characterText(unsigned char c) {
    switch (c) {
    case '\0': return "\\0";
    case '\a': return "\\a";
    case '\b': return "\\b";
    case '\t': return "\\t";
    case '\n': return "\\n";
    case '\v': return "\\v";
    case '\f': return "\\f";
    case '\r': return "\\r";
    default: return isPrintable(static_cast<char>(c)) ? std::string(1, static_cast<char>(c)) : toBase(c, 8, 3);
    }
}

void printField(const Type& type, unsigned value) {
    std::string text;
    if (type.name == "c") text = characterText(static_cast<unsigned char>(value));
    else if (type.name == "d1") text = std::to_string(static_cast<signed char>(value));
    else text = toBase(value, type.base);
    out.put(' ');
    out.repeat(type.fill, type.width - text.size());
    out.write(text);
}

}  // namespace

int runOd(Args args) {
    Options options(args, "A:t:");
    std::string radix = "o", typeName = "o2";
    while (const char option = options.next()) {
        if (option == 'A') radix = options.value();
        if (option == 't') typeName = options.value();
    }
    const auto addressText = [&](std::size_t at) {
        if (radix == "o") return toBase(at, 8, 7);
        if (radix == "d") return toBase(at, 10, 7);
        if (radix == "x") return toBase(at, 16, 6);
        return std::string();
    };
    if (radix != "n" && addressText(0).empty()) usage("invalid argument: ", radix);
    const auto type = std::ranges::find(Types, typeName, &Type::name);
    if (type == Types.end()) usage("invalid argument: ", typeName);
    const std::string data = readInput(inputOperand(options.operands()));

    dumpRows(data, [&](std::size_t at, std::string_view row) {
        out.write(addressText(at));
        for (std::size_t i = 0; i < row.size(); i += type->size) printField(*type, type->size == 1 ? static_cast<unsigned char>(row[i]) : pairAt(row, i));
    });
    if (radix != "n") out.print(addressText(data.size()), '\n');
    return 0;
}

}  // namespace toolb
