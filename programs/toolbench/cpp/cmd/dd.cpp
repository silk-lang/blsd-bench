#include "commands.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "diag.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

struct Conversion {
    bool keepsRest = false, toUpper = false, toLower = false;

    static Conversion parse(std::string_view text) {
        Conversion c;
        for (std::string_view rest = text;;) {
            const std::size_t comma = rest.find(',');
            const std::string_view word = rest.substr(0, comma);
            if (word == "notrunc") c.keepsRest = true;
            else if (word == "ucase") c.toUpper = true;
            else if (word == "lcase") c.toLower = true;
            else usage("invalid argument: ", text);
            if (comma == rest.npos) break;
            rest.remove_prefix(comma + 1);
        }
        if (c.toUpper && c.toLower) usage("conflicting options");
        return c;
    }

    void apply(std::span<char> data) const {
        for (char& c : data) {
            if (toUpper && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
            if (toLower && c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
    }
};

struct Job {
    std::optional<std::string> input, output;
    std::uint64_t blockSize = 512, count = UINT64_MAX, skip = 0, seek = 0;
    Conversion conversion;

    explicit Job(Args operands) {
        for (const std::string& operand : operands) {
            const std::size_t equals = operand.find('=');
            const std::string key = operand.substr(0, equals);
            if (equals == operand.npos) usage("invalid argument: ", operand);
            const std::string value = operand.substr(equals + 1);
            if (key == "if") input = value;
            else if (key == "of") output = value;
            else if (key == "bs") blockSize = checked(parseSize(value), 1, value);
            else if (key == "count") count = checked(parseCount(value), 0, value);
            else if (key == "skip") skip = checked(parseCount(value), 0, value);
            else if (key == "seek") seek = checked(parseCount(value), 0, value);
            else if (key == "conv") conversion = Conversion::parse(value);
            else usage("invalid argument: ", operand);
        }
    }

private:
    static std::uint64_t checked(std::optional<std::int64_t> v, std::int64_t least, std::string_view text) {
        if (!v || *v < least) usage("invalid number: ", text);
        return static_cast<std::uint64_t>(*v);
    }
};

class Copier {
public:
    explicit Copier(const Job& job) : job_(job), inputName_(job.input.value_or("-")), outputName_(job.output.value_or("-")) {
        if (job.input) from_ = Descriptor(::open(job.input->c_str(), O_RDONLY));
        if (!from_) throw FileError(inputName_, errno);
        if (job.output) {
            to_ = Descriptor(::open(job.output->c_str(), O_WRONLY | O_CREAT, 0666));
            if (!to_) throw FileError(outputName_, errno);
        }
        if (job.seek > INT64_MAX / job.blockSize) throw FileError(outputName_, EIO);
        const auto offset = static_cast<off_t>(job.seek * job.blockSize);
        if (offset > 0 && ::lseek(target(), offset, SEEK_CUR) < 0) throw FileError(outputName_, errno);
        if (job.output && !job.conversion.keepsRest && ::ftruncate(target(), offset) != 0) throw FileError(outputName_, errno);
        block_.resize(job.blockSize);
    }

    void run() {
        skip();
        while (whole_ + partial_ < job_.count) {
            const std::span<char> data = read(block_.size());
            if (data.empty()) break;
            (data.size() == block_.size() ? whole_ : partial_)++;
            job_.conversion.apply(data);
            if (!writeAll(target(), {data.data(), data.size()})) throw FileError(outputName_, errno);
            bytes_ += data.size();
        }
        const std::string records = std::to_string(whole_) + '+' + std::to_string(partial_);
        note(records + " records in");
        note(records + " records out");
        note(std::to_string(bytes_) + " bytes copied");
    }

private:
    int target() const { return to_ ? to_.get() : STDOUT_FILENO; }

    std::span<char> read(std::size_t most) {
        for (;;) {
            const ssize_t n = ::read(from_.get(), block_.data(), most);
            if (n >= 0) return {block_.data(), static_cast<std::size_t>(n)};
            if (errno != EINTR) throw FileError(inputName_, errno);
        }
    }

    void skip() {
        std::uint64_t left;
        if (__builtin_mul_overflow(job_.skip, job_.blockSize, &left)) left = UINT64_MAX;
        while (left > 0) {
            const std::size_t n = read(std::min<std::uint64_t>(left, block_.size())).size();
            if (n == 0) return;
            left -= n;
        }
    }

    const Job& job_;
    std::string inputName_, outputName_;
    Descriptor from_{STDIN_FILENO}, to_;
    std::vector<char> block_;
    std::uint64_t whole_ = 0, partial_ = 0, bytes_ = 0;
};

}  // namespace

int runDd(Args args) {
    const Job job(operandsOnly(args));
    Copier(job).run();
    return 0;
}

}  // namespace toolb
