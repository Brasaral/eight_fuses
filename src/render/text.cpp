#include "render/text.hpp"

#include <cctype>

namespace md {

Text::Text(TextureCache& tex, const SpriteMap& map)
    : tex_(tex),
      letters_(map.grid("15", "font_white_letters")),
      digits_(map.grid("15", "font_white_digits")),
      marks_(map.grid("15", "font_white_marks")) {}

void Text::draw(float x, float y, std::string_view s, SDL_Color c, int scale) {
    SDL_Renderer* r = tex_.renderer();
    for (char ch : s) {
        const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (u >= 'A' && u <= 'Z') {
            tex_.draw_ex(letters_, u - 'A', x, y, c, scale);
        } else if (u >= '0' && u <= '9') {
            tex_.draw_ex(digits_, u - '0', x, y, c, scale);
        } else if (u == '!') {
            tex_.draw_ex(marks_, 0, x, y, c, scale);
        } else if (u == '.') {
            tex_.draw_ex(marks_, 1, x, y, c, scale);
        } else if (u != ' ') {
            char buf[2] = {ch, 0};
            SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
            if (scale == 1) {
                SDL_RenderDebugText(r, x, y, buf);
            } else {
                float sx, sy;
                SDL_GetRenderScale(r, &sx, &sy);
                SDL_SetRenderScale(r, sx * static_cast<float>(scale), sy * static_cast<float>(scale));
                SDL_RenderDebugText(r, x / static_cast<float>(scale), y / static_cast<float>(scale), buf);
                SDL_SetRenderScale(r, sx, sy);
            }
        }
        x += static_cast<float>(8 * scale);
    }
}

void Text::draw_centered(float cx, float y, std::string_view s, SDL_Color c, int scale) {
    draw(cx - width(s, scale) / 2, y, s, c, scale);
}

}  // namespace md
