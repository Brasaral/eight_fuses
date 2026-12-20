#pragma once
#include <string_view>

#include <SDL3/SDL.h>

#include "assets/sprite_map.hpp"
#include "render/textures.hpp"

namespace md {

namespace color {
inline constexpr SDL_Color White{255, 255, 255, 255};
inline constexpr SDL_Color Yellow{255, 220, 80, 255};
inline constexpr SDL_Color Dim{150, 160, 190, 255};
inline constexpr SDL_Color Red{255, 90, 90, 255};
inline constexpr SDL_Color Green{140, 230, 140, 255};
}  // namespace color

// 8x8 text in the game's own white font (sheet 15), tinted per call.
// Characters the font lacks (: - < > / etc.) fall back to SDL's debug font.
class Text {
public:
    Text(TextureCache& tex, const SpriteMap& map);

    void draw(float x, float y, std::string_view s, SDL_Color c = color::White, int scale = 1);
    void draw_centered(float cx, float y, std::string_view s, SDL_Color c = color::White, int scale = 1);
    static float width(std::string_view s, int scale = 1) { return static_cast<float>(s.size() * 8 * scale); }

private:
    TextureCache& tex_;
    const SpriteGrid& letters_;
    const SpriteGrid& digits_;
    const SpriteGrid& marks_;
};

}  // namespace md
