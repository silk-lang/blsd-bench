#include "diag.hpp"

#include <unistd.h>

#include <cerrno>
#include <initializer_list>
#include <utility>

namespace toolb {
namespace {

std::string_view commandName = "toolb";

/// Writes a whole line at once.
void writeLine(std::string line) {
    line += '\n';
    for (std::string_view rest = line; !rest.empty();) {
        const ssize_t n = ::write(2, rest.data(), rest.size());
        if (n >= 0) rest.remove_prefix(static_cast<std::size_t>(n));
        else if (errno != EINTR) return;
    }
}

void printLine(std::initializer_list<std::string_view> parts) {
    std::string line = "toolb: ";
    for (std::string_view p : parts) line += p;
    writeLine(std::move(line));
}

}  // namespace

FileError::FileError(std::string path, int code) : FileError(std::move(path), reasonFor(code)) {}
void FileError::report() const { printLine({commandName, ": ", path_, ": ", reason_}); }

void setCommandName(std::string_view name) { commandName = name; }
void note(std::string_view text) { writeLine(std::string(text)); }
void diagPlain(std::string_view text) { printLine({text}); }
void diag(std::string_view text) { printLine({commandName, ": ", text}); }

void usage(std::string_view problem, std::string_view argument) {
    printLine({commandName, ": ", problem, argument});
    throw Exit{2};
}

std::string_view reasonFor(int code) {
    switch (code) {
    case ENOENT: return "No such file or directory";
    case ENOTDIR: return "Not a directory";
    case EISDIR: return "Is a directory";
    case EACCES:
    case EPERM: return "Permission denied";
    case EEXIST: return "File exists";
    case ENOTEMPTY: return "Directory not empty";
    default: return "Input/output error";
    }
}

}  // namespace toolb
