// UI scene and theme documents (ui/node/scene_document): a document becomes a control tree with its places, looks, texts and actions,
// and one that can't be used says why. Built without laying text out, so nothing here needs the game's data.

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "data_fixture.hpp"
#include "gfx/gfx.hpp"
#include "platform/datapacks.hpp"
#include "quest/documents.hpp"
#include "quest/framework.hpp"
#include "ui/node/containers.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/root.hpp"
#include "ui/node/scene_document.hpp"
#include "ui/node/widgets.hpp"

namespace {

using namespace dc::ui::node;

class RecordingActions final : public SceneActions {
public:
    void Close() override { done.emplace_back("close"); }
    void OpenScene(std::string_view id) override { done.push_back("open " + std::string(id)); }
    void SetQuestStage(std::string_view quest, std::string_view stage) override { done.push_back("stage " + std::string(quest) + " " + std::string(stage)); }
    void SetGameFlag(int flag, bool on) override { done.push_back((on ? "set " : "clear ") + std::to_string(flag)); }
    void PlaySound(std::string_view name) override { done.push_back("sound " + std::string(name)); }

    std::vector<std::string> done;
};

constexpr std::string_view kBoard = R"({
  "schema_version": 2, "kind": "ui_scene", "id": "test:board",
  "text": { "title": "Notice Board", "take": "Take it", "leave": "Leave" },
  "root": {
    "type": "panel", "name": "board", "preset": "center", "size": [300, 200],
    "looks": { "styles": { "panel": { "retail_window": "paper", "margins": 12 } } },
    "children": [
      { "type": "label", "name": "title", "text": "title", "position": [20, 10], "align": "center" },
      { "type": "vbox", "name": "choices", "position": [20, 60], "size": [260, 100], "children": [
        { "type": "plate_button", "name": "take", "text": "take", "plate": "amber_gold", "focused": true,
          "on_pressed": [{ "quest_stage": { "quest": "test:notice", "stage": "taken" } }, { "set_flag": 12 }, "close"] },
        { "type": "button", "name": "leave", "text": "leave", "on_pressed": [{ "play_sound": "menu_refuse" }, { "open_scene": "test:other" }] }
      ] },
      { "type": "menu_hand", "hand_offset": [-34, 3] }
    ]
  }
})";

TEST(UiSceneDocument, ASceneBecomesATreeWithItsPlacesTextsAndLooks) {
    const auto       scene = ParseSceneDocument(kBoard);
    RecordingActions actions;
    Control         *focus = nullptr;
    auto             top = BuildScene(*scene, actions, &focus);
    ASSERT_EQ(top->ChildCount(), 1u);
    auto *board = top->Find<Panel>("board");
    ASSERT_NE(board, nullptr);
    EXPECT_EQ(board->anchors, (Anchors{0.5f, 0.5f, 0.5f, 0.5f}));
    EXPECT_EQ(board->offsets, (Margins{-150.0f, -100.0f, 150.0f, 100.0f})) << "300 by 200 about the middle";
    EXPECT_NE(board->ThemeStyleBox("panel"), nullptr);
    EXPECT_EQ(board->ThemeStyleBox("panel")->content_margins, (Margins{12.0f, 12.0f, 12.0f, 12.0f}));

    auto *title = top->Find<Label>("board/title");
    ASSERT_NE(title, nullptr);
    EXPECT_EQ(title->Text(), "Notice Board") << "the English, while no language file says otherwise";
    EXPECT_EQ(title->horizontal_alignment, HAlign::Center);

    auto *take = top->Find<PlateButton>("board/choices/take");
    ASSERT_NE(take, nullptr);
    EXPECT_EQ(focus, take);
    EXPECT_EQ(take->style.preset, dc::ui::ButtonPreset::AmberGold);
    EXPECT_EQ(take->focus_mode, FocusMode::All);
}

TEST(UiSceneDocument, ButtonsRunTheirActionsInOrder) {
    const auto       scene = ParseSceneDocument(kBoard);
    RecordingActions actions;
    auto             top = BuildScene(*scene, actions);
    top->Find<PlateButton>("board/choices/take")->Press();
    EXPECT_EQ(actions.done, (std::vector<std::string>{"stage test:notice taken", "set 12", "close"}));
    actions.done.clear();
    top->Find<Button>("board/choices/leave")->Press();
    EXPECT_EQ(actions.done, (std::vector<std::string>{"sound menu_refuse", "open test:other"}));
}

