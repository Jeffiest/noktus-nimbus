#include "ui/node/render_canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

#include "menu_draw.hpp"
#include "rect.hpp"
#include "render/draw2d.hpp"
#include "snd.hpp"
#include "texture.hpp"

namespace dc::ui::node {

namespace {

namespace draw2d = render::draw2d;

/** A picture a TextureRef names: retail's by name, or the port's own by its binding. */
struct Picture {
    std::string         name; /**< Retail's picture's name; empty for one of the port's own. */
    gfx::TextureBinding binding;
};

std::vector<Picture> &Pictures() {
    static std::vector<Picture> pictures;
    return pictures;
}

const Picture *Find(const TextureRef &texture) {
    const std::vector<Picture> &pictures = Pictures();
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

TextureRef OwnPicture(const gfx::TextureBinding &binding, Vec2 size) {
    std::vector<Picture> &pictures = Pictures();
    auto found = std::ranges::find_if(pictures, [&](const Picture &picture) { return picture.name.empty() && picture.binding == binding; });
    if (found == pictures.end()) {
        pictures.push_back({.name = {}, .binding = binding});
        found = pictures.end() - 1;
    }
    return {.id = static_cast<std::uint64_t>(found - pictures.begin()) + 1, .size = size};
}

void ForgetOwnPicture(const gfx::TextureBinding &binding) {
    for (Picture &picture : Pictures()) {
        if (picture.name.empty() && picture.binding == binding) {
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
    const Picture *picture = Find(texture);
    if (picture == nullptr || dest.w <= 0.0f || dest.h <= 0.0f || color.a <= 0.0f) {
        return;
    }
    const u_char r = Gs(color.r);
    const u_char g = Gs(color.g);
    const u_char b = Gs(color.b);
    const u_char a = GsAlpha(color.a);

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
