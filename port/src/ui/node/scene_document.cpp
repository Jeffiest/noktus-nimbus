// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include <nlohmann/json.hpp>

#include "ui/node/scene_document.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <utility>

#include "data/data_read.hpp"
#include "item/framework.hpp"
#include "localize/localize.hpp"
#include "platform/datapacks.hpp"
#include "platform/native_config.hpp"
#include "platform/paths.hpp"
#include "platform/vfs.hpp"
#include "quest/framework.hpp"
#include "ui/node/containers.hpp"
#include "ui/node/game_font.hpp"
#include "ui/node/render_canvas.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/widgets.hpp"

namespace dc::ui::node {

using namespace dc::platform;

struct SceneDocument {
    std::string id;
    std::string theme; /**< A ui_theme's ID; empty for the port's screens' theme. */
    nlohmann::json root;
    std::map<std::string, std::pair<std::string, std::string>, std::less<>> texts; /**< Name: its key and its English. */
    bool                     hud = false;
    bool                     hud_town = true;
    bool                     hud_dungeon = true;
    std::string              when_quest; /**< Shows only while this quest is at one of when_stages; empty: always. */
    std::vector<std::string> when_stages;
    bool                     journal = false;
    std::pair<std::string, std::string> journal_label; /**< The journal category's text: its key and its English. */
};

namespace {

using Json = nlohmann::json;

constexpr native_config::Kind kSceneKind{.name = "ui_scene"};
constexpr native_config::Kind kThemeKind{.name = "ui_theme"};
constexpr std::string_view    kScenes = "gameplay/ui/scenes/";
constexpr std::string_view    kThemes = "gameplay/ui/themes/";

std::map<std::string, std::shared_ptr<const SceneDocument>, std::less<>> g_scenes;
std::map<std::string, std::shared_ptr<const Theme>, std::less<>>         g_themes;
std::vector<std::shared_ptr<const SceneDocument>>                        g_huds;     /**< g_scenes' HUD scenes, kept as they're read. */
std::vector<std::shared_ptr<const SceneDocument>>                        g_journals; /**< g_scenes' journal pages. */

// A theme by its ID: "retail", the game's own menus' (the port's screens' is their letters over it), "retail_once", the same with each of its labels'
// texts laid out once for the run, as retail laid out a text it kept, or a ui_theme's; null for none.
std::shared_ptr<const Theme> ThemeCalled(std::string_view id) {
    if (id == "retail") {
        return RetailTheme();
    }
    if (id == "retail_once") {
        static const std::shared_ptr<const Theme> once = [] {
            auto made = std::make_shared<Theme>();
            made->SetFont("Label", "font", std::make_shared<LaidOnceFont>(std::make_shared<GameFont>()));
            made->fallback = RetailTheme();
            return made;
        }();
        return once;
    }
    const auto found = g_themes.find(id);
    return found != g_themes.end() ? found->second : nullptr;
}

void AddScene(std::shared_ptr<const SceneDocument> scene) {
    g_scenes.insert_or_assign(scene->id, std::move(scene));
    g_huds.clear();
    g_journals.clear();
    for (const std::shared_ptr<const SceneDocument> &each : std::views::values(g_scenes)) {
        if (each->hud) {
            g_huds.push_back(each);
        }
        if (each->journal) {
            g_journals.push_back(each);
        }
    }
}

[[noreturn]] void Fail(const std::string &where, std::string_view message) { throw std::runtime_error(std::format("{}: {}", where, message)); }

const Json &Member(const Json &object, std::string_view name, const std::string &where) {
    const auto found = object.find(name);
    if (found == object.end()) {
        Fail(where, std::format("no {}", name));
    }
    return *found;
}

const Json *Optional(const Json &object, std::string_view name) {
    const auto found = object.find(name);
    return found == object.end() ? nullptr : &*found;
}

std::string String(const Json &value, const std::string &where) {
    if (!value.is_string()) {
        Fail(where, "is not a string");
    }
    return value.get<std::string>();
}

float Number(const Json &value, const std::string &where) {
    if (!value.is_number()) {
        Fail(where, "is not a number");
    }
    return value.get<float>();
}

int Whole(const Json &value, const std::string &where) {
    const float number = Number(value, where);
    if (number != std::floor(number) || std::abs(number) > 16777216.0f) {
        Fail(where, "is not a whole number");
    }
    return static_cast<int>(number);
}

bool Bool(const Json &value, const std::string &where) {
    if (!value.is_boolean()) {
        Fail(where, "is not true or false");
    }
    return value.get<bool>();
}

template <std::size_t N>
std::array<float, N> Numbers(const Json &value, const std::string &where) {
    if (!value.is_array() || value.size() != N) {
        Fail(where, std::format("is not a list of {} numbers", N));
    }
    std::array<float, N> out{};
    for (std::size_t i = 0; i < N; i++) {
        out[i] = Number(value[i], std::format("{}[{}]", where, i));
    }
    return out;
}

Vec2 VecAt(const Json &value, const std::string &where) {
    const auto pair = Numbers<2>(value, where);
    return {pair[0], pair[1]};
}

Rect2 RectAt(const Json &value, const std::string &where) {
    const auto four = Numbers<4>(value, where);
    return {four[0], four[1], four[2], four[3]};
}

Margins MarginsAt(const Json &value, const std::string &where) {
    if (value.is_number()) {
        const float all = Number(value, where);
        return {all, all, all, all};
    }
    const auto four = Numbers<4>(value, where);
    return {four[0], four[1], four[2], four[3]};
}

// A colour: one of the game's text colours by name, or 0-255 channels, [r, g, b] or [r, g, b, a]; past 255, to 510, brightens a picture.
Color ColorAt(const Json &value, const std::string &where) {
    if (value.is_string()) {
        static constexpr std::array<std::pair<std::string_view, u32>, 6> kNamed = {{
            {"white", ColorWhite},
            {"gold", ColorGold},
            {"yellow", ColorYellow},
            {"blue", ColorBlue},
            {"green", ColorGreen},
            {"grey", ColorGrey},
        }};
        const std::string name = String(value, where);
        const auto        found = std::ranges::find(kNamed, name, &std::pair<std::string_view, u32>::first);
        if (found == kNamed.end()) {
            Fail(where, std::format("no colour is called {}", name));
        }
        return GameTextColor(found->second);
    }
    if (!value.is_array() || (value.size() != 3 && value.size() != 4)) {
        Fail(where, "is not a colour's name or [r, g, b] or [r, g, b, a] from 0 to 255");
    }
    std::array<float, 4> channels = {255.0f, 255.0f, 255.0f, 255.0f};
    for (std::size_t i = 0; i < value.size(); i++) {
        const float channel = Number(value[i], std::format("{}[{}]", where, i));
        if (channel < 0.0f || channel > (i < 3 ? 510.0f : 255.0f)) {
            Fail(where, i < 3 ? "has a channel outside 0 to 510" : "has an alpha outside 0 to 255");
        }
        channels[i] = channel;
    }
    return {channels[0] / 255.0f, channels[1] / 255.0f, channels[2] / 255.0f, channels[3] / 255.0f};
}

template <typename T>
T Named(const Json &value, const std::string &where, std::initializer_list<std::pair<std::string_view, T>> names) {
    const std::string name = String(value, where);
    for (const auto &[key, result] : names) {
        if (key == name) {
            return result;
        }
    }
    Fail(where, std::format("can't be {}", name));
}

// A retail picture by its name in the texture manager, "retail:gaiji", or a pack's by its path in the packs, PNG or KTX2.
TextureRef PictureAt(const Json &value, const std::string &where) {
    const std::string name = String(value, where);
    if (name.starts_with("retail:") && name.size() > 7) {
        return MenuPicture(std::string_view(name).substr(7));
    }
    const std::string folded = vfs::FoldKey(name);
    if (!folded.ends_with(".png") && !folded.ends_with(".ktx2")) {
        Fail(where, "is not a retail picture (\"retail:<name>\") or a pack's .png or .ktx2");
    }
    std::string      why;
    const TextureRef picture = PackPicture(name, why);
    if (!picture) {
        Fail(where, std::format("{} {}", name, why));
    }
    return picture;
}

std::shared_ptr<const Font> FontAt(const Json &value, const std::string &where) {
    const FontWeight weight = Named<FontWeight>(value, where,
                                                {{"thin", FontWeight::Thin},
                                                 {"normal", FontWeight::Normal},
                                                 {"bold", FontWeight::Bold},
                                                 {"status", FontWeight::Status},
                                                 {"title", FontWeight::Title}});
    return std::make_shared<GameFont>(weight, true);
}

std::shared_ptr<const StyleBox> StyleAt(const Json &value, const std::string &where) {
    if (!value.is_object() || value.size() < 1) {
        Fail(where, "is not a style (flat, retail_window, picture or empty)");
    }
    native_config::NoteUnknown(value, {"flat", "retail_window", "picture", "region", "patch", "tint", "empty", "margins"}, where + ".");
    if (std::ranges::count_if(std::array{"flat", "retail_window", "picture", "empty"}, [&](const char *kind) { return value.contains(kind); }) > 1) {
        Fail(where, "is more than one kind of style (flat, retail_window, picture or empty)");
    }
    const Json *margins = Optional(value, "margins");
    const auto  with_margins = [&](auto box) {
        if (margins != nullptr) {
            box->content_margins = MarginsAt(*margins, where + ".margins");
        }
        return box;
    };
    if (const Json *flat = Optional(value, "flat")) {
        auto box = std::make_shared<StyleBoxFlat>();
        native_config::NoteUnknown(*flat, {"background", "border_color", "border"}, where + ".flat.");
        if (const Json *background = Optional(*flat, "background")) {
            box->background = ColorAt(*background, where + ".flat.background");
        }
        if (const Json *border_color = Optional(*flat, "border_color")) {
            box->border_color = ColorAt(*border_color, where + ".flat.border_color");
        }
        if (const Json *border = Optional(*flat, "border")) {
            box->border = MarginsAt(*border, where + ".flat.border");
        }
        return with_margins(box);
    }
    if (const Json *window = Optional(value, "retail_window")) {
        const WindowPreset preset = Named<WindowPreset>(*window, where + ".retail_window",
                                                        {{"blue_stone", WindowPreset::BlueStone},
                                                         {"paper", WindowPreset::Paper},
                                                         {"dark", WindowPreset::DarkTranslucent},
                                                         {"recessed", WindowPreset::Recessed}});
        return with_margins(std::make_shared<RetailWindowBox>(preset));
    }
    if (const Json *picture = Optional(value, "picture")) {
        auto box = std::make_shared<StyleBoxTexture>();
        box->texture = PictureAt(*picture, where + ".picture");
        if (const Json *region = Optional(value, "region")) {
            box->region = RectAt(*region, where + ".region");
        }
        if (const Json *patch = Optional(value, "patch")) {
            box->patch = MarginsAt(*patch, where + ".patch");
        }
        if (const Json *tint = Optional(value, "tint")) {
            box->tint = ColorAt(*tint, where + ".tint");
        }
        return with_margins(box);
    }
    if (Optional(value, "empty") != nullptr) {
        return with_margins(std::make_shared<StyleBoxEmpty>());
    }
    Fail(where, "is not a style (flat, retail_window, picture or empty)");
}

// Looks under one theme type: colours, constants, font sizes, fonts, sounds and styles by name.
void ApplyLooks(Theme &theme, std::string_view type, const Json &looks, const std::string &where) {
    if (!looks.is_object()) {
        Fail(where, "is not an object of looks");
    }
    native_config::NoteUnknown(looks, {"colors", "constants", "font_sizes", "fonts", "sounds", "styles"}, where + ".");
    const auto each = [&](std::string_view group, const auto &apply) {
        if (const Json *entries = Optional(looks, group)) {
            if (!entries->is_object()) {
                Fail(std::format("{}.{}", where, group), "is not an object");
            }
            for (const auto &[name, value] : entries->items()) {
                apply(name, value, std::format("{}.{}.{}", where, group, name));
            }
        }
    };
    each("colors", [&](const std::string &name, const Json &value, const std::string &at) { theme.SetColor(type, name, ColorAt(value, at)); });
    each("constants", [&](const std::string &name, const Json &value, const std::string &at) { theme.SetConstant(type, name, Number(value, at)); });
    each("font_sizes", [&](const std::string &name, const Json &value, const std::string &at) { theme.SetFontSize(type, name, Number(value, at)); });
    each("fonts", [&](const std::string &name, const Json &value, const std::string &at) { theme.SetFont(type, name, FontAt(value, at)); });
    each("sounds", [&](const std::string &name, const Json &value, const std::string &at) { theme.SetSound(type, name, String(value, at)); });
    each("styles", [&](const std::string &name, const Json &value, const std::string &at) { theme.SetStyleBox(type, name, StyleAt(value, at)); });
}

// The actions a button or a list's row runs, in order.
SceneAction ActionsAt(const Json &value, const std::string &where) {
    std::vector<SceneAction> actions;
    const Json               list = value.is_array() ? value : Json::array({value});
    for (std::size_t i = 0; i < list.size(); i++) {
        const Json       &action = list[i];
        const std::string at = std::format("{}[{}]", where, i);
        if (action == "close") {
            actions.emplace_back([](SceneActions &host) { host.Close(); });
            continue;
        }
        if (!action.is_object() || action.size() != 1) {
            Fail(at, "is not an action (\"close\", open_scene, quest_stage, set_flag, clear_flag or play_sound)");
        }
        if (const Json *open = Optional(action, "open_scene")) {
            actions.emplace_back([id = String(*open, at + ".open_scene")](SceneActions &host) { host.OpenScene(id); });
        } else if (const Json *stage = Optional(action, "quest_stage")) {
            const std::string quest = String(Member(*stage, "quest", at + ".quest_stage"), at + ".quest_stage.quest");
            const std::string name = String(Member(*stage, "stage", at + ".quest_stage"), at + ".quest_stage.stage");
            actions.emplace_back([quest, name](SceneActions &host) { host.SetQuestStage(quest, name); });
        } else if (const Json *set = Optional(action, "set_flag"); set != nullptr || Optional(action, "clear_flag") != nullptr) {
            const bool  on = set != nullptr;
            const float flag = Number(on ? *set : action["clear_flag"], at);
            if (flag < 0.0f || flag >= 256.0f * 32.0f || flag != static_cast<float>(static_cast<int>(flag))) {
                Fail(at, "names no game flag (0 to 8191)");
            }
            actions.emplace_back([flag = static_cast<int>(flag), on](SceneActions &host) { host.SetGameFlag(flag, on); });
        } else if (const Json *sound = Optional(action, "play_sound")) {
            actions.emplace_back([name = String(*sound, at + ".play_sound")](SceneActions &host) { host.PlaySound(name); });
        } else {
            Fail(at, "is not an action (\"close\", open_scene, quest_stage, set_flag, clear_flag or play_sound)");
        }
    }
    return [actions = std::move(actions)](SceneActions &host) {
        for (const SceneAction &action : actions) {
            action(host);
        }
    };
}

using ArgFn = std::function<std::string()>;

// A value a text's %1... shows, read again each tick (quest stage, a quest's number, money, an item's count, a game number).
ArgFn ArgAt(const Json &arg, const std::string &where) {
    if (arg == "money") {
        return [] { return std::to_string(quest::Game() != nullptr ? quest::Game()->Money() : 0); };
    }
    if (!arg.is_object() || arg.size() != 1) {
        Fail(where, "is not a value (quest_stage, quest_var, money, item_count or game_number)");
    }
    if (const Json *stage = Optional(arg, "quest_stage")) {
        return [quest_id = String(*stage, where + ".quest_stage")] {
            const quest::Progress *progress = quest::FindProgress(quest_id);
            return progress != nullptr ? progress->stage : std::string();
        };
    }
    if (const Json *var = Optional(arg, "quest_var")) {
        const std::string quest_id = String(Member(*var, "quest", where + ".quest_var"), where + ".quest_var.quest");
        const std::string name = String(Member(*var, "var", where + ".quest_var"), where + ".quest_var.var");
        return [quest_id, name] {
            const quest::Progress *progress = quest::FindProgress(quest_id);
            if (progress == nullptr) {
                return std::string("0");
            }
            const auto found = progress->vars.find(name);
            return std::to_string(found != progress->vars.end() ? found->second : 0);
        };
    }
    if (const Json *item = Optional(arg, "item_count")) {
        const std::string id = String(*item, where + ".item_count");
        const item::Def  *def = item::Find(id);
        if (def == nullptr) {
            Fail(where + ".item_count", std::format("no item is called {}", id));
        }
        return [number = def->number] { return std::to_string(quest::Game() != nullptr ? quest::Game()->ItemCount(number) : 0); };
    }
    if (const Json *slot = Optional(arg, "game_number")) {
        const float number = Number(*slot, where + ".game_number");
        if (number < 0.0f || number > 31.0f) {
            Fail(where + ".game_number", "is not from 0 to 31");
        }
        return [slot_no = static_cast<int>(number)] { return std::to_string(quest::Game() != nullptr ? quest::Game()->GameNumber(slot_no) : 0); };
    }
    Fail(where, "is not a value (quest_stage, quest_var, money, item_count or game_number)");
}

// A text with its %1... filled from values.
std::string Fill(const std::string &text, const std::vector<ArgFn> &args) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); i++) {
        if (text[i] == '%' && i + 1 < text.size() && text[i + 1] >= '1' && text[i + 1] <= '9') {
            const auto index = static_cast<std::size_t>(text[i + 1] - '1');
            if (index < args.size()) {
                out += args[index]();
                i++;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

std::shared_ptr<const SceneDocument> RequireScene(std::string_view id);

// How deep parts may stand inside parts, so two that name each other are refused rather than built forever.
constexpr int kDeepestPart = 16;

struct Builder {
    const SceneDocument &scene;
    SceneActions        &actions;
    Control            **focus;
    SceneBinds          *binds = nullptr; /**< Where a `bind` is kept; none: binds are checked and dropped. */
    std::string          prefix;          /**< Before each value name a bind takes: a part's values name and a repeat's index. */
    int                  depth = 0;       /**< Parts this one stands inside. */

    std::string Text(const Json &value, const std::string &where) const {
        const std::string name = String(value, where);
        const auto        found = scene.texts.find(name);
        if (found == scene.texts.end()) {
            Fail(where, std::format("no text called {}", name));
        }
        return localize::LocalizeText(found->second.first, found->second.second);
    }

    // A control's text, its %1... kept to the node's args each tick (set is how the control takes a text).
    template <typename Set>
    void BindText(Control &control, const Json &node, const std::string &where, Set set) const {
        const Json *text = Optional(node, "text");
        if (text == nullptr) {
            return;
        }
        const std::string  shown = Text(*text, where + ".text");
        std::vector<ArgFn> args;
        if (const Json *list = Optional(node, "args")) {
            if (!list->is_array()) {
                Fail(where + ".args", "is not a list of values");
            }
            for (std::size_t i = 0; i < list->size(); i++) {
                args.push_back(ArgAt((*list)[i], std::format("{}.args[{}]", where, i)));
            }
        }
        if (args.empty()) {
            set(shown);
            return;
        }
        set(Fill(shown, args));
        control.process.Connect([shown, args = std::move(args), set] { set(Fill(shown, args)); });
    }

    // Connects a signal to the actions a document names for it; the host outlives the tree.
    void Connect(Signal<> &signal, const Json &value, const std::string &where) const {
        signal.Connect([run = ActionsAt(value, where), &host = actions] { run(host); });
    }

    static std::unique_ptr<Control> Make(const std::string &type, const std::string &where) {
        static const std::map<std::string, std::function<std::unique_ptr<Control>()>, std::less<>> kTypes = {
            {"control", [] { return std::make_unique<Control>(); }},
            {"panel", [] { return std::make_unique<Panel>(); }},
            {"color_rect", [] { return std::make_unique<ColorRect>(); }},
            {"label", [] { return std::make_unique<Label>(); }},
            {"texture_rect", [] { return std::make_unique<TextureRect>(); }},
            {"tile_map", [] { return std::make_unique<TileMap>(); }},
            {"nine_patch", [] { return std::make_unique<NinePatchRect>(); }},
            {"button", [] { return std::make_unique<Button>(); }},
            {"plate_button", [] { return std::make_unique<PlateButton>(); }},
            {"progress_bar", [] { return std::make_unique<ProgressBar>(); }},
            {"item_list", [] { return std::make_unique<ItemList>(); }},
            {"vbox", [] { return std::make_unique<VBoxContainer>(); }},
            {"hbox", [] { return std::make_unique<HBoxContainer>(); }},
            {"margin", [] { return std::make_unique<MarginContainer>(); }},
            {"center", [] { return std::make_unique<CenterContainer>(); }},
            {"panel_container", [] { return std::make_unique<PanelContainer>(); }},
            {"grid", [] { return std::make_unique<GridContainer>(); }},
            {"scroll", [] { return std::make_unique<ScrollContainer>(); }},
            {"stone_banner", [] { return std::make_unique<StoneBanner>(); }},
            {"caption_title", [] { return std::make_unique<CaptionTitle>(); }},
            {"divider", [] { return std::make_unique<RetailDivider>(); }},
            {"menu_hand", [] { return std::make_unique<MenuHand>(); }},
            {"sprite_number", [] { return std::make_unique<SpriteNumber>(); }},
            {"game_draw",
             [] {
                 auto step = std::make_unique<Control>();
                 step->mouse_filter = MouseFilter::Ignore;
                 return step;
             }},
        };
        const auto found = kTypes.find(type);
        if (found == kTypes.end()) {
            Fail(where + ".type", std::format("no control type is called {}", type));
        }
        return found->second();
    }

    void Place(Control &control, const Json &node, const std::string &where) const {
        if (const Json *preset = Optional(node, "preset")) {
            control.SetAnchorsPreset(Named<LayoutPreset>(*preset, where + ".preset",
                                                         {{"top_left", LayoutPreset::TopLeft},
                                                          {"top_right", LayoutPreset::TopRight},
                                                          {"bottom_left", LayoutPreset::BottomLeft},
                                                          {"bottom_right", LayoutPreset::BottomRight},
                                                          {"center_top", LayoutPreset::CenterTop},
                                                          {"center_bottom", LayoutPreset::CenterBottom},
                                                          {"center_left", LayoutPreset::CenterLeft},
                                                          {"center_right", LayoutPreset::CenterRight},
                                                          {"center", LayoutPreset::Center},
                                                          {"full_rect", LayoutPreset::FullRect},
                                                          {"top_wide", LayoutPreset::TopWide},
                                                          {"bottom_wide", LayoutPreset::BottomWide},
                                                          {"left_wide", LayoutPreset::LeftWide},
                                                          {"right_wide", LayoutPreset::RightWide}}));
            // A size at a point anchor stands about it as the anchor sits in the parent (left at 0, middle at 0.5, right at 1).
            const Vec2 size = Optional(node, "size") != nullptr ? VecAt(node["size"], where + ".size") : Vec2{};
            const auto axis = [](float low_anchor, float high_anchor, float extent, float &low, float &high) {
                if (low_anchor == high_anchor) {
                    low = -extent * low_anchor;
                    high = low + extent;
                } else {
                    low = 0.0f;
                    high = 0.0f;
                }
            };
            axis(control.anchors.left, control.anchors.right, size.x, control.offsets.left, control.offsets.right);
            axis(control.anchors.top, control.anchors.bottom, size.y, control.offsets.top, control.offsets.bottom);
            if (const Json *offset = Optional(node, "offset")) {
                const Vec2 by = VecAt(*offset, where + ".offset");
                control.offsets.left += by.x;
                control.offsets.right += by.x;
                control.offsets.top += by.y;
                control.offsets.bottom += by.y;
            }
        } else if (const Json *position = Optional(node, "position")) {
            control.SetPlace(VecAt(*position, where + ".position"),
                             Optional(node, "size") != nullptr ? VecAt(node["size"], where + ".size") : Vec2{});
        } else if (const Json *anchors = Optional(node, "anchors")) {
            const auto four = Numbers<4>(*anchors, where + ".anchors");
            control.anchors = {four[0], four[1], four[2], four[3]};
            if (const Json *offsets = Optional(node, "offsets")) {
                control.offsets = MarginsAt(*offsets, where + ".offsets");
            }
        }
        if (const Json *least = Optional(node, "min_size")) {
            control.custom_minimum_size = VecAt(*least, where + ".min_size");
        }
        if (const Json *flags = Optional(node, "size_flags")) {
            native_config::NoteUnknown(*flags, {"h", "v"}, where + ".size_flags.");
            const auto parse = [&](const char *axis) -> std::uint8_t {
                const Json *list = Optional(*flags, axis);
                if (list == nullptr) {
                    return kSizeFill;
                }
                std::uint8_t out = 0;
                for (std::size_t i = 0; i < list->size(); i++) {
                    out |= Named<std::uint8_t>((*list)[i], std::format("{}.size_flags.{}[{}]", where, axis, i),
                                               {{"fill", kSizeFill}, {"expand", kSizeExpand}, {"shrink_center", kSizeShrinkCenter},
                                                {"shrink_end", kSizeShrinkEnd}, {"shrink_begin", kSizeShrinkBegin}});
                }
                return out;
            };
            control.size_flags_horizontal = parse("h");
            control.size_flags_vertical = parse("v");
        }
        if (const Json *ratio = Optional(node, "stretch_ratio")) {
            control.stretch_ratio = Number(*ratio, where + ".stretch_ratio");
        }
        if (const Json *grow = Optional(node, "grow")) {
            native_config::NoteUnknown(*grow, {"h", "v"}, where + ".grow.");
            const auto direction = [&](const char *axis) {
                const Json *value = Optional(*grow, axis);
                return value == nullptr ? GrowDirection::Auto
                                        : Named<GrowDirection>(*value, std::format("{}.grow.{}", where, axis),
                                                               {{"begin", GrowDirection::Begin}, {"end", GrowDirection::End}, {"both", GrowDirection::Both}});
            };
            control.grow_horizontal = direction("h");
            control.grow_vertical = direction("v");
        }
    }

    // Whether the screen gives a control's property, and the document gives none of its own.
    static bool Bound(const Json &node, const char *property) {
        const Json *bind = Optional(node, "bind");
        return bind != nullptr && bind->is_object() && bind->contains(property) && Optional(node, property) == nullptr;
    }

    // The colours a piece shades between: [left, right], {"top": ..., "bottom": ...}, or its corners', [top left, top right, bottom left, bottom right].
    static Corners ShadeAt(const Json &value, const std::string &where) {
        if (value.is_object() && value.contains("corners")) {
            native_config::NoteUnknown(value, {"corners", "diagonal"}, where + ".");
            const Json &corners = value["corners"];
            if (!corners.is_array() || corners.size() != 4) {
                Fail(where + ".corners", "is not four corners' colours");
            }
            Corners shade = ShadeAt(corners, where + ".corners");
            if (const Json *diagonal = Optional(value, "diagonal")) {
                shade.diagonal = Named<Diagonal>(*diagonal, where + ".diagonal", {{"rising", Diagonal::Rising}, {"falling", Diagonal::Falling}});
            }
            return shade;
        }
        if (value.is_object()) {
            native_config::NoteUnknown(value, {"top", "bottom"}, where + ".");
            return Corners::Vertical(ColorAt(Member(value, "top", where), where + ".top"), ColorAt(Member(value, "bottom", where), where + ".bottom"));
        }
        if (value.is_array() && value.size() == 4) {
            return {.top_left = ColorAt(value[0], where + "[0]"), .top_right = ColorAt(value[1], where + "[1]"), .bottom_left = ColorAt(value[2], where + "[2]"),
                    .bottom_right = ColorAt(value[3], where + "[3]")};
        }
        if (!value.is_array() || value.size() != 2) {
            Fail(where, "is not two colours, [left, right] or a top and a bottom, nor four corners'");
        }
        return Corners::Horizontal(ColorAt(value[0], where + "[0]"), ColorAt(value[1], where + "[1]"));
    }

    // How bright retail's art is drawn, 1 as painted, as the GS takes it.
    static int BrightnessOf(double level) { return std::clamp(static_cast<int>(std::lround(level * 128.0)), 0, 255); }

    static SpriteCall CallAt(const Json &value, const std::string &where) {
        return Named<SpriteCall>(value, where, {{"menu", SpriteCall::Menu}, {"menu_coloured", SpriteCall::MenuColoured}, {"plain", SpriteCall::Plain}});
    }

    // How a picture is turned: about a point from its top left, by an angle in radians, through one of retail's turned sprites.
    static Turn TurnAt(const Json &value, const std::string &where) {
        if (!value.is_object()) {
            Fail(where, "is not an object (pivot, angle, call)");
        }
        native_config::NoteUnknown(value, {"pivot", "angle", "call"}, where + ".");
        Turn turn{.pivot = VecAt(Member(value, "pivot", where), where + ".pivot")};
        if (const Json *angle = Optional(value, "angle")) {
            turn.angle = Number(*angle, where + ".angle");
        }
        if (const Json *call = Optional(value, "call")) {
            turn.call = Named<TurnCall>(*call, where + ".call", {{"menu", TurnCall::Sprite}, {"georama", TurnCall::Editor}, {"event", TurnCall::Event}});
        }
        return turn;
    }

    HAlign AlignAt(const Json &value, const std::string &where) const {
        return Named<HAlign>(value, where, {{"left", HAlign::Left}, {"center", HAlign::Center}, {"right", HAlign::Right}});
    }

    void Properties(Control &control, const std::string &type, const Json &node, const std::string &where) const {
        if (auto *label = dynamic_cast<Label *>(&control)) {
            BindText(control, node, where, [label](std::string text) { label->SetText(std::move(text)); });
            if (const Json *align = Optional(node, "align")) {
                label->horizontal_alignment = AlignAt(*align, where + ".align");
            }
            if (const Json *valign = Optional(node, "valign")) {
                label->vertical_alignment =
                    Named<VAlign>(*valign, where + ".valign", {{"top", VAlign::Top}, {"center", VAlign::Center}, {"bottom", VAlign::Bottom}});
            }
            if (const Json *wrap = Optional(node, "autowrap")) {
                label->autowrap = Bool(*wrap, where + ".autowrap");
            }
            if (const Json *spacing = Optional(node, "line_spacing")) {
                label->line_spacing = Number(*spacing, where + ".line_spacing");
            }
        } else if (auto *picture = dynamic_cast<TextureRect *>(&control)) {
            if (!Bound(node, "picture")) {
                picture->texture = PictureAt(Member(node, "picture", where), where + ".picture");
            }
            if (const Json *step = Optional(node, "frame_step")) {
                picture->frame_step = VecAt(*step, where + ".frame_step");
            }
            if (const Json *frame = Optional(node, "frame")) {
                picture->frame = Whole(*frame, where + ".frame");
            }
            if (const Json *drawn = Optional(node, "rows")) {
                picture->rows = VecAt(*drawn, where + ".rows");
            }
            if (const Json *region = Optional(node, "region")) {
                picture->region = RectAt(*region, where + ".region");
            }
            if (const Json *stretch = Optional(node, "stretch")) {
                picture->stretch_mode = Named<StretchMode>(*stretch, where + ".stretch",
                                                           {{"scale", StretchMode::Scale},
                                                            {"keep", StretchMode::Keep},
                                                            {"keep_centered", StretchMode::KeepCentered},
                                                            {"keep_aspect_centered", StretchMode::KeepAspectCentered},
                                                            {"tile", StretchMode::Tile}});
                if (picture->stretch_mode == StretchMode::Tile) {
                    const Rect2 &tile = picture->region;
                    if (Optional(node, "region") != nullptr && (tile.w < TextureRect::kSmallestTile || tile.h < TextureRect::kSmallestTile)) {
                        Fail(where + ".stretch", "tiles a region less than 4 texels across or down");
                    }
                    for (const char *other : {"rows", "shade", "turn", "flip"}) {
                        if (Optional(node, other) != nullptr) {
                            Fail(where + ".stretch", std::format("tiles the picture, which {} isn't for", other));
                        }
                    }
                }
            }
            if (const Json *expand = Optional(node, "expand")) {
                picture->expand = Bool(*expand, where + ".expand");
            }
            if (const Json *shade = Optional(node, "shade")) {
                if (Optional(node, "call") != nullptr) {
                    Fail(where + ".shade", "is drawn through a call of its own, not the one named");
                }
                picture->shade = ShadeAt(*shade, where + ".shade");
            }
            if (const Json *call = Optional(node, "call")) {
                picture->sprite_call = CallAt(*call, where + ".call");
            }
            if (const Json *flip = Optional(node, "flip")) {
                if (!flip->is_array()) {
                    Fail(where + ".flip", "is not a list of h and v");
                }
                for (std::size_t i = 0; i < flip->size(); i++) {
                    const bool h = Named<bool>((*flip)[i], std::format("{}.flip[{}]", where, i), {{"h", true}, {"v", false}});
                    (h ? picture->flip_h : picture->flip_v) = true;
                }
            }
            if (const Json *turn = Optional(node, "turn")) {
                for (const char *other : {"shade", "call"}) {
                    if (Optional(node, other) != nullptr) {
                        Fail(where + ".turn", std::format("is drawn in place of the {} given too", other));
                    }
                }
                picture->turn = TurnAt(*turn, where + ".turn");
            }
        } else if (auto *map = dynamic_cast<TileMap *>(&control)) {
            map->texture = PictureAt(Member(node, "picture", where), where + ".picture");
            map->region = RectAt(Member(node, "region", where), where + ".region");
            map->cell = Optional(node, "cell") != nullptr ? VecAt(node["cell"], where + ".cell") : Vec2{map->region.w, map->region.h};
            if (const Json *across = Optional(node, "sheet_columns")) {
                map->sheet_columns = Whole(*across, where + ".sheet_columns");
                if (map->sheet_columns < 1) {
                    Fail(where + ".sheet_columns", "is not a whole number from 1");
                }
            }
            if (const Json *call = Optional(node, "call")) {
                map->sprite_call = CallAt(*call, where + ".call");
            }
        } else if (auto *digits = dynamic_cast<SpriteNumber *>(&control)) {
            if (!Bound(node, "picture")) {
                digits->picture = PictureAt(Member(node, "picture", where), where + ".picture");
            }
            digits->digits = RectAt(Member(node, "digits", where), where + ".digits");
            if (const Json *step = Optional(node, "frame_step")) {
                digits->frame_step = VecAt(*step, where + ".frame_step");
            }
            if (const Json *frame = Optional(node, "frame")) {
                digits->frame = Whole(*frame, where + ".frame");
            }
            if (const Json *overlap = Optional(node, "overlap")) {
                digits->overlap = Whole(*overlap, where + ".overlap");
            }
            if (const Json *drawn = Optional(node, "rows")) {
                const auto rows = Numbers<2>(*drawn, where + ".rows");
                digits->clip_top = rows[0];
                digits->clip_bottom = rows[1];
            }
            if (const Json *call = Optional(node, "call")) {
                digits->sprite_call = CallAt(*call, where + ".call");
            }
            if (const Json *number = Optional(node, "number")) {
                digits->number = Whole(*number, where + ".number");
            }
        } else if (auto *patch = dynamic_cast<NinePatchRect *>(&control)) {
            patch->texture = PictureAt(Member(node, "picture", where), where + ".picture");
            if (const Json *region = Optional(node, "region")) {
                patch->region = RectAt(*region, where + ".region");
            }
            if (const Json *margins = Optional(node, "patch")) {
                patch->patch = MarginsAt(*margins, where + ".patch");
            }
            if (const Json *center = Optional(node, "draw_center")) {
                patch->draw_center = Bool(*center, where + ".draw_center");
            }
        } else if (auto *fill = dynamic_cast<ColorRect *>(&control)) {
            if (const Json *color = Optional(node, "color")) {
                fill->color = ColorAt(*color, where + ".color");
            }
            if (const Json *box = Optional(node, "box")) {
                fill->box = Bool(*box, where + ".box");
            }
            if (const Json *shade = Optional(node, "shade")) {
                for (const char *other : {"color", "box"}) {
                    if (Optional(node, other) != nullptr) {
                        Fail(where + ".shade", std::format("is drawn in place of the {} given too", other));
                    }
                }
                if (shade->is_object() && shade->contains("diagonal")) {
                    Fail(where + ".shade.diagonal", "is a picture's shade's: a fill has no triangles to choose");
                }
                fill->shade = ShadeAt(*shade, where + ".shade");
            }
        } else if (auto *title = dynamic_cast<CaptionTitle *>(&control)) {
            BindText(control, node, where, [title](std::string text) { title->text = std::move(text); });
            title->painted = PictureAt(Member(node, "picture", where), where + ".picture");
            title->painted_region = RectAt(Member(node, "region", where), where + ".region");
            const auto letters = Numbers<4>(Member(node, "letters", where), where + ".letters");
            title->left = letters[0];
            title->top = letters[1];
            title->right = letters[2];
            title->bottom = letters[3];
            if (const Json *space = Optional(node, "space")) {
                title->space = Number(*space, where + ".space");
            }
        } else if (auto *button = dynamic_cast<Button *>(&control)) {
            BindText(control, node, where, [button](std::string text) { button->SetText(std::move(text)); });
            if (const Json *align = Optional(node, "align")) {
                button->alignment = AlignAt(*align, where + ".align");
            }
        } else if (auto *plate = dynamic_cast<PlateButton *>(&control)) {
            BindText(control, node, where, [plate](std::string text) { plate->text = std::move(text); });
            if (const Json *preset = Optional(node, "plate")) {
                plate->style.preset = Named<ButtonPreset>(*preset, where + ".plate",
                                                          {{"terracotta", ButtonPreset::Terracotta},
                                                           {"amber_gold", ButtonPreset::AmberGold},
                                                           {"stone_green", ButtonPreset::StoneGreen},
                                                           {"slate_blue", ButtonPreset::SlateBlue}});
            }
            // Lettered as the menus' narrow painted plates are.
            if (const Json *thin = Optional(node, "thin"); thin != nullptr && Bool(*thin, where + ".thin")) {
                plate->style = ButtonStyle::Thin(plate->style.preset);
            }
            if (const Json *brightness = Optional(node, "brightness")) {
                plate->style.brightness = BrightnessOf(Number(*brightness, where + ".brightness"));
            }
            if (const Json *lit = Optional(node, "lit")) {
                plate->lit = Bool(*lit, where + ".lit");
            }
        } else if (auto *bar = dynamic_cast<ProgressBar *>(&control)) {
            if (const Json *least = Optional(node, "min")) {
                bar->min_value = Number(*least, where + ".min");
            }
            if (const Json *most = Optional(node, "max")) {
                bar->max_value = Number(*most, where + ".max");
            }
            if (const Json *value = Optional(node, "value")) {
                bar->value = Number(*value, where + ".value");
            }
            if (const Json *vertical = Optional(node, "vertical")) {
                bar->vertical = Bool(*vertical, where + ".vertical");
            }
        } else if (auto *list = dynamic_cast<ItemList *>(&control)) {
            std::vector<SceneAction> picks;
            if (const Json *items = Optional(node, "items")) {
                if (!items->is_array()) {
                    Fail(where + ".items", "is not a list");
                }
                for (std::size_t i = 0; i < items->size(); i++) {
                    const Json       &item = (*items)[i];
                    const std::string at = std::format("{}.items[{}]", where, i);
                    native_config::NoteUnknown(item, {"text", "disabled", "on_activated"}, at + ".");
                    const int index = list->AddItem(Text(Member(item, "text", at), at + ".text"));
                    if (const Json *disabled = Optional(item, "disabled")) {
                        list->GetItem(static_cast<std::size_t>(index)).disabled = Bool(*disabled, at + ".disabled");
                    }
                    picks.push_back(Optional(item, "on_activated") != nullptr ? ActionsAt(item["on_activated"], at + ".on_activated")
                                                                               : SceneAction{});
                }
            }
            if (Optional(node, "select") != nullptr) {
                const float select = Number(node["select"], where + ".select");
                if (select < 0.0f || select >= static_cast<float>(list->ItemCount())) {
                    Fail(where + ".select", "is not one of the list's items");
                }
                list->Select(static_cast<int>(select));
            }
            list->item_activated.Connect([picks = std::move(picks), &host = actions](int index) {
                if (index >= 0 && static_cast<std::size_t>(index) < picks.size() && picks[static_cast<std::size_t>(index)]) {
                    picks[static_cast<std::size_t>(index)](host);
                }
            });
        } else if (auto *box = dynamic_cast<BoxContainer *>(&control)) {
            if (const Json *align = Optional(node, "align")) {
                box->alignment = Named<BoxAlignment>(*align, where + ".align",
                                                     {{"begin", BoxAlignment::Begin}, {"center", BoxAlignment::Center}, {"end", BoxAlignment::End}});
            }
        } else if (auto *grid = dynamic_cast<GridContainer *>(&control)) {
            if (const Json *columns = Optional(node, "columns")) {
                const float count = Number(*columns, where + ".columns");
                if (count < 1.0f || count > 64.0f) {
                    Fail(where + ".columns", "is not from 1 to 64");
                }
                grid->columns = static_cast<int>(count);
            }
        } else if (auto *scroll = dynamic_cast<ScrollContainer *>(&control)) {
            if (const Json *follow = Optional(node, "follow_focus")) {
                scroll->follow_focus = Bool(*follow, where + ".follow_focus");
            }
        } else if (auto *banner = dynamic_cast<StoneBanner *>(&control)) {
            BindText(control, node, where, [banner](std::string text) { banner->title = std::move(text); });
            if (const Json *brightness = Optional(node, "brightness")) {
                banner->brightness = BrightnessOf(Number(*brightness, where + ".brightness"));
            }
            if (const Json *color = Optional(node, "title_color")) {
                banner->title_style.color = Named<u32>(*color, where + ".title_color",
                                                       {{"white", ColorWhite},
                                                        {"gold", ColorGold},
                                                        {"yellow", ColorYellow},
                                                        {"blue", ColorBlue},
                                                        {"green", ColorGreen},
                                                        {"grey", ColorGrey}});
            }
            if (const Json *scale = Optional(node, "title_scale")) {
                banner->title_style.scale = Number(*scale, where + ".title_scale");
            }
        } else if (auto *divider = dynamic_cast<RetailDivider *>(&control)) {
            if (const Json *vertical = Optional(node, "vertical")) {
                divider->vertical = Bool(*vertical, where + ".vertical");
            }
        } else if (auto *hand = dynamic_cast<MenuHand *>(&control)) {
            if (const Json *offset = Optional(node, "hand_offset")) {
                hand->offset = VecAt(*offset, where + ".hand_offset");
            }
        }
        if (auto *pressable = dynamic_cast<BaseButton *>(&control)) {
            if (const Json *disabled = Optional(node, "disabled")) {
                pressable->disabled = Bool(*disabled, where + ".disabled");
            }
            if (const Json *pressed = Optional(node, "on_pressed")) {
                Connect(pressable->pressed, *pressed, where + ".on_pressed");
            }
        }
        (void)type;
    }

    // Another scene placed here (a part: the money board, a help window), its values under this one's `values` name.
    std::unique_ptr<Control> Part(const Json &node, const std::string &where) const {
        const std::string id = String(Member(node, "scene", where), where + ".scene");
        if (depth >= kDeepestPart) {
            Fail(where + ".scene", std::format("{} stands inside {} parts: do two parts name each other?", id, kDeepestPart));
        }
        const std::shared_ptr<const SceneDocument> part = RequireScene(id);
        if (part == nullptr) {
            Fail(where + ".scene", std::format("no ui_scene is called {}", id));
        }
        auto holder = std::make_unique<Control>();
        holder->mouse_filter = MouseFilter::Ignore;
        std::string inner = prefix;
        if (const Json *values = Optional(node, "values")) {
            inner += String(*values, where + ".values") + ".";
        }
        Builder sub{.scene = *part, .actions = actions, .focus = focus, .binds = binds, .prefix = std::move(inner), .depth = depth + 1};
        if (const std::shared_ptr<const Theme> theme = ThemeCalled(part->theme)) {
            holder->theme = theme;
        }
        // Its own document's read said what it holds that isn't known; not finished, this one says nothing.
        const native_config::Parsing again(id);
        holder->AddChild(sub.Build(part->root, std::format("{} ({}).root", where, id)));
        return holder;
    }

    // A control built `max` times, the i-th `step` times i from the first and its values under "<over>.<i>."; as many shown as the value
    // `over` says (all of them where it's unset). Each stands in a holder named for its index, under one named as `over`: "slots/2/slot".
    std::unique_ptr<Control> Repeat(const Json &node, const Json &repeat, const std::string &where) const {
        if (!repeat.is_object()) {
            Fail(where + ".repeat", "is not an object (over, max, step)");
        }
        native_config::NoteUnknown(repeat, {"over", "max", "step"}, where + ".repeat.");
        const std::string over = String(Member(repeat, "over", where + ".repeat"), where + ".repeat.over");
        const float       max = Number(Member(repeat, "max", where + ".repeat"), where + ".repeat.max");
        if (max < 1.0f || max > 256.0f || max != std::floor(max)) {
            Fail(where + ".repeat.max", "is not a whole number from 1 to 256");
        }
        const Vec2 step = Optional(repeat, "step") != nullptr ? VecAt(repeat["step"], where + ".repeat.step") : Vec2{};
        Json       one = node;
        one.erase("repeat");
        auto all = std::make_unique<Control>();
        all->mouse_filter = MouseFilter::Ignore;
        all->SetName(over);
        std::vector<Control *> each;
        for (int i = 0; i < static_cast<int>(max); i++) {
            auto holder = std::make_unique<Control>();
            holder->mouse_filter = MouseFilter::Ignore;
            holder->SetName(std::to_string(i));
            holder->SetPlace({step.x * static_cast<float>(i), step.y * static_cast<float>(i)}, {});
            Builder sub = *this;
            sub.prefix = std::format("{}{}.{}.", prefix, over, i);
            // What the first holds that isn't known is said once, not for each.
            std::optional<native_config::Parsing> again;
            if (i > 0) {
                again.emplace(native_config::Current());
            }
            holder->AddChild(sub.Build(one, std::format("{}[{}]", where, i)));
            each.push_back(&all->AddChild(std::move(holder)));
        }
        if (binds != nullptr) {
            binds->Add([count_name = prefix + over, each = std::move(each)](const ScreenValues &values) {
                const ScreenValue *value = values.Get(count_name);
                const double      *count = value != nullptr ? std::get_if<double>(value) : nullptr;
                for (std::size_t i = 0; i < each.size(); i++) {
                    each[i]->visible = count == nullptr || static_cast<double>(i) < *count;
                }
            });
        }
        return all;
    }

    // A control's properties kept to the screen's values by name; one with no value (or one of another kind) keeps what the document gave it.
    void Bind(Control &control, const Json &bind, const std::string &where) const {
        if (!bind.is_object()) {
            Fail(where, "is not an object of properties and value names");
        }
        for (const auto &[one, other] : {std::pair{"alpha", "modulate"}, std::pair{"position", "rect"}, std::pair{"width", "rect"}}) {
            if (bind.contains(one) && bind.contains(other)) {
                Fail(where, std::format("binds both {} and {}, which set the same thing", one, other));
            }
        }
        if ((bind.contains("position") || bind.contains("rect") || bind.contains("width")) && control.anchors != Anchors{}) {
            Fail(where, "binds the place of a control a preset or anchors place: give it a position");
        }
        for (const auto &[property, value] : bind.items()) {
            const std::string at = where + "." + property;
            const std::string name = prefix + String(value, at);
            BindOne(control, property, name, at);
        }
    }

    template <typename T, typename Set>
    void Keep(const std::string &name, T given, Set set) const {
        if (binds != nullptr) {
            binds->Add([name, given = std::move(given), set](const ScreenValues &values) {
                const ScreenValue *value = values.Get(name);
                const T           *got = value != nullptr ? std::get_if<T>(value) : nullptr;
                set(got != nullptr ? *got : given);
            });
        }
    }

    void BindOne(Control &control, const std::string &property, const std::string &name, const std::string &where) const {
        Control *c = &control;
        const auto size_of = [c] { return Vec2{c->offsets.right - c->offsets.left, c->offsets.bottom - c->offsets.top}; };
        if (property == "visible") {
            Keep<bool>(name, c->visible, [c](bool on) { c->visible = on; });
        } else if (property == "position") {
            Keep<Vec2>(name, Vec2{c->offsets.left, c->offsets.top}, [c, size_of](Vec2 at) { c->SetPlace(at, size_of()); });
        } else if (property == "rect") {
            const Vec2 size = size_of();
            Keep<Rect2>(name, Rect2{c->offsets.left, c->offsets.top, size.x, size.y}, [c](const Rect2 &rect) { c->SetPlace({rect.x, rect.y}, {rect.w, rect.h}); });
        } else if (property == "width") {
            // The rest of its place stays as it is then, the document's or a bound position.
            Keep<double>(name, static_cast<double>(size_of().x), [c](double width) { c->offsets.right = c->offsets.left + static_cast<float>(width); });
        } else if (property == "alpha") {
            Keep<double>(name, static_cast<double>(c->modulate.a), [c](double alpha) { c->modulate.a = static_cast<float>(alpha); });
        } else if (property == "modulate") {
            Keep<Color>(name, c->modulate, [c](const Color &colour) { c->modulate = colour; });
        } else if (property == "draw") {
            auto step = std::make_shared<ScreenStep>();
            c->draw.Connect([step](Canvas &canvas, const Color &tree) {
                if (*step) {
                    (*step)(canvas, tree);
                }
            });
            Keep<ScreenStep>(name, ScreenStep{}, [step](const ScreenStep &given) { *step = given; });
        } else if (auto *picture = dynamic_cast<TextureRect *>(c); picture != nullptr && property == "region") {
            Keep<Rect2>(name, picture->region, [picture](const Rect2 &region) { picture->region = region; });
        } else if (picture != nullptr && property == "picture") {
            Keep<TextureRef>(name, picture->texture, [picture](const TextureRef &texture) { picture->texture = texture; });
        } else if (picture != nullptr && property == "frame") {
            Keep<double>(name, static_cast<double>(picture->frame), [picture](double frame) { picture->frame = static_cast<int>(frame); });
        } else if (picture != nullptr && picture->stretch_mode == StretchMode::Tile && (property == "rows" || property == "fade" || property == "flip_h" || property == "flip_v")) {
            Fail(where, "isn't for a picture that tiles");
        } else if (picture != nullptr && property == "rows") {
            if (binds != nullptr) {
                binds->Add([name, given = picture->rows, picture](const ScreenValues &values) {
                    const ScreenValue *value = values.Get(name);
                    const Vec2        *rows = value != nullptr ? std::get_if<Vec2>(value) : nullptr;
                    picture->rows = rows != nullptr ? std::optional(*rows) : given;
                });
            }
        } else if (picture != nullptr && property == "fade") {
            // How much shows along its top edge and along its bottom one, shading between them in place of a shade of the document's.
            if (picture->shade || picture->turn || picture->sprite_call != SpriteCall::Menu) {
                Fail(where, "is drawn in place of the shade or through a call of its own, not the one named");
            }
            if (binds != nullptr) {
                binds->Add([name, picture](const ScreenValues &values) {
                    const ScreenValue *value = values.Get(name);
                    const Vec2        *edges = value != nullptr ? std::get_if<Vec2>(value) : nullptr;
                    picture->shade = edges != nullptr ? std::optional(Corners::Vertical({1.0f, 1.0f, 1.0f, edges->x}, {1.0f, 1.0f, 1.0f, edges->y})) : std::nullopt;
                });
            }
        } else if (picture != nullptr && property == "angle") {
            if (!picture->turn) {
                Fail(where, "is a turned picture's angle, and the document gives no turn");
            }
            Keep<double>(name, static_cast<double>(picture->turn->angle), [picture](double angle) { picture->turn->angle = static_cast<float>(angle); });
        } else if (picture != nullptr && property == "pivot") {
            if (!picture->turn) {
                Fail(where, "is a turned picture's pivot, and the document gives no turn");
            }
            Keep<Vec2>(name, picture->turn->pivot, [picture](Vec2 pivot) { picture->turn->pivot = pivot; });
        } else if (auto *map = dynamic_cast<TileMap *>(c); map != nullptr && property == "tiles") {
            if (binds != nullptr) {
                binds->Add([name, map](const ScreenValues &values) {
                    const ScreenValue *value = values.Get(name);
                    const auto        *tiles = value != nullptr ? std::get_if<std::vector<MapTile>>(value) : nullptr;
                    if (tiles != nullptr) {
                        map->tiles = *tiles;
                    } else {
                        map->tiles.clear();
                    }
                });
            }
        } else if (picture != nullptr && property == "flip_h") {
            Keep<bool>(name, picture->flip_h, [picture](bool on) { picture->flip_h = on; });
        } else if (picture != nullptr && property == "flip_v") {
            Keep<bool>(name, picture->flip_v, [picture](bool on) { picture->flip_v = on; });
        } else if (auto *digits = dynamic_cast<SpriteNumber *>(c); digits != nullptr && property == "number") {
            Keep<double>(name, static_cast<double>(digits->number), [digits](double number) { digits->number = static_cast<int>(number); });
        } else if (digits != nullptr && property == "frame") {
            Keep<double>(name, static_cast<double>(digits->frame), [digits](double frame) { digits->frame = static_cast<int>(frame); });
        } else if (digits != nullptr && property == "rows") {
            Keep<Vec2>(name, Vec2{digits->clip_top, digits->clip_bottom}, [digits](Vec2 rows) {
                digits->clip_top = rows.x;
                digits->clip_bottom = rows.y;
            });
        } else if (digits != nullptr && property == "picture") {
            Keep<TextureRef>(name, digits->picture, [digits](const TextureRef &texture) { digits->picture = texture; });
        } else if (auto *plate = dynamic_cast<PlateButton *>(c); plate != nullptr && property == "text") {
            Keep<std::string>(name, plate->text, [plate](const std::string &text) { plate->text = text; });
        } else if (plate != nullptr && property == "brightness") {
            Keep<double>(name, static_cast<double>(plate->style.brightness) / 128.0, [plate](double level) { plate->style.brightness = BrightnessOf(level); });
        } else if (plate != nullptr && property == "lit") {
            Keep<bool>(name, plate->lit, [plate](bool on) { plate->lit = on; });
        } else if (auto *banner = dynamic_cast<StoneBanner *>(c); banner != nullptr && property == "text") {
            Keep<std::string>(name, banner->title, [banner](const std::string &text) { banner->title = text; });
        } else if (banner != nullptr && property == "brightness") {
            Keep<double>(name, static_cast<double>(banner->brightness) / 128.0, [banner](double level) { banner->brightness = BrightnessOf(level); });
        } else if (auto *title = dynamic_cast<CaptionTitle *>(c); title != nullptr && property == "text") {
            Keep<std::string>(name, title->text, [title](const std::string &text) { title->text = text; });
        } else if (auto *fill = dynamic_cast<ColorRect *>(c); fill != nullptr && property == "color") {
            if (fill->shade) {
                Fail(where, "is a colour the shade is drawn in place of");
            }
            Keep<Color>(name, fill->color, [fill](const Color &colour) { fill->color = colour; });
        } else if (fill != nullptr && (property == "left" || property == "right")) {
            if (!fill->shade) {
                Fail(where, "is a side of a shade, and the document gives none");
            }
            if (binds != nullptr) {
                binds->Add([name, fill, given = *fill->shade, left = property == "left"](const ScreenValues &values) {
                    const ScreenValue *value = values.Get(name);
                    const Color       *colour = value != nullptr ? std::get_if<Color>(value) : nullptr;
                    (left ? fill->shade->top_left : fill->shade->top_right) = colour != nullptr ? *colour : (left ? given.top_left : given.top_right);
                    (left ? fill->shade->bottom_left : fill->shade->bottom_right) = colour != nullptr ? *colour : (left ? given.bottom_left : given.bottom_right);
                });
            }
        } else if (auto *label = dynamic_cast<Label *>(c); label != nullptr && property == "text") {
            Keep<std::string>(name, label->Text(), [label](const std::string &text) {
                if (label->Text() != text) {
                    label->SetText(text);
                }
            });
        } else {
            Fail(where, std::format("is not a property a {} binds", c->ThemeType()));
        }
    }

    std::unique_ptr<Control> Build(const Json &node, const std::string &where) const {
        if (!node.is_object()) {
            Fail(where, "is not a control (an object with a type)");
        }
        const std::string type = String(Member(node, "type", where), where + ".type");
        if (const Json *repeat = Optional(node, "repeat")) {
            // Before the control is made: a part's binds are kept as it's built, and would outlive one built only to be dropped.
            return Repeat(node, *repeat, where);
        }
        native_config::NoteUnknown(
            node,
            {"type",          "name",        "children",  "preset",       "size",     "offset",       "position", "anchors",  "offsets",
             "min_size",      "size_flags",  "stretch_ratio", "grow",     "visible",  "modulate",     "theme_type", "clip",   "filter",
             "focus",         "focused",     "mouse",     "looks",        "text",     "align",        "valign",   "autowrap", "line_spacing",
             "picture",       "region",      "stretch",   "expand",       "patch",    "draw_center",  "color",    "preset",   "min",
             "max",           "value",       "vertical",  "items",        "select",   "columns",      "follow_focus", "plate",  "hand_offset",
             "disabled",      "on_pressed",  "args",     "bind",     "repeat",       "scene",    "values",   "digits",
             "overlap",       "rows",        "call",      "flip",         "number",   "frame",
             "frame_step",    "shade",       "box",      "thin",     "brightness",   "lit",      "title_color", "title_scale",
             "letters",       "space",       "turn",     "sheet_columns", "cell"},
            where + ".");
        std::unique_ptr<Control> control = type == "scene" ? Part(node, where) : Make(type, where);
        if (const Json *name = Optional(node, "name")) {
            control->SetName(String(*name, where + ".name"));
        }
        Place(*control, node, where);
        if (const Json *visible = Optional(node, "visible")) {
            control->visible = Bool(*visible, where + ".visible");
        }
        if (const Json *modulate = Optional(node, "modulate")) {
            control->modulate = ColorAt(*modulate, where + ".modulate");
        }
        if (const Json *variation = Optional(node, "theme_type")) {
            control->theme_type_variation = String(*variation, where + ".theme_type");
        }
        if (const Json *clip = Optional(node, "clip")) {
            control->clip_contents = Bool(*clip, where + ".clip");
        }
        if (const Json *filter = Optional(node, "filter")) {
            control->texture_filter =
                Named<TextureFilter>(*filter, where + ".filter", {{"nearest", TextureFilter::Nearest}, {"linear", TextureFilter::Linear}});
        }
        if (const Json *mouse = Optional(node, "mouse")) {
            control->mouse_filter =
                Named<MouseFilter>(*mouse, where + ".mouse", {{"stop", MouseFilter::Stop}, {"pass", MouseFilter::Pass}, {"ignore", MouseFilter::Ignore}});
        }
        if (const Json *takes = Optional(node, "focus")) {
            control->focus_mode = Bool(*takes, where + ".focus") ? FocusMode::All : FocusMode::None;
        }
        if (const Json *looks = Optional(node, "looks")) {
            ApplyLooks(control->Overrides(), control->theme_type_variation.empty() ? control->ThemeType() : control->theme_type_variation, *looks,
                       where + ".looks");
        }
        if (type != "scene") {
            Properties(*control, type, node, where);
        }
        if (const Json *bind = Optional(node, "bind")) {
            if (Optional(node, "args") != nullptr && bind->is_object() && bind->contains("text")) {
                Fail(where + ".bind", "binds the text of a control whose args write it");
            }
            Bind(*control, *bind, where + ".bind");
        }
        if (focus != nullptr && Optional(node, "focused") != nullptr && Bool(node["focused"], where + ".focused")) {
            *focus = control.get();
        }
        if (const Json *children = Optional(node, "children")) {
            if (!children->is_array()) {
                Fail(where + ".children", "is not a list");
            }
            for (std::size_t i = 0; i < children->size(); i++) {
                control->AddChild(Build((*children)[i], std::format("{}.children[{}]", where, i)));
            }
        }
        return control;
    }
};

// Actions that do nothing, for building a scene as it's read only to check it.
class NoActions final : public SceneActions {
public:
    void Close() override {}
    void OpenScene(std::string_view) override {}
    void SetQuestStage(std::string_view, std::string_view) override {}
    void SetGameFlag(int, bool) override {}
    void PlaySound(std::string_view) override {}
};

// An ID as the quest documents have them: lower-case letters, digits, _ and :, so a quest's show_scene finds it by its spelling.
std::string IdAt(const Json &document, const char *kind) {
    const std::string id = String(Member(document, "id", kind), "id");
    if (id.empty() || !std::ranges::all_of(id, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == ':'; })) {
        Fail("id", std::format("{} is not lower-case letters, digits, _ and :", id));
    }
    return id;
}

std::string KeyId(std::string_view id) {
    std::string key(id);
    std::ranges::replace(key, ':', '.');
    return key;
}

std::shared_ptr<const SceneDocument> ParseScene(const Json &document) {
    auto scene = std::make_shared<SceneDocument>();
    scene->id = IdAt(document, "ui_scene");
    native_config::NoteUnknown(document, {"schema_version", "kind", "id", "theme", "root", "text", "hud", "journal"});
    if (const Json *hud = Optional(document, "hud")) {
        if (!hud->is_object()) {
            Fail("hud", "is not an object (where, when)");
        }
        native_config::NoteUnknown(*hud, {"where", "when"}, "hud.");
        scene->hud = true;
        if (const Json *where = Optional(*hud, "where")) {
            if (!where->is_array() || where->empty()) {
                Fail("hud.where", "is not a list of places (town, dungeon)");
            }
            scene->hud_town = scene->hud_dungeon = false;
            for (std::size_t i = 0; i < where->size(); i++) {
                const HudPlace place = Named<HudPlace>((*where)[i], std::format("hud.where[{}]", i), {{"town", HudPlace::Town}, {"dungeon", HudPlace::Dungeon}});
                (place == HudPlace::Town ? scene->hud_town : scene->hud_dungeon) = true;
            }
        }
        if (const Json *when = Optional(*hud, "when")) {
            native_config::NoteUnknown(*when, {"quest", "stages"}, "hud.when.");
            scene->when_quest = String(Member(*when, "quest", "hud.when"), "hud.when.quest");
            const Json &stages = Member(*when, "stages", "hud.when");
            if (!stages.is_array() || stages.empty()) {
                Fail("hud.when.stages", "is not a list of the quest's stages");
            }
            for (std::size_t i = 0; i < stages.size(); i++) {
                scene->when_stages.push_back(String(stages[i], std::format("hud.when.stages[{}]", i)));
            }
        }
    }
    if (const Json *theme = Optional(document, "theme")) {
        scene->theme = String(*theme, "theme");
        if (ThemeCalled(scene->theme) == nullptr) {
            Fail("theme", std::format("no ui_theme is called {}", scene->theme));
        }
    }
    if (const Json *texts = Optional(document, "text")) {
        if (!texts->is_object()) {
            Fail("text", "is not an object of texts");
        }
        for (const auto &[name, english] : texts->items()) {
            // One the game has words for already, by its key: {"key": ..., "text": its English}.
            if (english.is_object()) {
                native_config::NoteUnknown(english, {"key", "text"}, "text." + name + ".");
                scene->texts.emplace(name, std::pair{String(Member(english, "key", "text." + name), "text." + name + ".key"),
                                                     String(Member(english, "text", "text." + name), "text." + name + ".text")});
                continue;
            }
            scene->texts.emplace(name, std::pair{std::format("ui.{}.{}", KeyId(scene->id), name), String(english, "text." + name)});
        }
    }
    if (const Json *journal = Optional(document, "journal")) {
        if (!journal->is_object()) {
            Fail("journal", "is not an object (label)");
        }
        native_config::NoteUnknown(*journal, {"label"}, "journal.");
        const std::string label = String(Member(*journal, "label", "journal"), "journal.label");
        const auto        found = scene->texts.find(label);
        if (found == scene->texts.end()) {
            Fail("journal.label", std::format("no text called {}", label));
        }
        if (scene->hud) {
            Fail("journal", "a scene is a HUD or a journal page, not both");
        }
        scene->journal = true;
        scene->journal_label = found->second;
    }
    scene->root = Member(document, "root", "ui_scene");
    // Built once as it's read, so a document that can't be is reported at start-up rather than when it's shown.
    NoActions none;
    BuildScene(*scene, none);
    return scene;
}

void ParseTheme(const Json &document) {
    const std::string id = IdAt(document, "ui_theme");
    if (id == "retail" || id == "retail_once") {
        Fail("id", "is the game's own menus' look's: a pack's theme needs a name of its own");
    }
    native_config::NoteUnknown(document, {"schema_version", "kind", "id", "types"});
    auto        theme = std::make_shared<Theme>();
    const Json &types = Member(document, "types", "ui_theme");
    if (!types.is_object()) {
        Fail("types", "is not an object of theme types");
    }
    for (const auto &[type, looks] : types.items()) {
        ApplyLooks(*theme, type, looks, "types." + type);
    }
    theme->fallback = PortScreenTheme();
    g_themes.insert_or_assign(id, std::move(theme));
}

// The game's own screens (IDs game:...): read from the game's own copy alone (native_config::ReadOwn); what a pack may change on them
// waits for the enhanced theme (S5).
bool OwnScene(std::string_view name) {
    const std::string key = vfs::FoldKey(name);
    return key.starts_with("game.") && key != "game.json";
}

// Each file name once, the data's and every active pack's, the highest-priority pack's first.
std::vector<std::string> Files(std::string_view folder) {
    std::map<std::string, std::string> files;
    for (const std::string &name : datapacks::Members(folder.substr(0, folder.size() - 1))) {
        files.try_emplace(vfs::FoldKey(name), name);
    }
    if (data::DataReadIndexed()) {
        for (const std::string &path : data::DataReadListFiles()) {
            if (path.size() <= folder.size() || vfs::FoldKey(path.substr(0, folder.size())) != vfs::FoldKey(folder)) {
                continue;
            }
            const std::string name = path.substr(folder.size());
            if (name.find('/') == std::string::npos) {
                files.try_emplace(vfs::FoldKey(name), name);
            }
        }
    }
    // The game's own screens, shipped beside it (native_config::ReadOwn).
    std::error_code error;
    for (std::filesystem::directory_iterator it(PathsExecutable().parent_path() / "assets" / folder, error), end; !error && it != end;
         it.increment(error)) {
        const std::string name = it->path().filename().string();
        std::error_code   unknown;
        if (it->is_regular_file(unknown) && OwnScene(name) && vfs::FoldKey(name).ends_with(".json")) {
            files.try_emplace(vfs::FoldKey(name), name);
        }
    }
    std::vector<std::string> out;
    for (std::string &name : std::views::values(files)) {
        out.push_back(std::move(name));
    }
    return out;
}

// The scene files tried while the documents are read, so one a part names is read when it's first named and never twice.
bool                            g_loading = false;
std::set<std::string, std::less<>> g_tried;

void LoadSceneFile(const std::string &name) {
    if (!g_tried.insert(vfs::FoldKey(name)).second) {
        return;
    }
    const auto use = [&](const Json &document) {
        const std::string id = String(Member(document, "id", "document"), "id");
        if (vfs::FoldKey(name) != vfs::FoldKey(KeyId(id) + ".json")) {
            Fail("id", std::format("{} belongs in {}.json", id, KeyId(id)));
        }
        AddScene(ParseScene(document));
    };
    const std::string path = std::format("ui/scenes/{}", name);
    if (OwnScene(name)) {
        native_config::ReadOwn(path, kSceneKind, use, "packs can't change the game's own screens (game:...) yet");
    } else {
        native_config::Read(path, kSceneKind, use);
    }
}

std::shared_ptr<const SceneDocument> RequireScene(std::string_view id) {
    if (std::shared_ptr<const SceneDocument> found = FindScene(id)) {
        return found;
    }
    if (g_loading) {
        LoadSceneFile(KeyId(id) + ".json");
    }
    return FindScene(id);
}

} // namespace

void LoadUiDocuments() {
    g_themes.clear();
    g_scenes.clear();
    g_huds.clear();
    g_journals.clear();
    // One ID a file, the file named for it (':' as '.'), so two can't hold one ID.
    const auto named_for = [](const Json &document, const std::string &name) {
        const std::string id = String(Member(document, "id", "document"), "id");
        if (vfs::FoldKey(name) != vfs::FoldKey(KeyId(id) + ".json")) {
            Fail("id", std::format("{} belongs in {}.json", id, KeyId(id)));
        }
    };
    for (const std::string &name : Files(kThemes)) {
        native_config::Read(std::format("ui/themes/{}", name), kThemeKind, [&](const Json &document) {
            named_for(document, name);
            ParseTheme(document);
        });
    }
    g_loading = true;
    for (const std::string &name : Files(kScenes)) {
        LoadSceneFile(name);
    }
    g_loading = false;
    g_tried.clear();
}

std::shared_ptr<const SceneDocument> FindScene(std::string_view id) {
    const auto found = g_scenes.find(id);
    return found != g_scenes.end() ? found->second : nullptr;
}

const std::string &SceneId(const SceneDocument &scene) { return scene.id; }

const std::vector<std::shared_ptr<const SceneDocument>> &HudScenes() { return g_huds; }

const std::vector<std::shared_ptr<const SceneDocument>> &JournalScenes() { return g_journals; }

std::string JournalLabel(const SceneDocument &scene) { return localize::LocalizeText(scene.journal_label.first, scene.journal_label.second); }

const std::string &HudQuest(const SceneDocument &scene) { return scene.when_quest; }

const std::vector<std::string> &HudStages(const SceneDocument &scene) { return scene.when_stages; }

bool HudShows(const SceneDocument &scene, HudPlace place) {
    if (!scene.hud || !(place == HudPlace::Town ? scene.hud_town : scene.hud_dungeon)) {
        return false;
    }
    if (scene.when_quest.empty()) {
        return true;
    }
    const quest::Progress *progress = quest::FindProgress(scene.when_quest);
    return progress != nullptr && std::ranges::find(scene.when_stages, progress->stage) != scene.when_stages.end();
}

std::unique_ptr<Control> BuildScene(const SceneDocument &scene, SceneActions &actions, Control **focus, SceneBinds *binds) {
    const Builder            builder{.scene = scene, .actions = actions, .focus = focus, .binds = binds};
    std::unique_ptr<Control> top = std::make_unique<Control>();
    top->SetAnchorsPreset(LayoutPreset::FullRect);
    top->mouse_filter = MouseFilter::Ignore;
    const std::shared_ptr<const Theme> theme = ThemeCalled(scene.theme);
    top->theme = theme != nullptr ? theme : PortScreenTheme();
    top->AddChild(builder.Build(scene.root, "root"));
    return top;
}

std::shared_ptr<const SceneDocument> ParseSceneDocument(std::string_view json) {
    std::shared_ptr<const SceneDocument> scene = ParseScene(Json::parse(json));
    AddScene(scene);
    return scene;
}

void ParseThemeDocument(std::string_view json) { ParseTheme(Json::parse(json)); }

std::vector<std::pair<std::string, std::string>> UiDocumentStrings() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::shared_ptr<const SceneDocument> &scene : std::views::values(g_scenes)) {
        for (const auto &text : std::views::values(scene->texts)) {
            out.push_back(text);
        }
    }
    return out;
}

} // namespace dc::ui::node
