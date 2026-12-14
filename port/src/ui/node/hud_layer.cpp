#include "ui/node/hud_layer.hpp"

#include <map>
#include <print>
#include <set>
#include <memory>
#include <string>

#include "mainselect.hpp"
#include "quest/framework.hpp"
#include "render/types.hpp"
#include "ui/node/game_root.hpp"
#include "ui/node/render_canvas.hpp"
#include "ui/node/root.hpp"

namespace dc::ui::node {

namespace {

// A HUD scene's actions: a HUD takes no input, so its buttons, should it have any, do nothing.
class NoActions final : public SceneActions {
public:
    void Close() override {}
    void OpenScene(std::string_view) override {}
    void SetQuestStage(std::string_view, std::string_view) override {}
    void SetGameFlag(int, bool) override {}
    void PlaySound(std::string_view) override {}
};

struct HudScene {
    explicit HudScene(const SceneDocument &document) : language(game::LanguageCode) {
        root.Content().AddChild(BuildScene(document, actions));
    }

    int       language; /**< The language its texts were made in: it's made again in another. */
    NoActions actions;
    Root      root;
};

// A when that names a quest or a stage there isn't never shows: said once, as the scene first would.
void CheckWhen(const SceneDocument &scene) {
    static std::set<std::string, std::less<>> said;
    const std::string &quest_id = HudQuest(scene);
    if (quest_id.empty() || said.contains(SceneId(scene))) {
        return;
    }
    const quest::Definition *quest = quest::Find(quest_id);
    if (quest == nullptr) {
        std::println(stderr, "ui: HUD scene {}: no quest is called {}; it won't show", SceneId(scene), quest_id);
    } else {
        for (const std::string &stage : HudStages(scene)) {
            if (!quest->HasStage(stage)) {
                std::println(stderr, "ui: HUD scene {}: quest {} has no stage {}", SceneId(scene), quest_id, stage);
            }
        }
    }
    said.insert(SceneId(scene));
}

// Built once a scene first shows, and kept: the documents are read once, at start-up.
std::map<std::string, std::unique_ptr<HudScene>, std::less<>> &Built() {
    static std::map<std::string, std::unique_ptr<HudScene>, std::less<>> built;
    return built;
}

// The window's edge a scene keeps to, by where its middle lies in the logical frame: its outer thirds to that side, the middle third to
// none, each way.
gfx::UiAnchor AnchorFor(const Root &root) {
    const Control &top = root.Content();
    if (top.ChildCount() == 0 || top.Child(0).ChildCount() == 0) {
        return {};
    }
    const Vec2 middle = top.Child(0).Child(0).GetRect().Centre();
    const int  across = middle.x < 640.0f / 3.0f ? -1 : middle.x > 640.0f * 2.0f / 3.0f ? 1 : 0;
    const int  down = middle.y < 480.0f / 3.0f ? -1 : middle.y > 480.0f * 2.0f / 3.0f ? 1 : 0;
    // Its clips move with it, or a clipped part would be cut away on a wider window.
    return gfx::UiAnchor::Side(across, down, true);
}

} // namespace

void DrawHud(HudPlace place) {
    for (const std::shared_ptr<const SceneDocument> &scene : HudScenes()) {
        CheckWhen(*scene);
        if (!HudShows(*scene, place)) {
            continue;
        }
        std::unique_ptr<HudScene> &built = Built()[SceneId(*scene)];
        if (!built || built->language != game::LanguageCode) {
            built = std::make_unique<HudScene>(*scene);
        }
        built->root.Process();
        built->root.Layout();
        const render::UiAnchorScope anchor(AnchorFor(built->root));
        RenderCanvas                canvas;
        built->root.Draw(canvas);
    }
}

} // namespace dc::ui::node
