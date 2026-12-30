#include "lines.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace toolb {

std::optional<std::string_view> LineReader::next() {
    std::size_t searched = begin_;
    for (;;) {
        const std::string_view text(buffer_.data(), end_);
        const std::size_t lf = text.find('\n', searched);
        if (lf != text.npos || (isAtEnd_ && begin_ < end_)) {
            const std::size_t from = std::exchange(begin_, lf != text.npos ? lf + 1 : end_);
            return text.substr(from, begin_ - from);
        }
        if (isAtEnd_) return std::nullopt;
        // The start of a line moves to the front, so that the rest of it fits behind.
        if (begin_ > 0) {
            std::memmove(buffer_.data(), buffer_.data() + begin_, end_ - begin_);
            end_ -= std::exchange(begin_, 0);
        }
        if (end_ == buffer_.size()) buffer_.resize(buffer_.size() * 2);
        searched = end_;
        const std::size_t n = input_.read(std::span(buffer_).subspan(end_)).size();
        isAtEnd_ = n == 0;
        end_ += n;
    }
}

std::optional<std::string_view> takeLine(std::string_view& rest) {
    if (rest.empty()) return std::nullopt;
    const std::string_view line = rest.substr(0, std::min(rest.find('\n'), rest.size() - 1) + 1);
    rest.remove_prefix(line.size());
    return line;
}

std::vector<std::string_view> splitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    while (const auto line = takeLine(text)) lines.push_back(*line);
    return lines;
}

}  // namespace toolb
