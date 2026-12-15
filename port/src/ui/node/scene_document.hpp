#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ui/node/control.hpp"
#include "ui/node/screen_values.hpp"

/**
 * UI scenes and themes from documents (docs/UI_FRAMEWORK.md, "Scenes from packs"): a `ui_scene` document is a tree of controls with
 * its texts and the actions its buttons and lists run; a `ui_theme` document changes looks over the retail theme. Both are read from
 * gameplay/ui/scenes/ and gameplay/ui/themes/ in the data and every active pack, one ID a file, the highest-priority pack's first.
 */
namespace dc::ui::node {

/**
 * What a scene's actions ask of whoever shows it. Signal names (pressed, item_activated) are the ones Luau will connect to; until then a
 * document names one of these.
 */
class SceneActions {
public:
    virtual ~SceneActions() = default;

    /** Closes the scene. */
    virtual void Close() = 0;
    /** Shows another scene in its place. */
    virtual void OpenScene(std::string_view id) = 0;
    /** Sets a quest at a stage. */
    virtual void SetQuestStage(std::string_view quest, std::string_view stage) = 0;
    /** Sets or clears one of the game's flags. */
    virtual void SetGameFlag(int flag, bool on) = 0;
    /** Plays one of the game's sounds by a theme's name for it ("menu_confirm"). */
    virtual void PlaySound(std::string_view name) = 0;
};

/** A run of actions, in order. */
using SceneAction = std::function<void(SceneActions &)>;

/** A scene read from a document: what BuildScene makes a control tree of. */
struct SceneDocument;

/** Reads every `ui_scene` and `ui_theme` document, reporting what can't be used; at start-up, after the quests. */
void LoadUiDocuments();

/** The scene with this ID; null for none. */
std::shared_ptr<const SceneDocument> FindScene(std::string_view id);

/**
 * Builds a scene's control tree, its theme the document's (over the retail theme), its actions run against `actions` (which must
 * outlive the tree). The tree's top control fills its parent; a control the document marks `focused` is returned in `focus`. Its
 * controls' `bind`s go in `binds`, to be kept to a screen's values (SceneBinds::Apply); with none they're checked and dropped.
 */
std::unique_ptr<Control> BuildScene(const SceneDocument &scene, SceneActions &actions, Control **focus = nullptr, SceneBinds *binds = nullptr);

/** A scene's ID. */
const std::string &SceneId(const SceneDocument &scene);

/** Where a HUD scene can show. */
enum class HudPlace : std::uint8_t { Town, Dungeon };

/** Every scene a document marks as HUD ("hud"), in ID order. */
const std::vector<std::shared_ptr<const SceneDocument>> &HudScenes();

/** Every scene a document makes a journal page ("journal"), in ID order. */
const std::vector<std::shared_ptr<const SceneDocument>> &JournalScenes();

/** A journal page's category name, in the language the game is in. */
std::string JournalLabel(const SceneDocument &scene);

/** The quest a HUD scene's when names; empty for none. */
const std::string &HudQuest(const SceneDocument &scene);

/** The stages a HUD scene's when names. */
const std::vector<std::string> &HudStages(const SceneDocument &scene);

/** Whether a HUD scene shows here now: its where, and its when (a quest at one of some stages). */
bool HudShows(const SceneDocument &scene, HudPlace place);

/** Reads one scene document (for tests and tools); throws std::runtime_error naming what's wrong. */
std::shared_ptr<const SceneDocument> ParseSceneDocument(std::string_view json);

/** Reads one theme document and registers it under its ID (for tests and tools); throws std::runtime_error naming what's wrong. */
void ParseThemeDocument(std::string_view json);

/** The strings scenes show, as (key, English), for the language files. */
std::vector<std::pair<std::string, std::string>> UiDocumentStrings();

} // namespace dc::ui::node
