#include "commands.hpp"

#include <time.h>

#include <algorithm>
#include <cerrno>
#include <string_view>

#include "diag.hpp"
#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runSleep(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 1, 1);
    const std::string_view text = operands[0];
    const std::size_t point = text.find('.');
    const std::string_view whole = text.substr(0, point), fraction = point == text.npos ? "0" : text.substr(point + 1);
    const auto isNumber = [](std::string_view s, std::size_t most) { return !s.empty() && s.size() <= most && std::ranges::all_of(s, isDigit); };
    if (!isNumber(whole, 18) || !isNumber(fraction, 9)) usage("invalid number: ", text);

    timespec time{};
    for (char c : whole) time.tv_sec = time.tv_sec * 10 + (c - '0');
    for (std::size_t i = 0; i < 9; i++) time.tv_nsec = time.tv_nsec * 10 + (i < fraction.size() ? fraction[i] - '0' : 0);
    out.flush();
    while (::nanosleep(&time, &time) != 0 && errno == EINTR) {}
    return 0;
}

}  // namespace toolb
