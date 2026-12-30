#include "commands.hpp"

#include <fcntl.h>

#include <cerrno>
#include <string>
#include <vector>

#include "diag.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runTee(Args args) {
    Options options(args, "a");
    bool appends = false;
    while (options.next()) appends = true;

    struct Target {
        std::string name;
        Descriptor file;
    };
    std::vector<Target> targets;
    int status = 0;
    for (const std::string& name : options.operands()) {
        int fd;
        do fd = ::open(name.c_str(), O_WRONLY | O_CREAT | (appends ? O_APPEND : O_TRUNC), 0666);
        while (fd < 0 && errno == EINTR);
        if (fd >= 0) {
            targets.push_back({name, Descriptor(fd)});
        } else {
            FileError(name, errno).report();
            status = 2;
        }
    }

    static Chunk buffer;
    const bool isRead = reported([&] {
        Input in("-");
        for (std::string_view s; !(s = in.read(buffer)).empty();) {
            out.write(s);
            for (Target& target : targets) {
                if (!target.file || writeAll(target.file.get(), s)) continue;
                FileError(target.name, errno).report();
                target.file.close();
                status = 2;
            }
        }
    });
    return isRead ? status : 2;
}

}  // namespace toolb
