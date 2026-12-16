#include "ui/node/render_canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>

#include "editloop.hpp"
#include "menu_draw.hpp"
#include "mglib.hpp"
#include "platform/datapacks.hpp"
#include "rect.hpp"
#include "render/draw2d.hpp"
#include "render/texture_registry.hpp"
#include "snd.hpp"
#include "texture.hpp"

namespace dc::ui::node {

namespace {

namespace draw2d = render::draw2d;

/** A picture a TextureRef names: retail's by name or by the texture the game holds it in, a pack's by its path, or the port's own by its binding. */
struct Picture {
    std::string                name; /**< Retail's picture's name; empty for a pack's or the port's own. */
    const game::CTexture      *game = nullptr; /**< A texture the game holds (GamePicture); null for any other. */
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
        return picture.name.empty() && picture.game == nullptr && picture.pack.empty() && picture.binding == binding;
    });
    if (found == pictures.end()) {
        pictures.push_back({.name = {}, .binding = binding});
        found = pictures.end() - 1;
    }
    return {.id = static_cast<std::uint64_t>(found - pictures.begin()) + 1, .size = size};
}

std::vector<QuadVertex> LaidQuadVertices(std::span<const gfx::Vertex2D> quads) {
    const float             rows = draw2d::RowScale();
    std::vector<QuadVertex> corners;
    corners.reserve(quads.size());
    for (const gfx::Vertex2D &corner : quads) {
        corners.push_back({.position = {corner.x, corner.y / rows},
                           .uv = {corner.u, corner.v},
                           .color = {static_cast<float>(corner.color[0]) / 128.0f, static_cast<float>(corner.color[1]) / 128.0f,
                                     static_cast<float>(corner.color[2]) / 128.0f, static_cast<float>(corner.color[3]) / 128.0f}});
    }
    return corners;
}

TextureRef GamePicture(const game::CTexture *texture) {
    if (texture == nullptr) {
        return {};
    }
    std::vector<Picture> &pictures = Pictures();
    auto found = std::ranges::find_if(pictures, [&](const Picture &picture) { return picture.game == texture; });
    if (found == pictures.end()) {
        pictures.push_back({.name = {}, .game = texture, .binding = {}});
        found = pictures.end() - 1;
    }
    return {.id = static_cast<std::uint64_t>(found - pictures.begin()) + 1,
            .size = {static_cast<float>(texture->width), static_cast<float>(texture->height)}};
}

