// Memory for strings that live as long as a page.
#pragma once

#include <algorithm>
#include <cstring>
#include <memory>
#include <string_view>
#include <vector>

namespace siteb {

class Arena {
public:
    std::string_view copy(std::string_view s) {
        if (s.empty()) return {};
        if (left_ < s.size()) grow(s.size());
        char* p = next_;
        std::memcpy(p, s.data(), s.size());
        next_ += s.size();
        left_ -= s.size();
        return {p, s.size()};
    }

private:
    void grow(std::size_t need) {
        const std::size_t size = std::max(size_, need);
        chunks_.push_back(std::make_unique_for_overwrite<char[]>(size));
        next_ = chunks_.back().get();
        left_ = size;
        if (size_ < std::size_t{1} << 20) size_ *= 2;
    }

    std::vector<std::unique_ptr<char[]>> chunks_;
    char* next_ = nullptr;
    std::size_t left_ = 0;
    std::size_t size_ = 4096;  // Of the next chunk.
};

}  // namespace siteb
