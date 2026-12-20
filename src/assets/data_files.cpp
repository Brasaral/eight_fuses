#include "assets/data_files.hpp"

#include <fstream>
#include <iterator>

#include "assets/iff.hpp"

namespace md {

DataFile read_data_file(const std::optional<std::filesystem::path>& dir, std::string_view name) {
    if (dir) {
        const std::filesystem::path p = *dir / std::string(name);
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::ifstream f(p, std::ios::binary);
            if (!f) throw AssetError("cannot open " + p.string());
            return {std::string{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()}, p.string()};
        }
    }
    if (auto text = embedded_data(name)) return {std::string(*text), "built-in " + std::string(name)};
    throw AssetError("data file " + std::string(name) + " not found");
}

}  // namespace md
