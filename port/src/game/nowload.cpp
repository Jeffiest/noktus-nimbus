#include "common.h"
#include "dungeon.h"
#include "language.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <print>
#include <string>
#include <string_view>

#include "app/gameloop.hpp"
#include "app/presentation.hpp"
#include "data/data_read.hpp"
#include "dataread.hpp"
#include "editmapscript.hpp"
#include "localize/localize_texture.hpp"
#include "mainselect.hpp"
#include "mglib.hpp"
#include "nowload.hpp"
#include "platform/clock.hpp"
#include "platform/hitches.hpp"
#include "rect.hpp"
#include "render/gs_state.hpp"
#include "render/passes.hpp"
#include "render/renderer_calls.hpp"
#include "render/texture_registry.hpp"
#include "render/types.hpp"
#include "text/textwipe.hpp"
#include "texture.hpp"
#include "tim2.hpp"
#include "ui/area_card.hpp"

namespace dc::game {

using namespace dc::app;
using namespace dc::data;
using namespace dc::localize;
using namespace dc::render;
using namespace dc::text;
using namespace dc::ui;

int end_flag = 1;

CTexture nl_tex;
CTexture nl_tex2;

int   now_loding_flag;
int   nl_start_cnt;
float col_cnt;
float col_add;
int   logo_count;
int   map_title_no;
int   now_loding_off;
int   now_loading_vsync_end;

namespace {

// A 320000-byte archive plus the sector-rounded tail LoadFile2 writes.
constexpr std::size_t kArchiveBytes = 320000 + 2048;

int hold_count;

// The area card, in seconds (AreaCardAlpha): eased in, held, and eased out to be gone 5 seconds after it showed. Its opacity is taken at each
// display frame rather than stepped tick by tick. Once the area has loaded, the black behind it fades to the game.
constexpr double kCardIn = 1.25;
constexpr double kCardOut = 1.25;
constexpr double kCardTotal = 5.0;
constexpr double kBlackHold = 2.0; // the owner, 2026-11-15: the black held this long once the town has loaded, then faded over a second
constexpr double kBlackOut = 1.0;

// When the card starts to ease out: so as to be gone 5 seconds after it showed, but not before the black behind it starts to lift, so a town
// that loads late isn't left with its card fading on black.
double CardOutFrom(double loaded) {
    return std::max(kCardTotal - kCardOut, loaded + kBlackHold);
}

// The game's ticks the card has been showing for, and when the first was.
int                                                card_ticks = 0;
std::optional<std::chrono::steady_clock::time_point> card_since;
// Seconds after the card showed that the area had loaded, and whether the card is still drawn over the game's frames since.
double loaded_after = std::numeric_limits<double>::infinity();
bool   card_over_game = false;
// Drawn over the game, the card's black ground is clear: on the loading screen it was black on black.
bool card_black_clear = false;

double CardSeconds() {
    return card_since ? std::chrono::duration<double>(std::chrono::steady_clock::now() - *card_since).count() : 0.0;
}

} // namespace

u_char AreaCardAlpha(double seconds, double loaded) {
    const auto eased = [](double t) {
        t = std::clamp(t, 0.0, 1.0);
        return t * t * (3 - 2 * t);
    };
    const double out_from = CardOutFrom(loaded);
    double       opacity = 0.0;
    if (seconds < out_from) {
        opacity = eased(seconds / kCardIn);
    } else {
        opacity = std::min(eased(seconds / kCardIn), eased(1.0 - (seconds - out_from) / kCardOut));
    }
    return static_cast<u_char>(std::lround(opacity * 0x80));
}

namespace {

// Whether the area card is shown the smooth way: --fast-load keeps its few ticks.
bool SmoothCard() {
    return map_title_no != 0x321 && !GameFastLoad();
}

// A town's card stays up over the town once it's loaded. A dungeon's doesn't: its floor select draws the frame before as its backdrop, which
// would keep the card in it, so the card runs its time on the loading screen, as retail's did, only shorter.
bool CardOverGame() {
    return SmoothCard() && map_title_no >= 0 && map_title_no < DUNGEON_MAP_BASE;
}

// When the card may start to ease out: a dungeon's runs its five seconds whatever the load, a town's waits for the town (AreaCardAlpha).
double CardLoadedAfter() {
    return CardOverGame() ? loaded_after : 0.0;
}

// The sprite the last vertical sync would have sent; the idle hook draws it.
struct LoadingSprite {
    bool      visible = false;
    CTexture *texture = nullptr;
    CRect_i_  screen;
    CRect_i_  texel;
    u_char    alpha = 0;
};

LoadingSprite sprite;

// The area name card's file name without its extension (mt01...), which is what the localization's picture is called:
// the card is one texture called "maptitle" whatever the area.
std::string card_name;
// Original card texture for comparison with the runtime lettering.
unsigned painted_tbp = 0;
unsigned painted_cbp = 0;

u_char *Archive() {
    static std::unique_ptr<u_char[]> buffer(new u_char[kArchiveBytes + 64]);
    const auto                       address = reinterpret_cast<std::uintptr_t>(buffer.get());
    return buffer.get() + ((64 - address % 64) % 64);
}

void Show(CTexture *texture, const CRect_i_ &screen, const CRect_i_ &texel, u_char alpha) {
    sprite.visible = true;
    sprite.texture = texture;
    sprite.screen = screen;
    sprite.texel = texel;
    sprite.alpha = alpha;
}

// The card's pixels from the baked texture documents.
void LoadBaked(CTexture *texture, PortDecodedTexture &decoded) {
    DataReadSource source;
    if (!DataReadSourceRange(texture->image[0], 1, source)) {
        std::println(stderr, "nowload: {} has no validated source identity", std::string_view(texture->name));
        std::abort();
    }
    const std::optional<std::string> document = PortTextureDocumentFromSource(source);
    if (!document) {
        std::println(stderr, "nowload: {} has no baked document for {}", std::string_view(texture->name), source.path);
        std::abort();
    }

    std::string                 asset_name = texture->name;
    const std::filesystem::path source_path(source.path);
    std::string                 extension = source_path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    if (extension == ".tm2") {
        asset_name = source_path.stem().string();
    }

    const auto *clut = reinterpret_cast<const u_char *>(texture->clut);
    std::size_t clut_bytes = 0;
    if (texture->bpp == 0) {
        clut_bytes = 64;
    } else if (texture->bpp == 1) {
        clut_bytes = 1024;
    }
    const std::optional<unsigned> entry_index = PortTextureEntryIndexFromSource(source);
    std::string                   error;
    if (!PortLoadBakedTexture(*document, asset_name, 0, static_cast<unsigned>(texture->width),
                              static_cast<unsigned>(texture->height), 0, clut,
                              clut == nullptr ? 0 : clut_bytes, decoded, error, entry_index, texture->bpp)) {
        std::println(stderr, "nowload: baked texture {} from {} failed: {}", asset_name, source.path, error);
        std::abort();
    }
}

void Upload(CTexture *texture) {
    auto *tex0 = reinterpret_cast<sceGsTex0 *>(&texture->tex0);
    if (texture->image[0] == nullptr) {
        tex0->TBP0 = 0;
        tex0->bits.tcc = 1;
        tex0->CBP = 0;
        return;
    }

    PortDecodedTexture decoded;
    if (PortLegacyTexturePath()) {
        const u_char *levels[1] = {reinterpret_cast<const u_char *>(texture->image[0])};
        if (!PortDecodeTexture(texture->bpp, texture->width, texture->height, levels, 1,
                               reinterpret_cast<const u_char *>(texture->clut), 0, false, decoded)) {
            std::println(stderr, "nowload: {} cannot be decoded", std::string_view(texture->name));
            std::abort();
        }
    } else {
        LoadBaked(texture, decoded);
    }

    if (texture == &nl_tex && !card_name.empty()) {
        painted_tbp = painted_cbp = 0;
        PortDecodedTexture painted = decoded;
        if (!area_card::Prepare(card_name, decoded)) {
            LocalizeTexture(card_name.c_str(), decoded);
            painted.levels.clear();
        } else {
            LocalizeTexture(card_name.c_str(), painted);
        }
        if (!painted.levels.empty()) {
            painted_tbp = PortCreateTexture(painted, PortTextureOwner::Loading, &painted_cbp);
        }
    }
    unsigned       cbp = 0;
    const unsigned tbp = PortCreateTexture(decoded, PortTextureOwner::Loading, &cbp);
    tex0->TBP0 = tbp;
    tex0->bits.tcc = 1;
    tex0->CBP = cbp;
}

// set2DSprite's alpha form: a GS sprite in 12.4 coordinates, MODULATE with 0x80 grey and the fade
// in alpha, blended (Cs - Cd) * As + Cd over the cleared frame.
void DrawCardSprite(PortTextureRef ref, bool with_lettering) {
    // TEX1 MMAG is setbilinear's switch, which is on unless a mode turns it off.
    ref.binding.filter = render::Filter::Linear;
    // The picture's alpha is full over its black ground; taken as missing, black is clear (DrawState::texa_aem).
    ref.binding.ignore_alpha = ref.binding.ignore_alpha || card_black_clear;
    const CRect_i_ &screen = sprite.screen;
    const CRect_i_ &texel = sprite.texel;
    float           x0 = MGPortLogicalX((screen.x << 4) + 27648);
    float           x1 = MGPortLogicalX(((screen.x + screen.width) << 4) + 27647);
    float           y0 = MGPortLogicalY((screen.y << 3) + GS_Y_OFFSET);
    float           y1 = MGPortLogicalY(((screen.y + screen.height) << 3) + GS_Y_OFFSET);
    const auto      u0 = static_cast<float>(texel.x);
    const auto      u1 = static_cast<float>(texel.x + texel.width);
    const auto      v0 = static_cast<float>(texel.y);
    const auto      v1 = static_cast<float>(texel.y + texel.height);
    const auto      corner = [](float x, float y, float u, float v) {
        return render::Vertex2D{
            .x = x, .y = y, .z = 0.0f, .u = u, .v = v, .color = {0x80, 0x80, 0x80, sprite.alpha}
        };
    };
    render::Vertex2D  quad[4] = {corner(x0, y0, u0, v0), corner(x1, y0, u1, v0), corner(x1, y1, u1, v1),
                                 corner(x0, y1, u0, v1)};
    render::DrawState state;
    state.blend = true;
    state.alpha = render::GsBlend{.a = 0, .b = 1, .c = 0, .d = 1, .fix = 0};
    textwipe::Draw2D(render::Primitive::Quads, quad, ref.binding, state);
    if (with_lettering && sprite.texture == &nl_tex && texel.x == 0 && texel.y == 0 &&
        texel.width == static_cast<int>(sprite.texture->width) && texel.height == static_cast<int>(sprite.texture->height)) {
        area_card::Draw(x0, y0, x1, y1, static_cast<float>(sprite.alpha) / 128.0f);
    }
}

// The black the town comes out of, over the whole frame, drawn with its own state: at a frame's end, the game's registers hold whatever it
// drew last.
void DrawBlack(u_char alpha) {
    const float x0 = MGPortLogicalX(27648);
    const float x1 = MGPortLogicalX(27648 + (640 << 4));
    const float y0 = MGPortLogicalY(GS_Y_OFFSET);
    const float y1 = MGPortLogicalY(GS_Y_OFFSET + (480 << 3));
    const auto  corner = [&](float x, float y) {
        return render::Vertex2D{
            .x = x, .y = y, .z = 0.0f, .u = 0.0f, .v = 0.0f, .color = {0, 0, 0, alpha}
        };
    };
    render::Vertex2D  quad[4] = {corner(x0, y0), corner(x1, y0), corner(x1, y1), corner(x0, y1)};
    render::DrawState state;
    state.blend = true;
    state.alpha = render::GsBlend{.a = 0, .b = 1, .c = 0, .d = 1, .fix = 0};
    render::Draw2D(render::Primitive::Quads, quad, {}, state);
}

void DrawSprite() {
    PortTextureRef ref = PortTextureFromCTexture(sprite.texture);
    if (!ref.valid) {
        return;
    }
    const bool full_card = sprite.texture == &nl_tex && sprite.texel.x == 0 && sprite.texel.y == 0 &&
                           sprite.texel.width == static_cast<int>(sprite.texture->width) &&
                           sprite.texel.height == static_cast<int>(sprite.texture->height);
    if (textwipe::Active() && full_card && area_card::Prepared() && painted_tbp != 0 && PortKeyLive(painted_tbp)) {
        const PortTextureRef painted = PortTextureFromTex0(static_cast<u_long>(painted_tbp) | (static_cast<u_long>(painted_cbp) << 37), 0x20);
        textwipe::Both([&](bool runtime) { DrawCardSprite(runtime || !painted.valid ? ref : painted, runtime); });
        return;
    }
    DrawCardSprite(ref, true);
}

// Presents the loading screen from the clock pump: never inside a frame the game has open, since a
// mode's Init can be between MGBeginFrame and MGEndFrame when it waits.
void PresentLoadingFrame() {
    if (end_flag != 0 || render::InFrame()) {
        return;
    }
    textwipe::Update();
    if (render::BeginFrame()) {
        const std::uint8_t black[4] = {0, 0, 0, 0x80};
        render::Clear(true, black, true, 0.0f);
        if (sprite.visible) {
            if (SmoothCard() && card_since.has_value()) {
                sprite.alpha = AreaCardAlpha(CardSeconds(), CardLoadedAfter());
            }
            DrawSprite();
        }
        textwipe::DrawDivider();
        app::GameDrawFps();
    }
    render::EndFrame();
}

} // namespace

int check_now_loading() {
    // A town's card doesn't hold the game: it loads on, and starts with the card still up (HandOverLoadingCard).
    if (end_flag == 0 && CardOverGame()) {
        return 1;
    }
    if (end_flag == 0) {
        const platform::HitchLoadingWait waiting;
        ClockSyncV();
    }
    return end_flag;
}

void HandOverLoadingCard() {
    if (end_flag != 0 || !CardOverGame()) {
        return;
    }
    if (!card_since) {
        card_since = std::chrono::steady_clock::now();
    }
    loaded_after = CardSeconds();
    card_over_game = true;
    end_flag = 1;
    now_loading_vsync_end = 1;
    ClockSetIdleHook(nullptr);
}

void EndAreaCardOverGame() {
    card_over_game = false;
}

void DrawAreaCardOverGame() {
    if (!card_over_game) {
        return;
    }
    // A menu or Georama's editing taking the screen ends it at once: some of them draw the frame before as their backdrop, which would keep it.
    if (GameMode >= ED_MODE_GEORAMA && GameMode <= ED_MODE_MAP_JUMP && GameMode != ED_MODE_DOOR_OPEN) {
        card_over_game = false;
        return;
    }
    const double seconds = CardSeconds();
    const double black = 1.0 - std::clamp((seconds - loaded_after - kBlackHold) / kBlackOut, 0.0, 1.0);
    if (black <= 0.0 && seconds >= CardOutFrom(loaded_after) + kCardOut) {
        card_over_game = false;
        return;
    }
    if (black > 0.0) {
        render::PassScope pass(render::Pass::Fade);
        DrawBlack(static_cast<u_char>(std::lround(black * 0x80)));
    }
    // On top of everything the game drew, menus too (the dungeons' floor select comes up behind it).
    render::PassScope    pass(render::Pass::Menu);
    render::Layer2DScope layer(render::Layer2D::Ui);
    Show(&nl_tex, CRect_i_(0x80, 0xA0, 0x180, 0x80), CRect_i_(0, 0, 0x180, 0x80), AreaCardAlpha(seconds, loaded_after));
    card_black_clear = true;
    DrawSprite();
    card_black_clear = false;
}

void clear_now_loading_vsync_end() {
    now_loading_vsync_end = 0;
}

int check_now_loading_vsync_end() {
    return now_loading_vsync_end;
}

void wait_now_loading_vsync() {
    if (end_flag == 0) {
        clear_now_loading_vsync_end();

        do {
            const platform::HitchLoadingWait waiting;
            ClockSyncV();
        } while (check_now_loading_vsync_end() == 0 && ClockGetTickCallback() == VSyncCallBack_Load);
    }
}

void now_loading_off() {
    now_loding_off = 1;
}

void init_now_loading(int title_number) {
    end_flag = 1;

    if (now_loding_off != 0) {
        now_loding_off = 0;
        return;
    }

    card_over_game = false; // before its texture goes
    PortReleaseOwner(PortTextureOwner::Loading);
    painted_tbp = painted_cbp = 0;
    area_card::Clear();
    nl_tex.Initialize();
    nl_tex2.Initialize();
    sprite = LoadingSprite{};

    u_char *archive = Archive();
    int     archive_size = 0;
    now_loding_flag = 0;

    std::string image_directory = "img";
    if (LanguageCode > LANG_JAPANESE) {
        image_directory += "_" + std::to_string(LanguageCode);
    }

    std::string path;
    card_name.clear();

    if (title_number < 5) {
        path = image_directory + "/mt0" + std::to_string(title_number + 1) + ".tm2";
    } else if (title_number < 100) {
        path = image_directory + "/mt" + std::to_string(title_number) + ".tm2";
    } else {
        path = image_directory + "/mt" + std::to_string(title_number - 99) + ".tm2";
    }

    if (title_number == 0x321) {
        path = image_directory + "/title.img";

        if (LoadFile2(path.data(), archive, &archive_size, 0) == 0) {
            return;
        }

        char sce_logo[] = "SCElogo";
        char l5_logo[] = "L5logo";
        LoadTexture(sce_logo, archive, &nl_tex, 8000, 10000);
        LoadTexture(l5_logo, archive, &nl_tex2, 9500, 10100);
    } else {
        if (path.empty()) {
            return;
        }

        if (LoadFile2(path.data(), archive, &archive_size, 0) == 0) {
            return;
        }

        card_name = std::filesystem::path(path).stem().string();
        LoadTexture(reinterpret_cast<TM2_head *>(archive), &nl_tex, 8000, 9000);
    }

    map_title_no = title_number;
    nl_start_cnt = GameFastLoad() ? 1 : 20;
    col_cnt = 0.0f;
    col_add = GameFastLoad() ? 64.0f : 1.0f;
    hold_count = 0;
    logo_count = 0;
    card_ticks = 0;
    card_since.reset();
    loaded_after = std::numeric_limits<double>::infinity();
    end_flag = 0;
    now_loading_vsync_end = 1;
    MGInitVSyncCallBack(VSyncCallBack_Load);
    ClockSetTickCallback(VSyncCallBack_Load);
    ClockSetIdleHook(PresentLoadingFrame);
}

namespace {

// --fast-load, a test hook: the holds take two ticks.
int Hold(int ticks) {
    return GameFastLoad() ? 2 : ticks;
}

} // namespace

int VSyncCallBack_Load(int /*field*/) {
    if (end_flag) {
        now_loading_vsync_end = 1;
        return 0;
    }

    if (nl_start_cnt == 0) {
        sprite.visible = false;

        if (map_title_no == 0x321) {
            if (logo_count == 0) {
                if (nl_tex.width >= 640) {
                    Show(&nl_tex, CRect_i_(0, 0x10, 0x280, 0x1C0), CRect_i_(0, 0, 0x280, 0x1C0),
                         static_cast<u_char>(static_cast<int>(col_cnt)));
                } else {
                    Show(&nl_tex, CRect_i_(0x60, 0xC0, 0x1C0, 0x40), CRect_i_(0, 0, 0x1C0, 0x40),
                         static_cast<u_char>(static_cast<int>(col_cnt)));
                }
            }

            if (logo_count == 1) {
                Show(&nl_tex2, CRect_i_(0x100, 0xA0, 0x80, 0x80), CRect_i_(0, 0, 0x80, 0x80),
                     static_cast<u_char>(static_cast<int>(col_cnt)));
            }

            if (hold_count == 0) {
                col_cnt += col_add * 2.0f;
            }

            if (col_cnt > 128.0f) {
                hold_count = Hold(220);
                col_cnt = 128.0f;
                col_add *= -1.0f;
            }

            if (col_cnt < 0.0f) {
                hold_count = Hold(100);
                col_cnt = 0.0f;
                col_add *= -1.0f;

                if (logo_count == 1) {
                    end_flag = 1;
                }

                logo_count++;
            }

            hold_count = std::max(hold_count - 1, 0);
        } else if (SmoothCard()) {
            if (card_ticks++ == 0) {
                card_since = std::chrono::steady_clock::now();
            }
            // A town's: up until the game takes over (HandOverLoadingCard), however long the town takes to load. A dungeon's: its five seconds.
            Show(&nl_tex, CRect_i_(0x80, 0xA0, 0x180, 0x80), CRect_i_(0, 0, 0x180, 0x80), AreaCardAlpha(CardSeconds(), CardLoadedAfter()));
            if (!CardOverGame() && CardSeconds() >= kCardTotal) {
                end_flag = 1;
            }
        } else {
            Show(&nl_tex, CRect_i_(0x80, 0xA0, 0x180, 0x80), CRect_i_(0, 0, 0x180, 0x80),
                 static_cast<u_char>(static_cast<int>(col_cnt)));

            if (hold_count == 0) {
                col_cnt += col_add;
            }

            if (col_cnt > 128.0f) {
                hold_count = Hold(120);
                col_cnt = 128.0f;
                col_add *= -1.0f;
            }

            if (col_cnt < 0.0f) {
                end_flag = 1;
                col_cnt = 0.0f;
            }

            hold_count = std::max(hold_count - 1, 0);
        }
    }

    nl_start_cnt = std::max(nl_start_cnt - 1, 0);

    DBuffID = !DBuffID;
    now_loading_vsync_end = 1;

    if (end_flag) {
        ClockSetIdleHook(nullptr);
    }

    return 0;
}

void LoadTexture(char *name, u_char *archive, CTexture *texture, int /*image_address*/, int /*palette_address*/) {
    SetTextureInfo(texture, name, archive);
    Upload(texture);
}

void LoadTexture(TM2_head *image, CTexture *texture, int /*image_address*/, int /*palette_address*/) {
    char name[] = "maptitle";
    SetTextureInfo(texture, name, image);
    Upload(texture);
}

} // namespace dc::game
