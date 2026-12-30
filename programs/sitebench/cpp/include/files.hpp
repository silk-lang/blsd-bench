// Folders and files. Nothing here follows symbolic links, except where it says so.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace siteb {

bool isFolder(const std::string& path);
bool isFile(const std::string& path);

/// The names of the files directly in a folder that end in `suffix`, in the order of their bytes. None if that fails.
std::optional<std::vector<std::string>> listFiles(const std::string& folder, std::string_view suffix);
/// The `.md` files in SRC/`folder` and the folders in it, relative to SRC, in the order of their bytes. Throws `Failure`.
std::vector<std::string> findPages(const std::string& src, const std::string& folder);
/// The size of all files in a folder and the folders in it.
std::uint64_t folderSize(const std::string& folder);

std::optional<std::string> readFile(const std::string& path);
bool writeFile(const std::string& path, std::string_view data);
/// Makes a folder and those it is in. It may also be there already, or be a link to one.
bool makeFolders(const std::string& path);
bool removeFile(const std::string& path);
bool renameFile(const std::string& from, const std::string& to);

}  // namespace siteb
