#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace md {

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
};

// One animation/tile group: frames laid out on a regular grid in a sheet.
struct SpriteGrid {
    std::string sheet;  // "02", "06", ...
    int x = 0, y = 0, w = 0, h = 0, px = 0, py = 0, cols = 1, start = 0, count = 0;
    std::vector<int> frames;        // optional: cell of each frame (else start + i)
    std::vector<int> transparent;   // palette indices keyed out
    std::vector<std::string> names; // optional frame labels

    Rect frame(int i) const;
    int index_of(const std::string& name) const;  // -1 if not found
};

// data/sprites.json
class SpriteMap {
public:
    static SpriteMap load(const std::filesystem::path& path);
    // From the file's text; origin names it in errors.
    static SpriteMap parse(std::string_view text, const std::string& origin);

    int world_count() const { return static_cast<int>(world_sheets_.size()); }
    // world is 1-based; tile grids share one layout across worlds.
    SpriteGrid tile(int world, const std::string& name) const;
    const SpriteGrid& grid(const std::string& sheet, const std::string& name) const;

    // How many border variants an edge ("top", "bottom", "left", "right") cycles through.
    int edge_variants(int world, const std::string& edge) const;

    const nlohmann::json& player_palette() const;

private:
    std::vector<std::string> world_sheets_;
    std::map<std::string, int> edge_variants_;                         // default per edge
    std::map<std::pair<int, std::string>, int> edge_variants_world_;  // (world, edge) override
    std::map<std::string, SpriteGrid> tile_grids_;
    std::map<std::string, SpriteGrid> grids_;  // key "sheet/name"
    std::shared_ptr<nlohmann::json> player_palette_;
};

}  // namespace md
