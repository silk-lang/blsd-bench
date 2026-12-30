#include "commands.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>

#include "diag.hpp"
#include "files.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runTruncate(Args args) {
    Options options(args, "s:");
    std::optional<std::string> sizeText;
    while (options.next()) sizeText = options.value();
    if (!sizeText) usage("missing option");
    const char sign = sizeText->starts_with('+') || sizeText->starts_with('-') ? (*sizeText)[0] : '\0';
    const auto parsed = parseSize(std::string_view(*sizeText).substr(sign != 0));
    if (!parsed) usage("invalid number: ", *sizeText);
    const auto size = static_cast<std::uint64_t>(*parsed);
    expectOperands(options.operands(), 1, SIZE_MAX);
    int result = 0;
    for (const std::string& path : options.operands()) {
        const bool isWell = reported([&] {
            const Descriptor file(::open(path.c_str(), O_WRONLY | O_CREAT | O_NONBLOCK, 0666));
            Status status;
            if (!file || ::fstat(file.get(), &status) != 0) throw FileError(path, errno);
            const auto old = static_cast<std::uint64_t>(status.st_size);
            const std::uint64_t wanted = sign == '+' ? old + size : sign == '-' ? old - std::min(old, size) : size;
            if (wanted > INT64_MAX) throw FileError(path, EIO);
            if (::ftruncate(file.get(), static_cast<off_t>(wanted)) != 0) throw FileError(path, errno);
        });
        if (!isWell) result = 2;
    }
    return result;
}

}  // namespace toolb