TEST(UiSceneDocument, AThemeDocumentChangesLooksOverTheRetailTheme) {
    ParseThemeDocument(R"({ "schema_version": 2, "kind": "ui_theme", "id": "test:dark",
      "types": { "Label": { "colors": { "font_color": "gold" }, "font_sizes": { "font_size": 0.8 } },
                 "Panel": { "styles": { "panel": { "flat": { "background": [10, 20, 30, 200], "border": 2 } } } } } })");
    const auto scene = ParseSceneDocument(R"({ "schema_version": 2, "kind": "ui_scene", "id": "test:themed", "theme": "test:dark",
      "text": { "hi": "Hello" },
      "root": { "type": "panel", "preset": "full_rect", "children": [ { "type": "label", "name": "hi", "text": "hi" } ] } })");
    RecordingActions actions;
    auto             top = BuildScene(*scene, actions);
    auto            *label = top->Find<Label>("hi");
    ASSERT_EQ(label, nullptr) << "the panel has no name, so its label is under an unnamed control";
    const Control &panel = top->Child(0);
    const auto    &hi = static_cast<const Label &>(panel.Child(0));
    EXPECT_EQ(hi.ThemeColor("font_color"), GameTextColor(dc::ui::ColorGold));
    EXPECT_FLOAT_EQ(hi.ThemeFontSize("font_size"), 0.8f);
    EXPECT_NE(hi.ThemeFont("font"), nullptr) << "the font still from the theme under it";
}

TEST(UiSceneDocument, ADocumentThatCannotBeUsedSaysWhere) {
    const auto refused = [](std::string_view json) -> std::string {
        try {
            ParseSceneDocument(json);
        } catch (const std::runtime_error &error) {
            return error.what();
        }
        return "accepted";
    };
    EXPECT_EQ(refused(R"({"id": "t:a", "root": {"type": "spinner"}})"), "root.type: no control type is called spinner");
    EXPECT_EQ(refused(R"({"id": "t:b", "root": {"type": "label", "text": "missing"}})"), "root.text: no text called missing");
    EXPECT_EQ(refused(R"({"id": "t:c", "root": {"type": "button", "on_pressed": [{"teleport": 1}]}})"),
              "root.on_pressed[0]: is not an action (\"close\", open_scene, quest_stage, set_flag, clear_flag or play_sound)");
    EXPECT_EQ(refused(R"({"id": "t:d", "root": {"type": "texture_rect", "picture": "icons/fish.jpg"}})"),
              "root.picture: is not a retail picture (\"retail:<name>\") or a pack's .png or .ktx2");
    EXPECT_EQ(refused(R"({"id": "t:d2", "root": {"type": "texture_rect", "picture": "icons/fish.png"}})"),
              "root.picture: icons/fish.png is in no pack");
    EXPECT_EQ(refused(R"({"id": "t:e", "theme": "nope", "root": {"type": "control"}})"), "theme: no ui_theme is called nope");
    EXPECT_EQ(refused(R"({"id": "t:f", "root": {"type": "control", "children": [{"type": "button", "on_pressed": {"set_flag": 9000}}]}})"),
              "root.children[0].on_pressed[0]: names no game flag (0 to 8191)");
    EXPECT_EQ(refused(R"({"id": "t:g", "root": {"type": "panel", "looks": {"styles": {"panel": {"flat": {}, "retail_window": "paper"}}}}})"),
              "root.looks.styles.panel: is more than one kind of style (flat, retail_window, picture or empty)");
    EXPECT_EQ(refused(R"({"id": "t:h", "root": {"type": "grid", "columns": 0}})"), "root.columns: is not from 1 to 64");
    EXPECT_EQ(refused(R"({"id": "T:Board", "root": {"type": "control"}})"), "id: T:Board is not lower-case letters, digits, _ and :");
}

// A pack's picture is read as the document is, so a texture_rect knows its size before anything is drawn.
TEST(UiSceneDocument, APacksPictureIsReadWithItsSize) {
    namespace fs = std::filesystem;
    const fs::path root = dc::test::datafix::TempDir("ui_scene_pictures");
    fs::create_directories(root / "data");
    fs::create_directories(root / "datapacks/art/ui");
    const std::vector<std::uint8_t> pixels(6 * 3 * 4, 0x80);
    ASSERT_TRUE(gfx::WritePng(root / "datapacks/art/ui/board.png", pixels.data(), 6, 3));
    std::ofstream(root / "datapacks/art/ui/broken.png") << "not a picture";
    std::ofstream(root / "datapacks/datapacks.json") << R"({"schema_version": 1, "load_order": ["art"]})";
    dc::platform::datapacks::Load(root / "data", {});
    struct Cleanup {
        fs::path root;
        ~Cleanup() {
            dc::platform::datapacks::Clear();
            std::error_code ignored;
            fs::remove_all(root, ignored);
        }
    } cleanup{root};

    const auto scene = ParseSceneDocument(R"({"id": "t:art", "root": {"type": "texture_rect", "name": "art", "picture": "ui/board.png"}})");
    RecordingActions actions;
    auto             top = BuildScene(*scene, actions, nullptr);
    auto            *art = top->Find<TextureRect>("art");
    ASSERT_NE(art, nullptr);
    EXPECT_TRUE(static_cast<bool>(art->texture));
    EXPECT_EQ(art->texture.size, (Vec2{6.0f, 3.0f}));
    EXPECT_EQ(art->CombinedMinimumSize(), (Vec2{6.0f, 3.0f}));

    try {
        ParseSceneDocument(R"({"id": "t:broken", "root": {"type": "texture_rect", "picture": "ui/broken.png"}})");
        ADD_FAILURE() << "a file that isn't a picture was taken";
    } catch (const std::runtime_error &error) {
        EXPECT_TRUE(std::string_view(error.what()).starts_with("root.picture: ui/broken.png ")) << error.what();
    }
}

} // namespace

