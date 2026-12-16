#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

#include "ui/node/types.hpp"

/**
 * What the control tree draws through (docs/UI_FRAMEWORK.md, "Drawing"): textures, fills, clipping and text, each in logical pixels. The
 * tree never reaches the game's or the renderer's own calls; an implementation does (ui/node/render_canvas.hpp), and tests record into one of
 * their own.
 */
namespace dc::ui::node {

/**
 * A picture a canvas can draw: an implementation's handle and the picture's size in texels. Empty (id 0) where none is loaded, which draws
 * nothing.
 */
struct TextureRef {
    std::uint64_t id = 0;
    Vec2          size{};

    constexpr bool operator==(const TextureRef &) const = default;
    explicit constexpr operator bool() const { return id != 0; }
};

class Canvas;

/**
 * Which of retail's sprite calls a picture of the game's is drawn through: the menus' (untinted, or coloured when tinted), the menus'
 * coloured call whatever the colour, or the plain one.
 */
enum class SpriteCall : std::uint8_t { Menu, MenuColoured, Plain };

/**
 * Which of retail's turned sprites a turned picture is drawn as: the menus' (set2DSprite turned), the Georama editor's own (12.4 units), or
 * the town's event pictures' (turned the other way, coloured, sampled as the canvas's filter says).
 */
enum class TurnCall : std::uint8_t { Sprite, Editor, Event };

/** A picture turned about a point (in its rectangle, from the top left) by an angle in radians, through one of retail's turned sprites. */
struct Turn {
    Vec2     pivot{};
    float    angle = 0.0f;
    TurnCall call = TurnCall::Sprite;

    bool operator==(const Turn &) const = default;
};

/**
 * Which diagonal a shaded picture's two triangles meet along, which decides how its corners' colours blend across its middle: from bottom
 * left to top right (retail's shaded sprites, the menus'), or from top left to bottom right (some of a speech bubble's pieces).
 */
enum class Diagonal : std::uint8_t { Rising, Falling };

/** A colour at each corner of a picture. */
struct Corners {
    Color    top_left;
    Color    top_right;
    Color    bottom_left;
    Color    bottom_right;
    Diagonal diagonal = Diagonal::Rising;

    /** Shading from one colour along the top edge to another along the bottom. */
    static constexpr Corners Vertical(const Color &top, const Color &bottom) { return {top, top, bottom, bottom}; }
    /** Shading from one colour along the left edge to another along the right. */
    static constexpr Corners Horizontal(const Color &left, const Color &right) { return {left, right, left, right}; }

    constexpr Corners operator*(const Color &modulate) const {
        return {top_left * modulate, top_right * modulate, bottom_left * modulate, bottom_right * modulate, diagonal};
    }
    bool operator==(const Corners &) const = default;
};

/**
 * A corner of a quad drawn as laid out (Canvas::DrawQuads): where it is, where in the picture (as the picture's texture takes it: texels for
 * retail's pictures, the atlas's own coordinates for the port's), and its colour, a picture's (the GS's: 1 as painted).
 */
struct QuadVertex {
    Vec2  position;
    Vec2  uv;
    Color color;

    bool operator==(const QuadVertex &) const = default;
};

/** Where a line of text stands against the point it's drawn at: its left edge there, its middle, or its right edge. */
enum class HAlign : std::uint8_t { Left, Center, Right };

/** How pictures are sampled when drawn larger or smaller than their texels: the nearest texel (retail's menus) or blended. */
enum class TextureFilter : std::uint8_t { Nearest, Linear };

/**
 * How a line is lettered: its colour and the effects the game's labels draw (Godot's font colour, outline and shadow theme items, and the
 * game's own: a raised bevel, an engraving, the painted buttons' lettering, a halo). A font draws those it has and leaves the rest.
 */
struct Lettering {
    Color color = Color::Bytes(240, 238, 232); /**< The letters' colour (the game's white). */
    bool  shadow = true;                       /**< A drop shadow behind the letters. */
    float outline = 0.0f;                      /**< An outer stroke's width in logical pixels; 0 for none. */
    Color outline_color = Color::Bytes(16, 28, 68);
    bool  bevel = false; /**< A raised bevel under the letters. */
    Color bevel_color = Color::Bytes(108, 134, 192);
    bool  recessed = false; /**< Engraved into the surface, as the stone buttons' words are. */
    Color recess_dark = Color::Bytes(72, 34, 18);
    Color recess_light = Color::Bytes(250, 195, 155);
    bool  painted = false;       /**< Lettered as the painted buttons are: no outline, a soft brown shadow. */
    bool  see_through = false;   /**< Fading makes the letters see-through, as retail's sprites fade, instead of darker. */
    float halo = 0.0f;           /**< How far a soft dark halo reaches out from the letters; 0 for none. */
    float halo_strength = 0.5f;  /**< How dark the halo is next to the letters, 0 to 1. */
    float letter = 0.0f;         /**< Added to the gap between letters, in logical pixels. */
    float kern = 0.0f;           /**< The font's kerning, at this strength; 0 for none. */
    bool  ink_spacing = false;   /**< Letters spaced by their outlines rather than their pictures. */
    float xscale = 1.0f;         /**< Stretches the letters across. */
    float yscale = 1.0f;         /**< Stretches the letters up. */

