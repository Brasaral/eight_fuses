#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

#include "assets/data_files.hpp"
#include "assets/iff.hpp"
#include "assets/rules_loader.hpp"
#include "assets/player_palette.hpp"
#include "assets/sprite_map.hpp"
#include "core/monsters.hpp"

namespace fs = std::filesystem;
using namespace md;

static std::uint64_t fnv1a(const std::uint8_t* p, std::size_t n) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (std::size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ULL;
    return h;
}

static fs::path data_dir() { return fs::path(EIGHTFUSES_SOURCE_DIR) / "data"; }

TEST_CASE("data files: built in, a data/ folder takes precedence file by file") {
    for (const char* name : {"sprites.json", "rules.json", "sounds.json"}) {
        std::ifstream f(data_dir() / name, std::ios::binary);
        const std::string on_disk{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
        const DataFile built_in = read_data_file(std::nullopt, name);
        CHECK(built_in.text == on_disk);
        CHECK(built_in.origin == std::string("built-in ") + name);
    }
    CHECK_NOTHROW(SpriteMap::parse(read_data_file(std::nullopt, "sprites.json").text, "built-in"));
    CHECK_NOTHROW(parse_rules(read_data_file(std::nullopt, "rules.json").text, "built-in"));
    CHECK_THROWS_AS(read_data_file(std::nullopt, "nothing.json"), AssetError);

    const fs::path dir = fs::temp_directory_path() / "eightfuses_test_data";
    fs::create_directories(dir);
    std::ofstream(dir / "rules.json") << "{}";
    CHECK(read_data_file(dir, "rules.json").text == "{}");
    CHECK(read_data_file(dir, "rules.json").origin == (dir / "rules.json").string());
    CHECK(read_data_file(dir, "sprites.json").origin == "built-in sprites.json");  // missing there
    fs::remove_all(dir);
}

// The original game is not part of the repo: these tests run only when it is
// present (EIGHTFUSES_GAME_FILES or ./dyna in the source tree).
static std::optional<fs::path> gfx_dir() {
    fs::path base = std::getenv("EIGHTFUSES_GAME_FILES") ? fs::path(std::getenv("EIGHTFUSES_GAME_FILES"))
                                                  : fs::path(EIGHTFUSES_SOURCE_DIR) / "dyna";
    if (fs::exists(base / "GFX" / "06.IMG")) return base / "GFX";
    return std::nullopt;
}

TEST_CASE("iff: C++ decoder matches the Python reference decoder") {
    auto gfx = gfx_dir();
    if (!gfx) {
        MESSAGE("original game files not found, skipping");
        return;
    }
    struct Ref {
        const char* name;
        int w, h;
        std::uint64_t pixels, palette;
    };
    // Hashes of tools/decode_assets.py output (palette indices + CMAP bytes).
    const Ref refs[] = {
        {"01", 320, 200, 0x0ffddcb94779f71bULL, 0x9528a7c57394e4adULL},
        {"02", 320, 200, 0x23cbd5a8fcdd140fULL, 0x01fd3f3693432635ULL},
        {"05", 320, 101, 0x63ee4a584c2d28f4ULL, 0x0c528e7c2d24e133ULL},
        {"06", 320, 200, 0xbeae9f640bc92635ULL, 0xb4c7c953e721d900ULL},
        {"13", 320, 200, 0x5745ce786ee7a05bULL, 0xb6c354dad60c4214ULL},
        {"15", 320, 200, 0xcc1e48e380de1565ULL, 0x24c6fd645a272110ULL},
    };
    for (const auto& r : refs) {
        CAPTURE(r.name);
        IndexedImage img = decode_ilbm(read_file(*gfx / (std::string(r.name) + ".IMG")));
        CHECK(img.w == r.w);
        CHECK(img.h == r.h);
        CHECK(fnv1a(img.pixels.data(), img.pixels.size()) == r.pixels);
        CHECK(fnv1a(reinterpret_cast<const std::uint8_t*>(img.palette.data()), 768) == r.palette);
    }
}

TEST_CASE("iff: rejects garbage") {
    std::vector<std::uint8_t> junk(64, 0x58);
    CHECK_THROWS_AS(decode_ilbm(junk), AssetError);
}

TEST_CASE("sprite map: loads and resolves groups") {
    SpriteMap m = SpriteMap::load(data_dir() / "sprites.json");
    CHECK(m.world_count() == 8);
    SpriteGrid b = m.tile(3, "border");
    CHECK(b.sheet == "08");
    CHECK(b.index_of("corner_br") == 7);
    Rect r = b.frame(b.index_of("corner_br"));
    CHECK(r.x == 64 + 7 * 16);
    CHECK(r.y == 0);
    const SpriteGrid& blue = m.grid("02", "bomber_blue");
    Rect f = blue.frame(0);  // frame 60 of the 13-column run
    CHECK(f.x == (60 % 13) * 24);
    CHECK(f.y == (60 / 13) * 24);
    CHECK(m.grid("01", "font_letters").index_of("Q") == 16);
}

TEST_CASE("sprite map: world 3 sides have only two border variants") {
    SpriteMap m = SpriteMap::load(data_dir() / "sprites.json");
    CHECK(m.edge_variants(1, "left") == 3);
    CHECK(m.edge_variants(1, "top") == 2);
    CHECK(m.edge_variants(3, "left") == 2);
    CHECK(m.edge_variants(3, "right") == 2);
    CHECK(m.edge_variants(3, "bottom") == 3);
}

TEST_CASE("player palette: 8 distinct looks, white is the original") {
    SpriteMap m = SpriteMap::load(data_dir() / "sprites.json");
    std::array<Rgb, 256> base{};
    for (std::size_t i = 0; i < 256; ++i) base[i] = {static_cast<std::uint8_t>(i), 0, 0};
    CHECK(player_look(m, base, 0).palette == base);
    for (int s = 1; s < 8; ++s) {
        auto look = player_look(m, base, s);
        CHECK(look.palette[254] != base[254]);  // body recoloured
        CHECK(look.palette[244] == base[244]);  // outline kept
        CHECK(look.palette[245] == base[245]);  // face kept
        for (int t = 1; t < s; ++t) CHECK(player_look(m, base, t).palette[254] != look.palette[254]);
    }
}

TEST_CASE("bomb palette: the bomb's indices take the player's colour, the rest stays") {
    SpriteMap m = SpriteMap::load(data_dir() / "sprites.json");
    std::array<Rgb, 256> base{};
    for (std::size_t i = 0; i < 256; ++i) base[i] = {static_cast<std::uint8_t>(i), 1, 2};
    for (int s = 1; s < 8; ++s) {
        const PlayerLook look = player_look(m, base, s);
        const auto a = bomb_palette(m, look, "07", base);
        for (int idx : {0, 16, 26}) CHECK(a[static_cast<std::size_t>(idx)] != base[static_cast<std::size_t>(idx)]);
        CHECK(a[7] == base[7]);   // world 1's extra shine only on its own sheet
        CHECK(a[28] == base[28]);  // the white glint stays
        CHECK(a[3] == base[3]);
        CHECK(bomb_palette(m, look, "06", base)[7] != base[7]);
        for (int t = 1; t < s; ++t) CHECK(bomb_palette(m, player_look(m, base, t), "07", base)[16] != a[16]);
    }
}

TEST_CASE("sprites.json: every monster kind has its walk and death frames") {
    const SpriteMap map = SpriteMap::load(std::filesystem::path(EIGHTFUSES_SOURCE_DIR) / "data" / "sprites.json");
    CHECK_NOTHROW(map.grid("04", "monster_die_tail"));
    for (int k = 0; k < static_cast<int>(kMonsterKinds.size()); ++k) {
        if (monster_on_world_sheet(k)) continue;  // checked below
        const std::string n = std::string("monster_") + kMonsterKinds[static_cast<std::size_t>(k)].name;
        CAPTURE(n);
        CHECK_NOTHROW(map.grid("04", n + "_die"));
        if (monster_faces(k)) {
            for (const char* d : {"_up", "_down", "_left", "_right"}) CHECK_NOTHROW(map.grid("04", n + d));
        } else {
            CHECK_NOTHROW(map.grid("04", n));
        }
    }
    for (int w = 1; w <= kWorlds; ++w)
        for (int st = 1; st <= kStagesPerWorld; ++st)
            for (const MonsterGroup& g : stage_spec(w, st).groups) CHECK(g.kind < kMonsterKinds.size());
    for (int w : {1, 3})  // the snake's sheets
        for (const char* c : {"blue", "yellow", "violet"})
            for (const char* part : {"head_up", "head_down", "head_left", "head_right", "body_up", "body_down", "body_left", "body_right", "tail_up",
                                     "tail_down", "tail_left", "tail_right"})
                CHECK_NOTHROW(map.tile(w, std::string("snake_") + c + "_" + part));
    CHECK_NOTHROW(map.tile(1, "boss_burst"));
    for (const char* n : {"fluffy_birth", "fluffy", "fluffy_die", "rabbit_blue", "rabbit_yellow", "rabbit_red", "rabbit_die"})
        CHECK_NOTHROW(map.tile(2, n));
    for (int w : {4, 6})  // the cyclopes' sheets
        for (const char* n : {"cyclops_purple", "cyclops_red", "cyclops_die", "giant_blue", "giant_green", "giant_yellow", "giant_red", "giant_die"})
            CHECK_NOTHROW(map.tile(w, n));
    for (const char* n : {"devil_blue", "devil_blue_hit", "devil_yellow", "devil_yellow_hit", "devil_red", "devil_die", "devil_shield"})
        CHECK_NOTHROW(map.tile(7, n));
}
