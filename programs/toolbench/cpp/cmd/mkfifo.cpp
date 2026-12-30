#include "commands.hpp"

#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"

namespace toolb {
int runMkfifo(Args args) {
    Options options(args, "m:");
    std::optional<std::string> modeText;
    while (options.next()) modeText = options.value();
    std::optional<ModeChange> mode;
    if (modeText && !(mode = ModeChange::parse(*modeText))) usage("invalid argument: ", *modeText);
    expectOperands(options.operands(), 1, SIZE_MAX);
    int status = 0;
    for (const std::string& path : options.operands()) {
        if (::mkfifo(path.c_str(), 0666) == 0 && (!mode || ::chmod(path.c_str(), mode->apply(0666, false)) == 0)) continue;
        FileError(path, errno).report();
        status = 2;
    }
    return status;
}

}  // namespace toolb