    bool operator==(const Lettering &) const = default;
};

/** A line of text shaped by a font at a size and lettering, ready to measure and draw (Godot's TextLine). */
class TextLine {
public:
    virtual ~TextLine() = default;

    /** How wide it's drawn, in logical pixels. */
    virtual float Width() const = 0;

    /**
     * Draws it with its top at `at.y` and its left edge, middle or right edge at `at.x`, faded and tinted by `modulate` (multiplying its
     * lettering's colours), clipped as the canvas is.
     */
    virtual void Draw(Canvas &canvas, Vec2 at, HAlign align, const Color &modulate) const = 0;
};

/**
 * A typeface. Sizes are multiples of its own size (1 for the size the game draws it at). Text is UTF-8, and may hold the game's control
 * codes where the font is the game's.
 */
class Font {
public:
    virtual ~Font() = default;

    /** The line shaped at this size and lettering. */
    virtual std::unique_ptr<TextLine> Shape(std::string_view text, float size, const Lettering &lettering) const = 0;

    /** How far apart lines of it stand at this size, in logical pixels. */
    virtual float LineHeight(float size) const = 0;

    /**
     * Whether it lays out a text's own line breaks itself, as the game's text renderer does with its own spacing: a block of text that
     * isn't wrapped hands it the whole text as one line. The block's height then counts LineHeight a line, which may not be the font's
     * own spacing: such a text stands true only at the top of its rectangle.
     */
    virtual bool BreaksLines() const { return false; }
};

/**
 * A surface the tree draws on. A picture's colour multiplies its own: white (1) leaves it as painted, and channels up to 2 brighten it as
 * the GS's doubling does, which retail's art is drawn with. A fill's colour is the colour drawn. Alpha is opacity.
 */
class Canvas {
public:
    virtual ~Canvas() = default;

    /** How pictures drawn next are sampled; the tree sets it from each control's texture_filter. */
    TextureFilter filter = TextureFilter::Nearest;

    /** A rectangle filled with a colour. */
    virtual void DrawRect(const Rect2 &rect, const Color &color) = 0;

    /** A rectangle filled with a colour at each corner shading between them (retail's gradient bars, DrawMenuColorGradation). */
    virtual void DrawRectShaded(const Rect2 &rect, const Corners &colours) = 0;

    /**
     * A rectangle filled as retail's fill box fills it (MGFillBox, the allies page's gauges): in whole field rows, with the 3D state's
     * blending rather than the sprites'. A fill's colour is the colour drawn.
     */
    virtual void DrawRectBox(const Rect2 &rect, const Color &color) = 0;

    /** A region of a picture (`source`, in its texels) drawn into `dest`, stretched to fit it. */
    virtual void DrawTexture(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color) = 0;

    /**
     * As DrawTexture, through one of retail's sprite calls chosen rather than by the colour (as retail drew some of its menus' pictures):
     * the menus' coloured call even untinted, or the plain call, which no swap of the port's takes and which doesn't cut a source a row or
     * two taller than its rectangle to it.
     */
    virtual void DrawTextureAs(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color, SpriteCall call) = 0;

    /** One piece of a picture among many of it (DrawTiles). */
    struct Tile {
        Rect2 dest;
        Rect2 source;
        Color color;
    };

    /** Many pieces of one picture, each as DrawTextureAs draws it, in order: the picture is looked for once. */
    virtual void DrawTiles(const TextureRef &texture, std::span<const Tile> tiles, SpriteCall call) {
        for (const Tile &tile : tiles) {
            DrawTextureAs(texture, tile.dest, tile.source, tile.color, call);
        }
    }

    /**
     * As DrawTexture, a colour at each corner shading between them (retail's sprites drawn with a colour at each corner: the save boards
     * fading at the screen's edges, the item board's cells darkening across). Drawn as given even where the colours are alike, so a screen
     * that drew retail's shaded sprites draws as it did.
     */
    virtual void DrawTextureShaded(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Corners &colours) = 0;

    /**
     * As DrawTexture, turned about a point by retail's turned sprite (the clock's hand, the minimap's arrow): only retail's pictures turn,
     * through retail's own call with its quirks; any other is drawn unturned.
     */
    virtual void DrawTextureTurned(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color, const Turn &turn) = 0;

    /**
     * Quads laid out by whoever drew them (the message windows' letters, their outlines and symbols), four corners each (top left, top
     * right, bottom right, bottom left), drawn from one picture in one batch. Their colours aren't capped at opaque, as a batch of retail's
     * sprites takes them.
     */
    virtual void DrawQuads(const TextureRef &texture, std::span<const QuadVertex> vertices) = 0;

    /** Clips what's drawn after it to this rectangle (and to every clip already pushed) until PopClip. */
    virtual void PushClip(const Rect2 &rect) = 0;

    /** Ends the last PushClip. */
    virtual void PopClip() = 0;
};

} // namespace dc::ui::node
