#include "files.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <memory>

#include "failure.hpp"

namespace fs = std::filesystem;

namespace siteb {
namespace {

void collectPages(const std::string& src, const std::string& folder, std::vector<std::string>& pages) {
    std::error_code error;
    fs::directory_iterator entry(src + "/" + folder, error);
    for (; !error && entry != fs::directory_iterator(); entry.increment(error)) {
        std::string path = folder + "/" + entry->path().filename().string();
        const fs::file_status status = entry->symlink_status(error);
        if (error) throw Failure{category::Io, path};
        if (fs::is_directory(status)) collectPages(src, path, pages);
        else if (fs::is_regular_file(status) && path.ends_with(".md")) pages.push_back(std::move(path));
    }
    if (error) throw Failure{category::Io, folder};
}

}  // namespace

bool isFolder(const std::string& path) {
    std::error_code error;
    return fs::is_directory(fs::symlink_status(path, error));
}

bool isFile(const std::string& path) {
    std::error_code error;
    return fs::is_regular_file(fs::symlink_status(path, error));
}

std::optional<std::vector<std::string>> listFiles(const std::string& folder, std::string_view suffix) {
    std::vector<std::string> names;
    std::error_code error;
    fs::directory_iterator entry(folder, error);
    for (; !error && entry != fs::directory_iterator(); entry.increment(error)) {
        std::string name = entry->path().filename().string();
        if (!name.ends_with(suffix)) continue;
        const fs::file_status status = entry->symlink_status(error);
        if (error) return std::nullopt;
        if (fs::is_regular_file(status)) names.push_back(std::move(name));
    }
    if (error) return std::nullopt;
    std::ranges::sort(names);
    return names;
}

std::vector<std::string> findPages(const std::string& src, const std::string& folder) {
    std::vector<std::string> pages;
    collectPages(src, folder, pages);
    std::ranges::sort(pages);
    return pages;
}

std::uint64_t folderSize(const std::string& folder) {
    std::uint64_t total = 0;
    std::error_code error;
    fs::recursive_directory_iterator entry(folder, error);
    for (; !error && entry != fs::recursive_directory_iterator(); entry.increment(error)) {
        if (!fs::is_regular_file(entry->symlink_status(error))) continue;
        const std::uintmax_t size = entry->file_size(error);
        if (!error) total += size;
    }
    return total;
}

std::optional<std::string> readFile(const std::string& path) {
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(std::fopen(path.c_str(), "rb"), std::fclose);
    if (!file) return std::nullopt;
    std::string data;
    std::array<char, 65536> piece;
    while (const std::size_t n = std::fread(piece.data(), 1, piece.size(), file.get())) data.append(piece.data(), n);
    if (std::ferror(file.get())) return std::nullopt;
    return data;
}

bool writeFile(const std::string& path, std::string_view data) {
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) return false;
    const bool isWritten = data.empty() || std::fwrite(data.data(), 1, data.size(), file) == data.size();
    return std::fclose(file) == 0 && isWritten;
}

bool makeFolders(const std::string& path) {
    std::error_code error;
    if (fs::is_directory(path, error)) return true;
    fs::create_directories(path, error);
    return fs::is_directory(path, error);
}

bool removeFile(const std::string& path) {
    std::error_code error;
    return fs::remove(path, error);
}

bool renameFile(const std::string& from, const std::string& to) {
    std::error_code error;
    fs::rename(from, to, error);
    return !error;
}

}  // namespace siteb
