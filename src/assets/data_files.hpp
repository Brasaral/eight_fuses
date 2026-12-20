#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace md {

// The game's own data files (data/*.json: sprite map, rules, sounds). A copy
// of each is built into the executable; a data/ folder found on disk takes
// precedence, file by file, so they can be edited without rebuilding.

// The built-in copy of data/<name>, if there is one (generated at build time).
std::optional<std::string_view> embedded_data(std::string_view name);

struct DataFile {
    std::string text;
    std::string origin;  // the path read, or "built-in <name>"
};

// <dir>/<name> if dir is set and the file exists, else the built-in copy.
// Throws AssetError when neither exists.
DataFile read_data_file(const std::optional<std::filesystem::path>& dir, std::string_view name);

}  // namespace md
