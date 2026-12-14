#include "ui/node/game_root.hpp"

#include <array>
#include <utility>

#include "gamepad.hpp"
#include "menu_draw.hpp"
#include "ui/node/render_canvas.hpp"

namespace dc::ui::node {

namespace {

constexpr std::array<std::pair<int, Action>, 10> kPadActions = {{
    {game::PAD_UP, Action::Up},
    {game::PAD_DOWN, Action::Down},
    {game::PAD_LEFT, Action::Left},
    {game::PAD_RIGHT, Action::Right},
    {game::PAD_CROSS, Action::Accept},
    {game::PAD_CIRCLE, Action::Cancel},
    {game::PAD_SQUARE, Action::Option},
    {game::PAD_TRIANGLE, Action::Extra},
    {game::PAD_L1, Action::PageLeft},
    {game::PAD_R1, Action::PageRight},
}};

// Where the pointer appears when it takes over from the pad: the middle of the focused control, else of the screen.
Vec2 PointerStart(const Root &root) {
    if (const Control *focused = root.Focused()) {
        return focused->GetRect().Centre();
    }
    return {320.0f, 240.0f};
}

} // namespace

bool PlayGameSound(std::string_view name) {
    if (name == "menu_cursor") {
        game::ComMenuSePlay(game::MENU_SOUND_CURSOR);
    } else if (name == "menu_confirm") {
        game::ComMenuSePlay(game::MENU_SOUND_CONFIRM);
    } else if (name == "menu_refuse") {
        game::ComMenuSePlay(game::MENU_SOUND_REFUSE);
    } else {
        return false;
    }
    return true;
}

GameRoot::GameRoot() {
    m_root.sound.Connect([](std::string_view name) { PlayGameSound(name); });
}

GameRoot::~GameRoot() {
    if (MenuPointerShown() == &m_pointer) {
        MenuPointerShow(nullptr);
    }
}

void GameRoot::Open() {
    if (!m_pointer.IsOpen()) {
        m_pointer.Open();
    }
}

bool GameRoot::Close() {
    if (MenuPointerShown() == &m_pointer) {
        MenuPointerShow(nullptr);
    }
    return m_pointer.Close();
}

void GameRoot::Abandon() {
    if (MenuPointerShown() == &m_pointer) {
        MenuPointerShow(nullptr);
    }
    m_pointer.Abandon();
}

void GameRoot::Tick() {
    for (const auto &[button, action] : kPadActions) {
        if (game::GamePad.Down(button)) {
            m_root.Input(InputEvent::Press(action));
        }
    }

    if (m_pointer.IsOpen()) {
        MenuPointerShow(&m_pointer);
        const Vec2            start = PointerStart(m_root);
        const MenuPointerTake take = m_pointer.Take(start.x, start.y);
        if (take.pointing) {
            const Vec2 at{m_pointer.x, m_pointer.y};
            if (take.moved) {
                m_root.Input(InputEvent::Motion(at));
            }
            if ((take.clicked & 1) != 0) {
                m_root.Input(InputEvent::Click(at));
            }
            if ((take.released & 1) != 0) {
                m_root.Input(InputEvent::Click(at, 1, false));
            }
            if ((take.clicked & 2) != 0) {
                m_root.Input(InputEvent::Press(Action::Cancel));
            }
            if (take.wheel != 0.0f) {
                m_root.Input({.kind = InputEvent::Kind::MouseWheel, .position = at, .wheel = take.wheel});
            }
        }
    }

    m_root.Process();
    m_root.Layout();
}

void GameRoot::Draw() const {
    RenderCanvas canvas;
    m_root.Draw(canvas);
}

} // namespace dc::ui::node
