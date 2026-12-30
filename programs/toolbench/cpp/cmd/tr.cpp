#include "commands.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <string>
#include <vector>

#include "diag.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

bool isOctal(char c) { return c >= '0' && c <= '7'; }

/// The bytes of a set in order. Ends the command if a range is reversed.
std::string expandSet(const std::string& text) {
    struct Atom {
        unsigned char value;
        bool isDash;  // One that can make a range.
    };
    std::vector<Atom> atoms;
    for (std::size_t i = 0; i < text.size();) {
        const char c = text[i++];
        const char next = c == '\\' && i < text.size() ? text[i] : '\0';
        if (next == '\\' || next == 'n' || next == 't') {
            atoms.push_back({static_cast<unsigned char>(next == 'n' ? '\n' : next == 't' ? '\t' : '\\'), false});
            i++;
        } else if (isOctal(next)) {
            int value = 0;
            // A third digit that makes the value too large is not part of it.
            for (int digits = 0; digits < 3 && i < text.size() && isOctal(text[i]) && value * 8 + (text[i] - '0') < 256; digits++) value = value * 8 + (text[i++] - '0');
            atoms.push_back({static_cast<unsigned char>(value), false});
        } else {
            atoms.push_back({static_cast<unsigned char>(c), c == '-'});
        }
    }
    std::string bytes;
    for (std::size_t i = 0; i < atoms.size(); i++) {
        if (i + 2 < atoms.size() && atoms[i + 1].isDash) {
            if (atoms[i + 2].value < atoms[i].value) usage("invalid argument: ", text);
            for (int b = atoms[i].value; b <= atoms[i + 2].value; b++) bytes += static_cast<char>(b);
            i += 2;
        } else {
            bytes += static_cast<char>(atoms[i].value);
        }
    }
    return bytes;
}

std::size_t byteOf(char c) { return static_cast<unsigned char>(c); }

std::bitset<256> bytesIn(std::string_view s) {
    std::bitset<256> set;
    for (char c : s) set.set(byteOf(c));
    return set;
}

}  // namespace

int runTr(Args args) {
    Options options(args, "ds");
    bool deletes = false, squeezes = false;
    while (const char option = options.next()) {
        if (option == 'd') deletes = true;
        if (option == 's') squeezes = true;
    }
    const Args operands = options.operands();
    expectOperands(operands, deletes == squeezes ? 2 : 1, deletes && !squeezes ? 1 : 2);
    const std::string first = expandSet(operands[0]);
    const bool hasSecond = operands.size() > 1;
    const std::string second = hasSecond ? expandSet(operands[1]) : "";
    if (hasSecond && second.empty() && !deletes) usage("invalid argument: ", "");

    std::array<char, 256> becomes;
    for (std::size_t i = 0; i < becomes.size(); i++) becomes[i] = static_cast<char>(i);
    if (!deletes && hasSecond)
        for (std::size_t i = 0; i < first.size(); i++) becomes[byteOf(first[i])] = second[std::min(i, second.size() - 1)];
    const std::bitset<256> deleted = bytesIn(deletes ? first : ""), squeezed = bytesIn(!squeezes ? "" : hasSecond ? second : first);

    static Chunk buffer;
    Input in("-");
    int last = 256;  // No byte yet.
    for (std::string_view s; !(s = in.read(buffer)).empty();) {
        for (char c : s) {
            if (deleted[byteOf(c)]) continue;
            c = becomes[byteOf(c)];
            if (last == c && squeezed[byteOf(c)]) continue;
            last = c;
            out.put(c);
        }
    }
    return 0;
}

}  // namespace toolb
