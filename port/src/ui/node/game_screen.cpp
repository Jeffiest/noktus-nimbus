// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include <nlohmann/json.hpp>

#include "ui/node/game_screen.hpp"

#include <algorithm>
#include <exception>
#include <format>
#include <utility>

#include "mainselect.hpp"
#include "platform/native_config.hpp"

namespace dc::ui::node {

// The game's screens run no document actions yet: their input is still the game's own.
class GameScreen::NoActions final : public SceneActions {
public:
    void Close() override {}
    void OpenScene(std::string_view) override {}
    void SetQuestStage(std::string_view, std::string_view) override {}
    void SetGameFlag(int, bool) override {}
    void PlaySound(std::string_view) override {}
};

GameScreen::GameScreen(std::string id) : m_id(std::move(id)), m_actions(std::make_unique<NoActions>()) {}

GameScreen::~GameScreen() = default;

Control *GameScreen::Tree() {
    std::shared_ptr<const SceneDocument> document = FindScene(m_id);
    if (document == nullptr) {
        if (!m_reported) {
            m_reported = true;
            std::string file = m_id;
            std::ranges::replace(file, ':', '.');
            platform::native_config::Report(std::format("assets/gameplay/ui/scenes/{}.json", file),
                                            "one of the game's own screens has no scene document beside the game, nor in the data: it isn't drawn");
        }
        m_root.reset();
        m_document.reset();
        m_top = nullptr;
        return nullptr;
    }
    // Made again in another language, as its texts are put in as it's built.
    if (document != m_document || m_language != game::LanguageCode) {
        m_document = std::move(document);
        m_language = game::LanguageCode;
        m_top = nullptr;
        m_binds = {};
        m_root = std::make_unique<Root>();
        m_root->Content().mouse_filter = MouseFilter::Ignore;
        try {
            m_top = &m_root->Content().AddChild(BuildScene(*m_document, *m_actions, nullptr, &m_binds));
            m_root->Layout(); // Placed before its first draw too, for PlaceOf.
        } catch (const std::exception &error) {
            // Built once as it was read, so only something it names can have gone since; not tried again until it's read again.
            m_binds = {};
            platform::native_config::Report(m_id, error.what());
        }
    }
    return m_top;
}

Rect2 GameScreen::PlaceOf(std::string_view path) {
    const Control *top = Tree();
    const Control *found = top != nullptr ? top->Find<Control>(path) : nullptr;
    if (found != nullptr) {
        return found->GetRect();
    }
    if (top != nullptr && !m_missing.contains(path)) {
        m_missing.emplace(path);
        platform::native_config::Report(m_id, std::format("the game asks where {} is, and nothing is called that", path));
    }
    return {};
}

bool GameScreen::Update() {
    if (Tree() == nullptr) {
        return false;
    }
    m_binds.Apply(m_values);
    m_root->Process(); // Its texts' args; the game draws a screen once a tick.
    m_root->Layout();
    return true;
}

void GameScreen::Draw(Canvas &canvas, const Color &tree) {
    if (!Update()) {
        return;
    }
    m_root->Content().DrawTree(canvas, tree);
}

} // namespace dc::ui::node
