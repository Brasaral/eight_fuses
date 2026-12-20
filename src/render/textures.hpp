#pragma once
#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include <SDL3/SDL.h>

#include "assets/iff.hpp"
#include "assets/sprite_map.hpp"

namespace md {

// Decodes the player's GFX/*.IMG sheets on demand and turns them into SDL
// textures. A texture is built per (sheet, transparent indices, palette), so
// the same sheet can appear keyed differently or recoloured per player.
class TextureCache {
public:
    TextureCache(SDL_Renderer* r, std::filesystem::path gfx_dir);
    ~TextureCache();
    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    const IndexedImage& sheet(const std::string& name);

    // palette_key names an alternate palette registered with add_palette().
    SDL_Texture* texture(const SpriteGrid& g, const std::string& palette_key = {});
    void add_palette(const std::string& key, const std::array<Rgb, 256>& pal);

    // Draws frame i of g with its top-left at (x, y) in logical pixels.
    void draw(const SpriteGrid& g, int i, float x, float y, const std::string& palette_key = {});
    // Same, multiplied by a colour and scaled by an integer factor.
    void draw_ex(const SpriteGrid& g, int i, float x, float y, SDL_Color tint, int scale = 1,
                 const std::string& palette_key = {});

    SDL_Renderer* renderer() const { return r_; }

private:
    SDL_Renderer* r_;
    std::filesystem::path gfx_dir_;
    std::map<std::string, IndexedImage> sheets_;
    std::map<std::string, std::array<Rgb, 256>> palettes_;
    std::map<std::string, SDL_Texture*> textures_;
};

}  // namespace md