namespace {

TEST(UiSceneDocument, AHudSceneShowsWhereAndWhileItsQuestSays) {
    dc::quest::Clear();
    dc::quest::RegisterDocument(nlohmann::json::parse(R"({
        "schema_version": 2, "kind": "quest", "id": "test:hudq", "stages": ["open", "taken"],
        "options": [{ "npc": {}, "label": "ask", "steps": ["close"] }], "text": { "ask": "Ask" } })"));
    const auto scene = ParseSceneDocument(R"({ "id": "test:tracker",
      "hud": { "where": ["dungeon"], "when": { "quest": "test:hudq", "stages": ["taken"] } },
      "text": { "line": "Notice: %1" },
      "root": { "type": "label", "name": "line", "text": "line", "args": [{ "quest_stage": "test:hudq" }] } })");
    EXPECT_FALSE(HudShows(*scene, HudPlace::Dungeon)) << "its quest not yet taken";
    EXPECT_TRUE(dc::quest::ChangeStage("test:hudq", "taken"));
    EXPECT_TRUE(HudShows(*scene, HudPlace::Dungeon));
    EXPECT_FALSE(HudShows(*scene, HudPlace::Town)) << "not where it says";
    const auto huds = HudScenes();
    EXPECT_NE(std::ranges::find(huds, scene), huds.end());

    // Its text kept to the quest's stage each tick.
    RecordingActions actions;
    Root             root;
    root.Content().AddChild(BuildScene(*scene, actions));
    auto *line = root.Content().Child(0).Find<Label>("line");
    ASSERT_NE(line, nullptr);
    EXPECT_EQ(line->Text(), "Notice: taken");
    EXPECT_TRUE(dc::quest::ChangeStage("test:hudq", "open"));
    root.Process();
    EXPECT_EQ(line->Text(), "Notice: open");
    dc::quest::Clear();
}

TEST(UiSceneDocument, AValueThatCannotBeReadSaysWhere) {
    const auto refused = [](std::string_view json) -> std::string {
        try {
            ParseSceneDocument(json);
        } catch (const std::runtime_error &error) {
            return error.what();
        }
        return "accepted";
    };
    EXPECT_EQ(refused(R"({"id": "t:v1", "text": {"a": "%1"}, "root": {"type": "label", "text": "a", "args": [{"game_number": 40}]}})"),
              "root.args[0].game_number: is not from 0 to 31");
    EXPECT_EQ(refused(R"({"id": "t:v2", "hud": {"where": ["sky"]}, "root": {"type": "control"}})"), "hud.where[0]: can't be sky");
    EXPECT_EQ(refused(R"({"id": "t:v3", "text": {"a": "%1"}, "root": {"type": "label", "text": "a", "args": ["luck"]}})"),
              "root.args[0]: is not a value (quest_stage, quest_var, money, item_count or game_number)");
}

} // namespace

namespace {

TEST(UiSceneDocument, AJournalPageIsListedUnderItsLabel) {
    const auto scene = ParseSceneDocument(R"({ "id": "test:notes", "journal": { "label": "tab" },
      "text": { "tab": "Notes" }, "root": { "type": "panel" } })");
    const auto &pages = JournalScenes();
    EXPECT_NE(std::ranges::find(pages, scene), pages.end());
    EXPECT_EQ(JournalLabel(*scene), "Notes");

    const auto refused = [](std::string_view json) -> std::string {
        try {
            ParseSceneDocument(json);
        } catch (const std::runtime_error &error) {
            return error.what();
        }
        return "accepted";
    };
    EXPECT_EQ(refused(R"({"id": "t:j1", "journal": {"label": "missing"}, "root": {"type": "control"}})"), "journal.label: no text called missing");
    EXPECT_EQ(refused(R"({"id": "t:j2", "hud": {}, "journal": {"label": "a"}, "text": {"a": "A"}, "root": {"type": "control"}})"),
              "journal: a scene is a HUD or a journal page, not both");
}

} // namespace
