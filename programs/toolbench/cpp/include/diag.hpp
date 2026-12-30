// Messages on standard error, and the exceptions that end a command.
#pragma once

#include <string>
#include <string_view>

namespace toolb {

/// Ends the command. What it has to say has been said.
struct Exit {
    int status;
};

/// Something is wrong with a file. The command reports it and goes on, or ends with 2.
class FileError {
public:
    FileError(std::string path, std::string_view reason) : path_(std::move(path)), reason_(reason) {}
    /// With the text for a value of errno.
    FileError(std::string path, int code);

    void report() const;

private:
    std::string path_;
    std::string_view reason_;  // Always a constant.
};

void setCommandName(std::string_view name);
/// Prints the text as a line.
void note(std::string_view text);
/// Prints `toolb: ` and the text.
void diagPlain(std::string_view text);
/// Prints `toolb: `, the name of the command and the text.
void diag(std::string_view text);
/// Ends the command because of how it was called.
[[noreturn]] void usage(std::string_view problem, std::string_view argument = {});

/// The text for a value of errno.
std::string_view reasonFor(int code);

/// Does something, and reports a file error in it. Whether there was none.
template <typename Action>
bool reported(Action&& action) {
    try {
        action();
        return true;
    } catch (const FileError& e) {
        e.report();
        return false;
    }
}

}  // namespace toolb
