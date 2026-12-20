#include "render/textures.hpp"

#include <algorithm>
#include <vector>

namespace md {

TextureCache::TextureCache(SDL_Renderer* r, std::filesystem::path gfx_dir)
    : r_(r), gfx_dir_(std::move(gfx_dir)) {}

TextureCache::~TextureCache() {
    for (auto& [k, t] : textures_) SDL_DestroyTexture(t);
}

const IndexedImage& TextureCache::sheet(const std::string& name) {
    auto it = sheets_.find(name);
    if (it != sheets_.end()) return it->second;
    auto path = gfx_dir_ / (name + ".IMG");
    if (!std::filesystem::exists(path)) path = gfx_dir_ / (name + ".img");
    auto bytes = read_file(path);
    return sheets_.emplace(name, decode_ilbm(bytes)).first->second;
}

void TextureCache::add_palette(const std::string& key, const std::array<Rgb, 256>& pal) {
    palettes_[key] = pal;
    // drop textures built with an older version of this palette
    for (auto it = textures_.begin(); it != textures_.end();) {
        if (it->first.ends_with("|" + key)) {
            SDL_DestroyTexture(it->second);
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
}

SDL_Texture* TextureCache::texture(const SpriteGrid& g, const std::string& palette_key) {
    std::vector<int> tr = g.transparent;
    std::sort(tr.begin(), tr.end());
    std::string key = g.sheet + "|";
    for (int t : tr) key += std::to_string(t) + ",";
    key += "|" + palette_key;

    if (auto it = textures_.find(key); it != textures_.end()) return it->second;

    const IndexedImage& img = sheet(g.sheet);
    const auto& pal = palette_key.empty() ? img.palette : palettes_.at(palette_key);
    std::array<bool, 256> clear{};
    for (int t : tr) clear[static_cast<std::size_t>(t & 255)] = true;

    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(img.w * img.h * 4));
    for (std::size_t i = 0; i < img.pixels.size(); ++i) {
        const std::uint8_t idx = img.pixels[i];
        const Rgb c = pal[idx];
        rgba[i * 4 + 0] = c.r;
        rgba[i * 4 + 1] = c.g;
        rgba[i * 4 + 2] = c.b;
        rgba[i * 4 + 3] = clear[idx] ? 0 : 255;
    }
    SDL_Texture* t = SDL_CreateTexture(r_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, img.w, img.h);
    if (!t) throw AssetError(std::string("SDL_CreateTexture: ") + SDL_GetError());
    SDL_UpdateTexture(t, nullptr, rgba.data(), img.w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
    textures_[key] = t;
    return t;
}

void TextureCache::draw(const SpriteGrid& g, int i, float x, float y, const std::string& palette_key) {
    Rect f = g.frame(i);
    SDL_FRect src{static_cast<float>(f.x), static_cast<float>(f.y), static_cast<float>(f.w), static_cast<float>(f.h)};
    SDL_FRect dst{x, y, static_cast<float>(f.w), static_cast<float>(f.h)};
    SDL_RenderTexture(r_, texture(g, palette_key), &src, &dst);
}

}  // namespace md

namespace md {

void TextureCache::draw_ex(const SpriteGrid& g, int i, float x, float y, SDL_Color tint, int scale,
                           const std::string& palette_key) {
    Rect f = g.frame(i);
    SDL_Texture* t = texture(g, palette_key);
    SDL_FRect src{static_cast<float>(f.x), static_cast<float>(f.y), static_cast<float>(f.w), static_cast<float>(f.h)};
    SDL_FRect dst{x, y, static_cast<float>(f.w * scale), static_cast<float>(f.h * scale)};
    SDL_SetTextureColorMod(t, tint.r, tint.g, tint.b);
    SDL_SetTextureAlphaMod(t, tint.a);
    SDL_RenderTexture(r_, t, &src, &dst);
    SDL_SetTextureColorMod(t, 255, 255, 255);
    SDL_SetTextureAlphaMod(t, 255);
}

}  // namespace md
