#include "commands.hpp"

#include <fcntl.h>
#include <sys/stat.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>

#include "diag.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runTouch(Args args) {
    Options options(args, "cd:");
    bool onlyExisting = false;
    std::optional<std::string> timeText;
    while (const char option = options.next()) {
        if (option == 'c') onlyExisting = true;
        if (option == 'd') timeText = options.value();
    }
    std::array<timespec, 2> given{};
    if (timeText) {
        const auto v = timeText->starts_with('@') ? parseInteger(timeText->substr(1)) : std::nullopt;
        if (!v) usage("invalid number: ", *timeText);
        given.fill({static_cast<time_t>(*v), 0});
    }
    expectOperands(options.operands(), 1, SIZE_MAX);
    const timespec* times = timeText ? given.data() : nullptr;  // Null is for now.
    int status = 0;
    for (const std::string& path : options.operands()) {
        const auto setTimes = [&] { return ::utimensat(AT_FDCWD, path.c_str(), times, 0) == 0; };
        if (setTimes()) continue;
        if (errno == ENOENT) {
            if (onlyExisting) continue;
            if (Descriptor(::open(path.c_str(), O_WRONLY | O_CREAT | O_NONBLOCK, 0666)) && setTimes()) continue;
        }
        FileError(path, errno).report();
        status = 2;
    }
    return status;
}

}  // namespace toolb
