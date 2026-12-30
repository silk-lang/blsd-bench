#include "commands.hpp"

#include <algorithm>
#include <string>

#include "diag.hpp"
#include "files.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

char digitFor(unsigned v) { return static_cast<char>(v == 0 ? '`' : ' ' + v); }

void printLine(std::string_view bytes) {
    out.put(static_cast<char>(' ' + bytes.size()));
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        unsigned group = 0;
        for (std::size_t k = i; k < i + 3; k++) group = group << 8 | (k < bytes.size() ? static_cast<unsigned char>(bytes[k]) : 0u);
        for (int shift = 18; shift >= 0; shift -= 6) out.put(digitFor(group >> shift & 63));
    }
    out.put('\n');
}

}  // namespace

int runUuencode(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 1, 2);
    const std::string source = operands.size() == 2 ? operands[0] : "-";
    const std::string data = readInput(source);
    const mode_t mode = source == "-" ? 0644 : statusOf(source, true).st_mode & 0777;
    out.print("begin ", toBase(mode, 8), ' ', operands.back(), '\n');
    constexpr std::size_t PerLine = 45;
    for (std::string_view rest = data; !rest.empty(); rest.remove_prefix(std::min(PerLine, rest.size()))) printLine(rest.substr(0, PerLine));
    out.write("`\nend\n");
    return 0;
}

}  // namespace toolb
