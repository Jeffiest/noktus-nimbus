#include "ui/node/render_canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>

#include "menu_draw.hpp"
#include "platform/datapacks.hpp"
#include "rect.hpp"
#include "render/draw2d.hpp"
#include "render/texture_registry.hpp"
#include "snd.hpp"
#include "texture.hpp"

namespace dc::ui::node {

namespace {

namespace draw2d = render::draw2d;

/** A picture a TextureRef names: retail's by name, a pack's by its path, or the port's own by its binding. */
struct Picture {
    std::string                name; /**< Retail's picture's name; empty for a pack's or the port's own. */
    gfx::TextureBinding        binding;
    std::string                pack;    /**< A pack's picture's path, case-folded; empty for retail's or the port's own. */
    render::PortDecodedTexture pending; /**< A pack's picture's pixels, kept until its texture is made. */
    unsigned                   key = 0; /**< A pack's picture's texture, once made. */
    Vec2                       size{};  /**< A pack's picture's size in texels. */
};

std::vector<Picture> &Pictures() {
    static std::vector<Picture> pictures;
    return pictures;
}

Picture *Find(const TextureRef &texture) {
    std::vector<Picture> &pictures = Pictures();
    return texture.id != 0 && texture.id <= pictures.size() ? &pictures[texture.id - 1] : nullptr;
}

game::CTexture *FindMenuPicture(const std::string &name) {
    game::CTexture *found = draw2d::Get().find_texture(name.c_str());
    if (found == nullptr) {
        found = game::TexManager.GetTexture(const_cast<char *>(name.c_str()), -1);
    }
    return found;
}

// The GS's colour scale: 0x80 is one, for a picture's colour (texel times it) and for alpha.
u_char Gs(float value) { return static_cast<u_char>(std::clamp(std::lround(value * 128.0f), 0L, 255L)); }

u_char GsAlpha(float value) { return static_cast<u_char>(std::clamp(std::lround(value * 128.0f), 0L, 128L)); }

u_char Byte(float value) { return static_cast<u_char>(std::clamp(std::lround(value * 255.0f), 0L, 255L)); }

bool Whole(float value) { return value == std::floor(value) && std::abs(value) < 32768.0f; }

bool Whole(const Rect2 &rect) { return Whole(rect.x) && Whole(rect.y) && Whole(rect.w) && Whole(rect.h); }

game::CRect_i_ IntRect(const Rect2 &rect) {
    return {static_cast<int>(rect.x), static_cast<int>(rect.y), static_cast<int>(rect.w), static_cast<int>(rect.h)};
}

std::array<gfx::Vertex2D, 4> Quad(const Rect2 &dest, const Rect2 &source, u_char r, u_char g, u_char b, u_char a) {
    return {
        draw2d::Vertex(dest.x, dest.y, 0.0f, source.x, source.y, r, g, b, a),
        draw2d::Vertex(dest.Right(), dest.y, 0.0f, source.Right(), source.y, r, g, b, a),
        draw2d::Vertex(dest.Right(), dest.Bottom(), 0.0f, source.Right(), source.Bottom(), r, g, b, a),
        draw2d::Vertex(dest.x, dest.Bottom(), 0.0f, source.x, source.Bottom(), r, g, b, a),
    };
}

/** Retail's bilinear switch set for one draw and put back after it. */
class ScopedBilinear {
public:
    explicit ScopedBilinear(TextureFilter filter) : m_was(game::PortBilinear()) {
        game::setbilinear(filter == TextureFilter::Linear ? 1 : 0);
    }
    ~ScopedBilinear() { game::setbilinear(m_was); }
    ScopedBilinear(const ScopedBilinear &) = delete;
    ScopedBilinear &operator=(const ScopedBilinear &) = delete;

private:
    int m_was;
};

} // namespace

TextureRef MenuPicture(std::string_view name) {
    std::vector<Picture> &pictures = Pictures();
    auto                  found = std::ranges::find_if(pictures, [&](const Picture &picture) { return picture.name == name; });
    if (found == pictures.end()) {
        pictures.push_back({.name = std::string(name), .binding = {}});
        found = pictures.end() - 1;
    }
    TextureRef ref{.id = static_cast<std::uint64_t>(found - pictures.begin()) + 1, .size = {}};
    if (const game::CTexture *loaded = FindMenuPicture(found->name)) {
        ref.size = {static_cast<float>(loaded->width), static_cast<float>(loaded->height)};
    }
    return ref;
}

TextureRef PackPicture(std::string_view path, std::string &why) {
    // Big enough for a whole screen at four times the game's detail.
    constexpr int kLargest = 4096;
    std::vector<Picture> &pictures = Pictures();
    // By the path as the packs compare it, so one file is read once however a document spells it.
    const std::string     key = vfs::FoldKey(path);
    auto                  found = std::ranges::find_if(pictures, [&](const Picture &picture) { return picture.pack == key; });
    if (found == pictures.end()) {
        const std::vector<vfs::Ref> files = platform::datapacks::Find(path);
        if (files.empty()) {
            why = "is in no pack";
            return {};
        }
        std::vector<std::uint8_t> bytes;
        std::vector<std::uint8_t> rgba;
        int                       width = 0;
        int                       height = 0;
        if (!vfs::Read(files.front(), bytes)) {
            why = "can't be read";
            return {};
        }
        if (!render::PortDecodePicture(bytes, width, height, rgba, why)) {
            return {};
        }
        if (width < 1 || height < 1 || width > kLargest || height > kLargest) {
            why = std::format("is {}x{}, larger than {} on a side", width, height, kLargest);
            return {};
        }
        Picture picture;
        picture.pack = key;
        picture.pending.width = static_cast<unsigned>(width);
        picture.pending.height = static_cast<unsigned>(height);
        picture.pending.format = gfx::TextureFormat::Rgba8;
        picture.pending.has_alpha = true;
        picture.pending.levels.push_back(std::move(rgba));
        picture.size = {static_cast<float>(width), static_cast<float>(height)};
        pictures.push_back(std::move(picture));
        found = pictures.end() - 1;
    }
    return {.id = static_cast<std::uint64_t>(found - pictures.begin()) + 1, .size = found->size};
}

TextureRef OwnPicture(const gfx::TextureBinding &binding, Vec2 size) {
    std::vector<Picture> &pictures = Pictures();
    auto found = std::ranges::find_if(pictures, [&](const Picture &picture) {
        return picture.name.empty() && picture.pack.empty() && picture.binding == binding;
    });
    if (found == pictures.end()) {
        pictures.push_back({.name = {}, .binding = binding});
        found = pictures.end() - 1;
    }
    return {.id = static_cast<std::uint64_t>(found - pictures.begin()) + 1, .size = size};
}

void ForgetOwnPicture(const gfx::TextureBinding &binding) {
    for (Picture &picture : Pictures()) {
        if (picture.name.empty() && picture.pack.empty() && picture.binding == binding) {
            picture.binding = {};
        }
    }
}

RenderCanvas::RenderCanvas() {
    if (const gfx::LogicalRect *outer = draw2d::Clip()) {
        m_outer = Rect2{outer->x, outer->y, outer->w, outer->h};
    }
}

RenderCanvas::~RenderCanvas() {
    if (!m_clips.empty()) {
        m_clips.clear();
        ApplyClip();
    }
}

void RenderCanvas::DrawRect(const Rect2 &rect, const Color &color) {
    if (rect.w <= 0.0f || rect.h <= 0.0f || color.a <= 0.0f) {
        return;
    }
    std::array<gfx::Vertex2D, 4> quad = Quad(rect, {}, Byte(color.r), Byte(color.g), Byte(color.b), GsAlpha(color.a));
    draw2d::DrawUntextured(gfx::Primitive::Quads, quad, draw2d::SpriteState());
    draw2d::RestoreTestZbuf();
}

void RenderCanvas::DrawTexture(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color) {
    Picture *picture = Find(texture);
    if (picture == nullptr || dest.w <= 0.0f || dest.h <= 0.0f || color.a <= 0.0f) {
        return;
    }
    const u_char r = Gs(color.r);
    const u_char g = Gs(color.g);
    const u_char b = Gs(color.b);
    const u_char a = GsAlpha(color.a);

    if (!picture->pack.empty()) {
        // Made once the renderer is up (until then PortCreateTexture makes none, and this asks again next time).
        if (picture->key == 0 && !picture->pending.levels.empty()) {
            picture->key = render::PortCreateTexture(picture->pending, render::PortTextureOwner::Other, nullptr);
            if (picture->key != 0) {
                picture->pending = {};
            }
        }
        if (picture->key == 0) {
            return;
        }
        // TCC set: the picture's own alpha, as the packs' item icons are drawn.
        const u_long tex0 = static_cast<u_long>(picture->key) | (1ull << 34);
        const u_long tex1 = (filter == TextureFilter::Linear ? 0x20ul : 0ul) | 0x41;
        std::array<gfx::Vertex2D, 4> quad = Quad(dest, source, r, g, b, a);
        draw2d::DrawTextured(gfx::Primitive::Quads, quad, tex0, tex1, draw2d::SpriteState());
        draw2d::RestoreTestZbuf();
        return;
    }
    if (picture->name.empty()) {
        if (picture->binding.texture == gfx::kNullTexture) {
            return;
        }
        gfx::TextureBinding binding = picture->binding;
        binding.filter = filter == TextureFilter::Linear ? gfx::Filter::Linear : gfx::Filter::Nearest;
        std::array<gfx::Vertex2D, 4> quad = Quad(dest, source, r, g, b, a);
        draw2d::DrawBound(gfx::Primitive::Quads, quad, binding, draw2d::SpriteState());
        draw2d::RestoreTestZbuf();
        return;
    }

    game::CTexture *loaded = FindMenuPicture(picture->name);
    if (loaded == nullptr) {
        return;
    }
    if (loaded->block >= 0) {
        game::MenuTextureReload(loaded->block);
    }
    const ScopedBilinear bilinear(filter);
    if (Whole(dest) && Whole(source)) {
        // As the framework drew retail's pictures: as painted through the alpha-only call (Picture), tinted through the coloured one; their
        // swaps for retail's sprites differ.
        if (r == 0x80 && g == 0x80 && b == 0x80) {
            game::DrawMenu2DSprite(loaded, IntRect(dest), IntRect(source), a);
        } else {
            game::DrawMenu2DSprite(loaded, IntRect(dest), IntRect(source), r, g, b, a);
        }
        return;
    }
    std::array<gfx::Vertex2D, 4> quad = Quad(dest, source, r, g, b, a);
    const u_long                 tex1 = (static_cast<u_long>(game::PortBilinear()) << 5) | 0x41;
    draw2d::DrawTextured(gfx::Primitive::Quads, quad, loaded->tex0, tex1, draw2d::SpriteState());
    draw2d::RestoreTestZbuf();
}

void RenderCanvas::DrawTextureShaded(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &top, const Color &bottom) {
    Picture *picture = Find(texture);
    if (picture == nullptr || dest.w <= 0.0f || dest.h <= 0.0f || (top.a <= 0.0f && bottom.a <= 0.0f)) {
        return;
    }
    game::spRGBA upper = {.r = Gs(top.r), .g = Gs(top.g), .b = Gs(top.b), .a = GsAlpha(top.a)};
    game::spRGBA lower = {.r = Gs(bottom.r), .g = Gs(bottom.g), .b = Gs(bottom.b), .a = GsAlpha(bottom.a)};
    if (!picture->name.empty()) {
        game::CTexture *loaded = FindMenuPicture(picture->name);
        if (loaded == nullptr) {
            return;
        }
        if (loaded->block >= 0) {
            game::MenuTextureReload(loaded->block);
        }
        const ScopedBilinear bilinear(filter);
        if (Whole(dest) && Whole(source)) {
            // As retail drew its shaded sprites: the corner-coloured call, which no swap of the port's takes.
            game::DrawMenu2DSprite(loaded, IntRect(dest), IntRect(source), &upper, &upper, &lower, &lower);
            return;
        }
        std::array<gfx::Vertex2D, 4> quad = Quad(dest, source, upper.r, upper.g, upper.b, upper.a);
        for (std::size_t corner : {std::size_t{2}, std::size_t{3}}) {
            quad[corner] = draw2d::Vertex(corner == 2 ? dest.Right() : dest.x, dest.Bottom(), 0.0f, corner == 2 ? source.Right() : source.x,
                                          source.Bottom(), lower.r, lower.g, lower.b, lower.a);
        }
        const u_long tex1 = (static_cast<u_long>(game::PortBilinear()) << 5) | 0x41;
        draw2d::DrawTextured(gfx::Primitive::Quads, quad, loaded->tex0, tex1, draw2d::SpriteState());
        draw2d::RestoreTestZbuf();
        return;
    }
    // The port's own and the packs' pictures: as DrawTexture draws them, the bottom corners in the bottom colour.
    std::array<gfx::Vertex2D, 4> quad = Quad(dest, source, upper.r, upper.g, upper.b, upper.a);
    for (std::size_t corner : {std::size_t{2}, std::size_t{3}}) {
        quad[corner] = draw2d::Vertex(corner == 2 ? dest.Right() : dest.x, dest.Bottom(), 0.0f, corner == 2 ? source.Right() : source.x,
                                      source.Bottom(), lower.r, lower.g, lower.b, lower.a);
    }
    if (!picture->pack.empty()) {
        if (picture->key == 0 && !picture->pending.levels.empty()) {
            picture->key = render::PortCreateTexture(picture->pending, render::PortTextureOwner::Other, nullptr);
            if (picture->key != 0) {
                picture->pending = {};
            }
        }
        if (picture->key == 0) {
            return;
        }
        const u_long tex0 = static_cast<u_long>(picture->key) | (1ull << 34);
        const u_long tex1 = (filter == TextureFilter::Linear ? 0x20ul : 0ul) | 0x41;
        draw2d::DrawTextured(gfx::Primitive::Quads, quad, tex0, tex1, draw2d::SpriteState());
        draw2d::RestoreTestZbuf();
        return;
    }
    if (picture->binding.texture == gfx::kNullTexture) {
        return;
    }
    gfx::TextureBinding binding = picture->binding;
    binding.filter = filter == TextureFilter::Linear ? gfx::Filter::Linear : gfx::Filter::Nearest;
    draw2d::DrawBound(gfx::Primitive::Quads, quad, binding, draw2d::SpriteState());
    draw2d::RestoreTestZbuf();
}

void RenderCanvas::PushClip(const Rect2 &rect) {
    const std::optional<Rect2> within = m_clips.empty() ? m_outer : std::optional(m_clips.back());
    m_clips.push_back(within ? within->Intersect(rect) : rect);
    ApplyClip();
}

void RenderCanvas::PopClip() {
    if (!m_clips.empty()) {
        m_clips.pop_back();
    }
    ApplyClip();
}

void RenderCanvas::ApplyClip() const {
    if (m_clips.empty() && !m_outer) {
        draw2d::SetClip(nullptr);
        return;
    }
    const Rect2            &clip = m_clips.empty() ? *m_outer : m_clips.back();
    const gfx::LogicalRect logical = {.x = clip.x, .y = clip.y, .w = std::max(0.0f, clip.w), .h = std::max(0.0f, clip.h)};
    draw2d::SetClip(&logical);
}

} // namespace dc::ui::node
