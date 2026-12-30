#include "files.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>

namespace rayb {

std::string readFile(const std::string& path) {
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(std::fopen(path.c_str(), "rb"), std::fclose);
    if (!file) throw ioFailure(path, "cannot read");
    std::string data;
    std::size_t piece = 65536;
    while (data.size() <= MaxFile) {
        const std::size_t size = data.size(), want = std::min(piece, MaxFile + 1 - size);
        data.resize(size + want);
        const std::size_t got = std::fread(data.data() + size, 1, want, file.get());
        data.resize(size + got);
        if (got < want) break;
        piece *= 2;
    }
    if (std::ferror(file.get())) throw ioFailure(path, "cannot read");
    return data;
}

void writeFile(const std::string& path, std::initializer_list<std::span<const char>> parts) {
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) throw ioFailure(path, "cannot write");
    const bool isWritten = std::ranges::all_of(parts, [&](std::span<const char> p) { return p.empty() || std::fwrite(p.data(), 1, p.size(), file) == p.size(); });
    if (std::fclose(file) == 0 && isWritten) return;
    std::remove(path.c_str());
    throw ioFailure(path, "cannot write");
}

}  // namespace rayb
