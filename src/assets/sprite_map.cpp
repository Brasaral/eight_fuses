#include "assets/sprite_map.hpp"

#include <fstream>
#include <iterator>
#include <memory>

#include <nlohmann/json.hpp>

#include "assets/iff.hpp"

namespace md {

using nlohmann::json;

Rect SpriteGrid::frame(int i) const {
    int c = frames.empty() ? start + i : frames[static_cast<std::size_t>(i)];
    return {x + (c % cols) * px, y + (c / cols) * py, w, h};
}

int SpriteGrid::index_of(const std::string& name) const {
    for (std::size_t i = 0; i < names.size(); ++i)
        if (names[i] == name) return static_cast<int>(i);
    return -1;
}

namespace {

SpriteGrid parse_grid(const std::string& sheet, const json& g) {
    SpriteGrid s;
    s.sheet = sheet;
    s.x = g.at("x");
    s.y = g.at("y");
    s.w = g.at("w");
    s.h = g.at("h");
    s.px = g.at("px");
    s.py = g.at("py");
    s.cols = g.at("cols");
    s.start = g.value("start", 0);
    s.count = g.at("count");
    if (g.contains("frames")) {  // cells picked one by one instead of a run
        s.frames = g["frames"].get<std::vector<int>>();
        s.count = static_cast<int>(s.frames.size());
    }
    if (g.contains("transparent")) s.transparent = g["transparent"].get<std::vector<int>>();
    if (g.contains("names")) {
        const auto& n = g["names"];
        if (n.is_string()) {  // "ABC..." -> one label per character
            for (char ch : n.get<std::string>()) s.names.emplace_back(1, ch);
        } else {
            s.names = n.get<std::vector<std::string>>();
        }
    }
    return s;
}

}  // namespace

SpriteMap SpriteMap::load(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw AssetError("cannot open " + path.string());
    const std::string text{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    return parse(text, path.string());
}

SpriteMap SpriteMap::parse(std::string_view text, const std::string& origin) {
    try {
        const json j = json::parse(text);
        SpriteMap m;
        const auto& layout = j.at("tileset_layout");
        // worlds are named world1..worldN
        for (int i = 1;; ++i) {
            auto key = "world" + std::to_string(i);
            if (!layout.at("sheets").contains(key)) break;
            m.world_sheets_.push_back(layout["sheets"][key].get<std::string>());
        }
        for (auto& [name, g] : layout.at("grids").items())
            if (name[0] != '_') m.tile_grids_[name] = parse_grid("", g);  // "_x": a comment
        if (layout.contains("edge_variants"))
            for (auto& [edge, n] : layout["edge_variants"].items()) m.edge_variants_[edge] = n.get<int>();
        if (layout.contains("edge_variants_by_world"))
            for (auto& [world, edges] : layout["edge_variants_by_world"].items()) {
                const int w = std::stoi(world.substr(5));  // "worldN"
                for (auto& [edge, n] : edges.items()) m.edge_variants_world_[{w, edge}] = n.get<int>();
            }

        for (auto& [sheet, s] : j.at("sheets").items())
            for (auto& [name, g] : s.at("grids").items()) m.grids_[sheet + "/" + name] = parse_grid(sheet, g);

        m.player_palette_ = std::make_shared<json>(j.at("player_palette"));
        return m;
    } catch (const json::exception& e) {
        throw AssetError(origin + ": " + e.what());
    }
}

SpriteGrid SpriteMap::tile(int world, const std::string& name) const {
    if (world < 1 || world > world_count()) throw AssetError("no world " + std::to_string(world));
    auto it = tile_grids_.find(name);
    if (it == tile_grids_.end()) throw AssetError("no tile group " + name);
    SpriteGrid g = it->second;
    g.sheet = world_sheets_[static_cast<std::size_t>(world - 1)];
    return g;
}

const SpriteGrid& SpriteMap::grid(const std::string& sheet, const std::string& name) const {
    auto it = grids_.find(sheet + "/" + name);
    if (it == grids_.end()) throw AssetError("no sprite group " + sheet + "/" + name);
    return it->second;
}

int SpriteMap::edge_variants(int world, const std::string& edge) const {
    if (auto it = edge_variants_world_.find({world, edge}); it != edge_variants_world_.end()) return it->second;
    if (auto it = edge_variants_.find(edge); it != edge_variants_.end()) return it->second;
    return 1;
}

const json& SpriteMap::player_palette() const { return *player_palette_; }

}  // namespace md