void ForgetOwnPicture(const gfx::TextureBinding &binding) {
    for (Picture &picture : Pictures()) {
        if (picture.name.empty() && picture.game == nullptr && picture.pack.empty() && picture.binding == binding) {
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

void RenderCanvas::DrawRectShaded(const Rect2 &rect, const Corners &colours) {
    if (rect.w <= 0.0f || rect.h <= 0.0f) {
        return;
    }
    // As set2DSpriteC4 draws it: a strip, top left, top right, bottom left, bottom right; a fill's colour as drawn, its alpha the GS's,
    // past 0x80 where retail's tables give more.
    const auto vertex = [](float x, float y, const Color &colour) {
        const auto alpha = static_cast<u_char>(std::clamp(std::lround(colour.a * 128.0f), 0L, 255L));
        return draw2d::Vertex(x, y, 0.0f, 0.0f, 0.0f, Byte(colour.r), Byte(colour.g), Byte(colour.b), alpha);
    };
    std::array<gfx::Vertex2D, 4> strip = {
        vertex(rect.x, rect.y, colours.top_left),
        vertex(rect.Right(), rect.y, colours.top_right),
        vertex(rect.x, rect.Bottom(), colours.bottom_left),
        vertex(rect.Right(), rect.Bottom(), colours.bottom_right),
    };
    draw2d::DrawUntextured(gfx::Primitive::TriangleStrip, strip, draw2d::SpriteState());
    draw2d::RestoreTestZbuf();
}

void RenderCanvas::DrawRectBox(const Rect2 &rect, const Color &color) {
    // MGFillBox's rectangle is in sixteenths, its y and height in field rows (two of the logical frame's): a logical row is eight.
    if (!Whole(rect)) {
        DrawRect(rect, color);
        return;
    }
    if (rect.w <= 0.0f || rect.h <= 0.0f) {
        return;
    }
    const auto alpha = static_cast<u_char>(std::clamp(std::lround(color.a * 128.0f), 0L, 255L));
    game::MGFillBox(game::CRect_i_(static_cast<int>(rect.x) * 16, static_cast<int>(rect.y) * 8, static_cast<int>(rect.w) * 16,
                                   static_cast<int>(rect.h) * 8),
                    Byte(color.r), Byte(color.g), Byte(color.b), alpha);
}

void RenderCanvas::DrawTexture(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color) {
    DrawPicture(texture, dest, source, {color, color, color, color}, Call::Menu);
}

void RenderCanvas::DrawTextureAs(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color, SpriteCall call) {
    DrawPicture(texture, dest, source, {color, color, color, color},
                call == SpriteCall::Plain ? Call::Plain : call == SpriteCall::MenuColoured ? Call::MenuColoured : Call::Menu);
}

void RenderCanvas::DrawTiles(const TextureRef &texture, std::span<const Tile> tiles, SpriteCall call) {
    const Picture *picture = Find(texture);
    if (picture == nullptr) {
        return;
    }
    // Held for these alone: a piece of any other picture drawn meanwhile isn't taken for one.
    m_found = picture->name.empty() ? nullptr : FindMenuPicture(picture->name);
    m_found_for = texture.id;
    Canvas::DrawTiles(texture, tiles, call);
    m_found = nullptr;
}

void RenderCanvas::DrawTextureShaded(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Corners &colours) {
    DrawPicture(texture, dest, source, colours, Call::Corners);
}

void RenderCanvas::DrawTextureTurned(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color, const Turn &turn) {
    Picture *picture = Find(texture);
    if (picture == nullptr || (picture->name.empty() && picture->game == nullptr) || !Whole(dest) || !Whole(source)) {
        DrawTexture(texture, dest, source, color);
        return;
    }
    game::CTexture *loaded = picture->game != nullptr ? const_cast<game::CTexture *>(picture->game) : FindMenuPicture(picture->name);
    if (loaded == nullptr || color.a <= 0.0f) {
        return;
    }
    if (loaded->block >= 0) {
        game::MenuTextureReload(loaded->block);
    }
    const ScopedBilinear bilinear(filter);
    const auto           pivot_x = static_cast<int>(turn.pivot.x);
    const auto           pivot_y = static_cast<int>(turn.pivot.y);
    switch (turn.call) {
        case TurnCall::Sprite:
            // Retail's menus' turned sprite: as painted, opaque, whatever the colour.
            game::set2DSprite(game::GetVif1Packet(), loaded, IntRect(dest), IntRect(source), pivot_x, pivot_y, turn.angle);
            return;
        case TurnCall::Editor: {
            const auto alpha = static_cast<u_char>(std::clamp(std::lround(color.a * 128.0f), 0L, 255L));
            game::set2DSpriteRot(game::GetVif1Packet(), loaded, IntRect(dest), IntRect(source), pivot_x, pivot_y, turn.angle, alpha);
            return;
        }
        case TurnCall::Event: {
            const auto alpha = static_cast<u_char>(std::clamp(std::lround(color.a * 128.0f), 0L, 255L));
            game::set2DSpriteRot(game::GetVif1Packet(), loaded, IntRect(dest), IntRect(source), pivot_x, pivot_y, turn.angle, Gs(color.r), Gs(color.g),
                                 Gs(color.b), alpha);
            return;
        }
    }
}

void RenderCanvas::DrawPicture(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Corners &colours, Call call) {
    Picture *picture = Find(texture);
    if (picture == nullptr || dest.w <= 0.0f || dest.h <= 0.0f ||
        (colours.top_left.a <= 0.0f && colours.top_right.a <= 0.0f && colours.bottom_left.a <= 0.0f && colours.bottom_right.a <= 0.0f)) {
        return;
    }
    // Retail's sprites take their alpha as the GS does, past 0x80 where retail gives more (it draws them more opaque); the port's own and
    // the packs' pictures stop at opaque.
    const bool retail = !picture->name.empty() || picture->game != nullptr;
    const auto gs = [retail](const Color &colour) {
        const auto alpha = retail ? static_cast<u_char>(std::clamp(std::lround(colour.a * 128.0f), 0L, 255L)) : GsAlpha(colour.a);
        return game::spRGBA{.r = Gs(colour.r), .g = Gs(colour.g), .b = Gs(colour.b), .a = alpha};
    };
    game::spRGBA top_left = gs(colours.top_left);
    game::spRGBA top_right = gs(colours.top_right);
    game::spRGBA bottom_left = gs(colours.bottom_left);
    game::spRGBA bottom_right = gs(colours.bottom_right);
    // The quad as draw2d takes it: top left, top right, bottom right, bottom left.
    const auto quad = [&] {
        std::array<gfx::Vertex2D, 4> corners = Quad(dest, source, top_left.r, top_left.g, top_left.b, top_left.a);
        const auto                   set = [&](std::size_t corner, const game::spRGBA &colour) {
            corners[corner].color[0] = colour.r;
            corners[corner].color[1] = colour.g;
            corners[corner].color[2] = colour.b;
            corners[corner].color[3] = colour.a;
        };
        set(1, top_right);
        set(2, bottom_right);
        set(3, bottom_left);
        return corners;
    };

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
        const u_long                 tex0 = static_cast<u_long>(picture->key) | (1ull << 34);
        const u_long                 tex1 = (filter == TextureFilter::Linear ? 0x20ul : 0ul) | 0x41;
        std::array<gfx::Vertex2D, 4> corners = quad();
        draw2d::DrawTextured(gfx::Primitive::Quads, corners, tex0, tex1, draw2d::SpriteState());
        draw2d::RestoreTestZbuf();
        return;
    }
    if (picture->name.empty() && picture->game == nullptr) {
        if (picture->binding.texture == gfx::kNullTexture) {
            return;
        }
        gfx::TextureBinding binding = picture->binding;
        binding.filter = filter == TextureFilter::Linear ? gfx::Filter::Linear : gfx::Filter::Nearest;
        std::array<gfx::Vertex2D, 4> corners = quad();
        draw2d::DrawBound(gfx::Primitive::Quads, corners, binding, draw2d::SpriteState());
        draw2d::RestoreTestZbuf();
        return;
    }

    game::CTexture *loaded = texture.id == m_found_for ? m_found : nullptr;
    if (loaded == nullptr) {
        loaded = picture->game != nullptr ? const_cast<game::CTexture *>(picture->game) : FindMenuPicture(picture->name);
    }
    if (loaded == nullptr) {
        return;
    }
    if (loaded->block >= 0) {
        game::MenuTextureReload(loaded->block);
    }
    const ScopedBilinear bilinear(filter);
    if (Whole(dest) && Whole(source)) {
        switch (call) {
            case Call::Menu:
                // As the framework drew retail's pictures: as painted through the alpha-only call (Picture), tinted through the coloured
                // one; their swaps for retail's sprites differ.
                if (top_left.r == 0x80 && top_left.g == 0x80 && top_left.b == 0x80) {
                    game::DrawMenu2DSprite(loaded, IntRect(dest), IntRect(source), top_left.a);
                } else {
                    game::DrawMenu2DSprite(loaded, IntRect(dest), IntRect(source), top_left.r, top_left.g, top_left.b, top_left.a);
                }
                return;
            case Call::MenuColoured:
                game::DrawMenu2DSprite(loaded, IntRect(dest), IntRect(source), top_left.r, top_left.g, top_left.b, top_left.a);
                return;
            case Call::Plain:
                // Retail's plain sprite, which no swap of the port's takes and no row of the menus' call clamps.
                game::set2DSprite(game::GetVif1Packet(), loaded, IntRect(dest), IntRect(source), top_left.r, top_left.g, top_left.b, top_left.a);
                return;
            case Call::Corners:
                // As retail drew its shaded sprites: the corner-coloured call, which no swap of the port's takes; its strip's other order
                // where the triangles meet along the falling diagonal.
                if (colours.diagonal == Diagonal::Falling) {
                    game::set2DSprite(game::GetVif1Packet(), loaded, IntRect(dest), IntRect(source), &top_left, &top_right, &bottom_left, &bottom_right,
                                      0);
                } else {
                    game::DrawMenu2DSprite(loaded, IntRect(dest), IntRect(source), &top_left, &top_right, &bottom_left, &bottom_right);
                }
                return;
        }
    }
    std::array<gfx::Vertex2D, 4> corners = quad();
    const u_long                 tex1 = (static_cast<u_long>(game::PortBilinear()) << 5) | 0x41;
    draw2d::DrawTextured(gfx::Primitive::Quads, corners, loaded->tex0, tex1, draw2d::SpriteState());
    draw2d::RestoreTestZbuf();
}

void RenderCanvas::DrawQuads(const TextureRef &texture, std::span<const QuadVertex> vertices) {
    Picture *picture = Find(texture);
    if (picture == nullptr || vertices.size() < 4) {
        return;
    }
    std::vector<gfx::Vertex2D> quads;
    quads.reserve(vertices.size() - vertices.size() % 4);
    for (const QuadVertex &corner : vertices.first(vertices.size() - vertices.size() % 4)) {
        quads.push_back(draw2d::Vertex(corner.position.x, corner.position.y, 0.0f, corner.uv.x, corner.uv.y, Gs(corner.color.r), Gs(corner.color.g),
                                       Gs(corner.color.b), Gs(corner.color.a)));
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
        draw2d::DrawTextured(gfx::Primitive::Quads, quads, tex0, tex1, draw2d::SpriteState());
        draw2d::RestoreTestZbuf();
        return;
    }
    if (picture->name.empty() && picture->game == nullptr) {
        if (picture->binding.texture == gfx::kNullTexture) {
            return;
        }
        gfx::TextureBinding binding = picture->binding;
        binding.filter = filter == TextureFilter::Linear ? gfx::Filter::Linear : gfx::Filter::Nearest;
        draw2d::DrawBound(gfx::Primitive::Quads, quads, binding, draw2d::SpriteState());
        draw2d::RestoreTestZbuf();
        return;
    }
    game::CTexture *loaded = picture->game != nullptr ? const_cast<game::CTexture *>(picture->game) : FindMenuPicture(picture->name);
    if (loaded == nullptr) {
        return;
    }
    if (loaded->block >= 0) {
        game::MenuTextureReload(loaded->block);
    }
    const u_long tex1 = (filter == TextureFilter::Linear ? 0x20ul : 0ul) | 0x41;
    draw2d::DrawTextured(gfx::Primitive::Quads, quads, loaded->tex0, tex1, draw2d::SpriteState());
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
