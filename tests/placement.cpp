#include <array>
#include <cmath>
#include <cstdio>

#include "placement.hpp"

using namespace noktus;

namespace {

int g_failures = 0;

void Check(bool passed, const char *what, int line) {
    if (!passed) {
        std::printf("line %d: %s\n", line, what);
        g_failures++;
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }

std::array<Vertex2D, 4> Quad(float x0, float y0, float x1, float y1) {
    return {Vertex2D{.x = x0, .y = y0, .u = x0, .v = y0}, Vertex2D{.x = x1, .y = y0, .u = x1, .v = y0}, Vertex2D{.x = x1, .y = y1, .u = x1, .v = y1},
            Vertex2D{.x = x0, .y = y1, .u = x0, .v = y1}};
}

// A 16:9 window: the frame is 960 wide, with 160 pixels past it on each side, which is 106.67 of the frame's units.
constexpr float kPast = 160.0f / 1.5f;
constexpr FrameSize kFrame = {640.0f, 480.0f};
const Placement kScreen = ScreenPlacement(kFrame, 1280, 720);
const Placement kFrameImage = SurfacePlacement(kFrame, {.width = 640, .height = 480, .follows_window = true}, 1280, 720);
const Placement kShortFrame = SurfacePlacement(kFrame, {.width = 640, .height = 224, .follows_window = true}, 1280, 720);
const Placement kPlain = SurfacePlacement(kFrame, {.width = 320, .height = 240}, 1280, 720);
const Placement kTexture = {};

void Placements() {
    CHECK(Near(kScreen.scale_x, 1.5f) && Near(kScreen.offset_x, 160.0f) && Near(kScreen.offset_y, 0.0f));
    CHECK(kFrameImage.width == 1280 && kFrameImage.height == 720 && kFrameImage.extends_x && kFrameImage.extends_y);
    CHECK(kShortFrame.width == 1280 && kShortFrame.height == 336 && kShortFrame.extends_x && !kShortFrame.extends_y);
    CHECK(Near(kShortFrame.offset_y, 0.0f));
    CHECK(kPlain.width == 640 && kPlain.height == 480 && !kPlain.extends_x && Near(kPlain.offset_x, 0.0f));
    CHECK(Near(kPlain.scale_x, 2.0f));

    // Drawn at a whole multiple of the frame, even where the window's scale isn't one.
    const Placement small = SurfacePlacement(kFrame, {.width = 320, .height = 240}, 640, 480);
    CHECK(small.width == 320 && Near(small.scale_x, 1.0f));
    const Placement uneven = SurfacePlacement(kFrame, {.width = 33, .height = 7}, 1280, 720);
    CHECK(uneven.width == 66 && uneven.height == 14);

    // Whatever the logical width, an image that follows the window lays it over the whole 4:3 frame.
    const Placement narrow = SurfacePlacement(kFrame, {.width = 512, .height = 480, .follows_window = true}, 1280, 720);
    CHECK(Near(512.0f * narrow.scale_x, 960.0f) && Near(narrow.offset_x, 160.0f));

    const Placement scene = SurfacePlacement(kFrame, {.width = 7, .height = 9, .shares_scene_depth = true}, 1280, 720);
    CHECK(scene.logical_width == 640 && scene.width == 1280 && scene.extends_y);

    const Placement tall = ScreenPlacement(kFrame, 640, 720);
    CHECK(Near(tall.scale_x, 1.0f) && Near(tall.offset_y, 120.0f));

    // The frame's edge falls on a whole pixel, whatever the window.
    const Placement odd = ScreenPlacement(kFrame, 1280, 800);
    CHECK(Near(odd.offset_x, 106.0f));
}

// A read of depth takes in every pixel its area touches, kept inside the image.
// Nothing in here may be left assuming the one frame size the game happens to use.
void OtherFrames() {
    constexpr FrameSize wide = {800.0f, 400.0f};
    const Placement     screen = ScreenPlacement(wide, 1600, 1000);
    CHECK(screen.logical_width == 800 && screen.logical_height == 400);
    CHECK(screen.scale_x == 2.0f && screen.offset_x == 0.0f && screen.offset_y == 100.0f);
    const Placement interface = InterfacePlacement(screen, 0.5f);
    CHECK(interface.scale_x == 1.0f && interface.offset_x == 400.0f && interface.offset_y == 300.0f);
    const AnchorShift right = PlaceAnchor(screen, interface, {.x = 1});
    CHECK(right.x == 400.0f);
    const Placement surface = SurfacePlacement(wide, {.width = 800, .height = 400, .follows_window = true}, 1600, 1000);
    CHECK(surface.width == 1600 && surface.height == 1000 && surface.extends_y);
    const Placement short_surface = SurfacePlacement(wide, {.width = 800, .height = 300, .follows_window = true}, 1600, 1000);
    CHECK(!short_surface.extends_y);
}

void TouchedPixelsRoundOutward() {
    const PixelRect inside = TouchedPixels(kScreen, {100.2f, 100.2f, 8.0f, 16.0f}); // scale 1.5, 160 in
    CHECK(inside.left == 310 && inside.top == 150 && inside.right == 323 && inside.bottom == 175);
    const PixelRect past = TouchedPixels(kScreen, {-200.0f, 470.0f, 100.0f, 100.0f});
    CHECK(past.left == 0 && past.right == 10 && past.top == 705 && past.bottom == 720);
}

// A gradient reaching the frame's edge keeps its width: stretched to the window it would fade in the wrong place.
void WindowKeepsAGradientAndHoldsItsEdge() {
    auto quad = Quad(430, 0, 640, 480);
    quad[0].color.a = quad[3].color.a = 0.0f; // the left side, fading in
    quad[1].color.a = quad[2].color.a = 1.0f;
    const PlacedQuads placed = PlaceQuads(quad, Layer2D::Window, kScreen, &kFrameImage);
    CHECK(placed.count == 2);
    const auto &kept = placed.quads[0];
    CHECK(Near(kept[0].x, 430.0f) && Near(kept[1].x, 640.0f) && Near(kept[0].color.a, 0.0f) && Near(kept[1].color.a, 1.0f));
    const auto &past = placed.quads[1];
    CHECK(Near(past[0].x, 640.0f) && Near(past[1].x, 640.0f + kPast));
    CHECK(Near(past[0].color.a, 1.0f) && Near(past[1].color.a, 1.0f));
    CHECK(Near(past[0].u, 640.0f) && Near(past[1].u, 640.0f + kPast)); // and what it samples carries on

    // One colour all over has nothing to keep, so it stays a single rectangle.
    const auto flat = Quad(0, 0, 640, 480);
    CHECK(PlaceQuads(flat, Layer2D::Window, kScreen, nullptr).count == 1);
}

// An image of the frame drawn over the frame shows its own sides, not its 4:3 middle stretched by 4/3.
void WindowCarriesWhatItSamples() {
    auto quad = Quad(0, 0, 640, 480);
    PlaceQuad(quad, Layer2D::Window, kScreen, &kFrameImage);
    CHECK(Near(quad[0].x, -kPast) && Near(quad[1].x, 640.0f + kPast));
    CHECK(Near(quad[0].u, -kPast) && Near(quad[1].u, 640.0f + kPast));
    CHECK(Near(quad[0].v, 0.0f) && Near(quad[2].v, 480.0f));
}

void WindowMovesOnlyTheEdgesThatReachTheFrame() {
    auto tile = Quad(0, 100, 320, 200);
    PlaceQuad(tile, Layer2D::Window, kScreen, nullptr);
    CHECK(Near(tile[0].x, -kPast) && Near(tile[1].x, 320.0f));
    CHECK(Near(tile[0].y, 100.0f));

    auto inside = Quad(10, 10, 20, 20);
    PlaceQuad(inside, Layer2D::Window, kScreen, nullptr);
    CHECK(Near(inside[0].x, 10.0f) && Near(inside[1].x, 20.0f));
}

void WindowKeepsAPlainTextureInPlace() {
    auto quad = Quad(0, 0, 640, 100);
    PlaceQuad(quad, Layer2D::Window, kScreen, &kTexture);
    CHECK(Near(quad[0].x, 0.0f) && Near(quad[1].x, 640.0f));
}

void WindowFollowsOnlyTheAxesBothShare() {
    auto quad = Quad(0, 0, 640, 480);
    const Placement tall = ScreenPlacement(kFrame, 640, 720);
    PlaceQuad(quad, Layer2D::Window, tall, &kShortFrame);
    CHECK(Near(quad[0].y, 0.0f));
}

void CoverStretchesWithoutMovingWhatItSamples() {
    auto quad = Quad(0, 0, 640, 480);
    PlaceQuad(quad, Layer2D::Cover, kScreen, &kTexture);
    CHECK(Near(quad[0].x, -kPast) && Near(quad[1].x, 640.0f + kPast));
    CHECK(Near(quad[0].u, 0.0f) && Near(quad[1].u, 640.0f));
}

void TheFrameIsTheTargets() {
    // A surface's frame is its own logical size, not 640 by 480.
    const Placement narrow = SurfacePlacement(kFrame, {.width = 512, .height = 480, .follows_window = true}, 1280, 720);
    auto            quad = Quad(0, 0, 512, 480);
    PlaceQuad(quad, Layer2D::Window, narrow, nullptr);
    CHECK(Near(quad[0].x * narrow.scale_x + narrow.offset_x, 0.0f));
    CHECK(Near(quad[1].x * narrow.scale_x + narrow.offset_x, 1280.0f));
}

void Rectangles() {
    CHECK(IsRectangle(Quad(0, 0, 10, 10)));
    CHECK(!IsRectangle(Quad(0, 0, 0, 10)));
    auto repeated = Quad(0, 0, 10, 10);
    repeated[1] = repeated[0];
    CHECK(!IsRectangle(repeated));
}

void OtherShapesAreLeftAlone() {
    auto slanted = Quad(0, 0, 640, 480);
    slanted[1].y = 5.0f;
    const auto before = slanted;
    PlaceQuad(slanted, Layer2D::Window, kScreen, nullptr);
    CHECK(Near(slanted[0].x, before[0].x));

    auto flat = Quad(0, 10, 640, 10);
    PlaceQuad(flat, Layer2D::Window, kScreen, nullptr);
    CHECK(Near(flat[0].x, 0.0f));

    auto ui = Quad(0, 0, 640, 480);
    PlaceQuad(ui, Layer2D::Ui, kScreen, nullptr);
    CHECK(Near(ui[0].x, 0.0f));

    auto plain_target = Quad(0, 0, 320, 240);
    PlaceQuad(plain_target, Layer2D::Window, kPlain, nullptr);
    CHECK(Near(plain_target[0].x, 0.0f));
}

void Copies() {
    // Unscaled, and running past the destination: cut, not squeezed.
    const Placement small = SurfacePlacement(kFrame, {.width = 100, .height = 100}, 1280, 720);
    const Placement large = SurfacePlacement(kFrame, {.width = 200, .height = 200}, 1280, 720);
    const CopyPixels cut = PlaceCopy(large, {0, 0, 150, 150}, small, {50, 50, 150, 150});
    CHECK(cut.to.left == 100 && cut.to.right == 200 && cut.from.left == 0 && cut.from.right == 100);

    // Scaled, it fills the rectangle it's given.
    const CopyPixels scaled = PlaceCopy(large, {0, 0, 200, 200}, small, {0, 0, 100, 100});
    CHECK(scaled.from.right == 400 && scaled.to.right == 200);

    // Grabbing the frame into an image of it takes the sides too.
    const CopyPixels whole = PlaceCopy(kScreen, {0, 0, 640, 480}, kFrameImage, {0, 0, 640, 480});
    CHECK(whole.from.left == 0 && whole.from.right == 1280 && whole.to.left == 0 && whole.to.right == 1280);

    // Into an image without sides, only the frame.
    const CopyPixels frame = PlaceCopy(kScreen, {0, 0, 640, 480}, kPlain, {0, 0, 320, 240});
    CHECK(frame.from.left == 160 && frame.from.right == 1120 && frame.to.left == 0 && frame.to.right == 640);

    // Part of the frame stays that part.
    const CopyPixels part = PlaceCopy(kScreen, {100, 0, 200, 480}, kFrameImage, {100, 0, 200, 480});
    CHECK(part.from.left == 310 && part.from.right == 610);

    // A short image of the frame shares only the width.
    const CopyPixels rows = PlaceCopy(kScreen, {0, 0, 640, 480}, kShortFrame, {0, 0, 640, 224});
    CHECK(rows.to.left == 0 && rows.to.right == 1280 && rows.to.bottom == 336 && rows.from.right == 1280 && rows.from.bottom == 720);
}

void Lines() {
    const std::array<Vertex2D, 2> inside = {Vertex2D{.x = 0, .y = 10}, Vertex2D{.x = 640, .y = 10}};
    const PixelRect               kept = PlaceLines(kScreen, inside);
    CHECK(kept.left == 160 && kept.right == 1120);

    const std::array<Vertex2D, 2> past = {Vertex2D{.x = -10, .y = 10}, Vertex2D{.x = 640, .y = 10}};
    const PixelRect               free = PlaceLines(kScreen, past);
    CHECK(free.left == 0 && free.right == 1280);
}

void Clips() {
    // Every pixel touched: a clip's corners don't round to nearest.
    const PixelRect uneven = PlaceClip(kScreen, {1, 1, 1, 1});
    CHECK(uneven.left == 161 && uneven.right == 163 && uneven.top == 1 && uneven.bottom == 3);

    // Empty at the frame's edge stays empty, rather than opening the side.
    const PixelRect empty = PlaceClip(kScreen, {0, 100, 0, 100});
    CHECK(empty.left == 160 && empty.right == 160);

    const PixelRect whole = PlaceClip(kScreen, {0, 0, 640, 480});
    CHECK(whole.left == 0 && whole.right == 1280 && whole.top == 0 && whole.bottom == 720);

    const PixelRect part = PlaceClip(kScreen, {100, 100, 100, 100});
    CHECK(part.left == 310 && part.right == 460 && part.top == 150 && part.bottom == 300);

    const PixelRect kept = PlaceClip(kPlain, {-50, -50, 1000, 1000});
    CHECK(kept.left == 0 && kept.top == 0 && kept.right == 640 && kept.bottom == 480);
}

void Layouts() {
    // Letterboxed, nothing shows past the frame, and images of it stop following the window.
    const Placement box = ScreenPlacement(kFrame, 1280, 720, FrameFit::Letterbox);
    CHECK(!box.extends_x && !box.extends_y && Near(box.offset_x, 160.0f) && Near(box.scale_x, 1.5f));
    const Placement image = SurfacePlacement(kFrame, {.width = 640, .height = 480, .follows_window = true}, 1280, 720, FrameFit::Letterbox);
    CHECK(!image.extends_x && !image.extends_y);
    const Placement scene = SurfacePlacement(kFrame, {.width = 640, .height = 480, .shares_scene_depth = true}, 1280, 720, FrameFit::Letterbox);
    CHECK(!scene.extends_x && Near(scene.offset_x, 160.0f));

    // The interface scales about the frame's centre, which stays put.
    const Placement same = InterfacePlacement(kScreen, 1.0f);
    CHECK(Near(same.offset_x, kScreen.offset_x) && Near(same.scale_x, kScreen.scale_x));
    const Placement small = InterfacePlacement(kScreen, 0.5f);
    CHECK(Near(small.scale_x, 0.75f) && Near(small.offset_x, 400.0f) && Near(small.offset_y, 180.0f));
    CHECK(Near(320.0f * small.scale_x + small.offset_x, 640.0f) && Near(240.0f * small.scale_y + small.offset_y, 360.0f));

    // An anchored draw keeps its distance from the window's edge, at any interface size.
    const AnchorShift none = PlaceAnchor(kScreen, kScreen, {});
    CHECK(Near(none.x, 0.0f) && Near(none.y, 0.0f));
    const AnchorShift left = PlaceAnchor(kScreen, kScreen, {.x = -1});
    CHECK(Near(left.x, -160.0f) && Near(left.y, 0.0f));
    const AnchorShift right = PlaceAnchor(kScreen, kScreen, {.x = 1});
    CHECK(Near(right.x, 160.0f));
    const AnchorShift small_left = PlaceAnchor(kScreen, small, {.x = -1, .y = -1});
    CHECK(Near(small_left.x, -400.0f) && Near(small_left.y, -180.0f));
    const AnchorShift small_right = PlaceAnchor(kScreen, small, {.x = 1, .y = 1});
    CHECK(Near(small_right.x, 400.0f) && Near(small_right.y, 180.0f));

    // A layout made for a narrower area stays together on a wider window: 4:3 here, so it doesn't move at all.
    const AnchorShift held = PlaceAnchor(kScreen, kScreen, {.x = 1, .max_aspect = 4.0f / 3.0f});
    CHECK(Near(held.x, 0.0f));
    const AnchorShift wider = PlaceAnchor(kScreen, kScreen, {.x = 1, .max_aspect = 1.5f});
    CHECK(Near(wider.x, 60.0f));

    // In a letterbox the edges are the frame's.
    const AnchorShift boxed = PlaceAnchor(box, box, {.x = -1});
    CHECK(Near(boxed.x, 0.0f));
    const Placement   box_small = InterfacePlacement(box, 0.5f);
    const AnchorShift boxed_small = PlaceAnchor(box, box_small, {.x = 1});
    CHECK(Near(boxed_small.x, 240.0f));
}

} // namespace

int main() {
    Layouts();
    Placements();
    OtherFrames();
    TouchedPixelsRoundOutward();
    WindowKeepsAGradientAndHoldsItsEdge();
    WindowCarriesWhatItSamples();
    WindowMovesOnlyTheEdgesThatReachTheFrame();
    WindowKeepsAPlainTextureInPlace();
    WindowFollowsOnlyTheAxesBothShare();
    CoverStretchesWithoutMovingWhatItSamples();
    TheFrameIsTheTargets();
    Rectangles();
    OtherShapesAreLeftAlone();
    Copies();
    Lines();
    Clips();
    std::printf(g_failures == 0 ? "placement: all passed\n" : "placement: %d failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
