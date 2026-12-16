#include "title/sprite.hpp"

#include <libgraph.h>
#include <libpkt.h>
#include <libvu0.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>
#include <tuple>

#include "mathutil.hpp"
#include "mglib.hpp"
#include "texture.hpp"
#include "title/scfader.hpp"
#include "title/title.hpp"
#include "title/title_rect.hpp"
#include "title/title_tree.hpp"

namespace dc::game {

CSprite::CSprite() {
    for (std::size_t point = 0; point < x.size(); point++) {
        x[point] = 0.0f;
        y[point] = 150.0f;
    }

    angle = 2.57f;
    started = false;
}

void CSprite::Init() {
    for (std::size_t point = 0; point < x.size(); point++) {
        x[point] = 0.0f;
        y[point] = 150.0f;
    }

    angle = 2.57f;
    started = false;
}

void CSprite::Move() {
    started = true;

    for (std::size_t point = x.size() - 1; point > 0; point--) {
        x[point] = x[point - 1];
        y[point] = y[point - 1];
    }

    if (x[0] < 700.0f) {
        float target_x = 700.0f;
        float target_y = 94.0f;

        if (x[0] < 510.0f) {
            target_x = 510.0f;
            target_y = 154.0f;
        }

        if (x[0] < 400.0f) {
            target_x = 400.0f;
            target_y = 194.0f;
        }

        if (x[0] < 320.0f) {
            target_x = 320.0f;
            target_y = 154.0f;
        }

        if (x[0] < 230.0f) {
            target_x = 250.0f;
            target_y = 94.0f;
        }

        if (x[0] < 150.0f) {
            target_x = 150.0f;
            target_y = 154.0f;
        }

        const float target_angle = atan2(target_x - x[0], target_y - y[0]);

        if (angle > target_angle) {
            angle = angle - 0.08f;
        }

        if (angle < target_angle) {
            angle += 0.08f;
        }

        x[0] = x[0] + static_cast<float>(sin(angle) * 7.5);
        y[0] = y[0] + static_cast<float>(cos(angle) * 7.5);
    }
}

void CSprite::Draw() {
    if (x[0] < 700.0f) {
        u_char size[5] = {250, 60, 40, 20, 20};

        // Each piece takes its numbers from rand() in one order, its left, its top, its alpha, so the numbers drawn after it stay the same.
        constexpr std::string_view scene = "game:title_spark";

        for (int point = 0; point < 5; point++) {
            const std::string under = std::format("glows.{}.", point);
            SetTitleValues(scene, {{under + "at", TitlePlace{static_cast<int>(x[point]), static_cast<int>(y[point] - 16.0f)}}});
            SetTitleValues(scene, {{under + "alpha", TitleAlpha{CFade.Get(rand() % size[point])}}});
        }

        const auto spark = [&](int index, int left, int top, int width, int alpha) {
            const std::string under = std::format("sparks.{}.", index);
            SetTitleValues(scene, {{under + "place", CRect<int>(left, top, width, width)}, {under + "alpha", TitleAlpha{alpha}}});
        };

        for (const auto &[index, across, down, up] : {std::tuple{0, 8, 16, 0.0f}, std::tuple{1, 16, 24, 6.0f}}) {
            const int left = static_cast<int>(8.0f + (x[0] - static_cast<float>(rand() % across)));
            const int top = static_cast<int>(y[0] + static_cast<float>(rand() % down) - up);
            spark(index, left, top, 16, CFade.Get(rand() % 128));
        }

        constexpr std::array<int, 11> alpha = {90, 80, 70, 60, 50, 40, 30, 20, 20, 10, 10};

        for (int point = 1; point < 12; point++) {
            const int left = static_cast<int>(8.0f + (x[point] - static_cast<float>(rand() % 8)));
            const int top = static_cast<int>(4.0f + (y[point] + static_cast<float>(rand() % 16)));
            spark(point + 1, left, top, 8, CFade.Get(alpha[std::min<std::size_t>(point, alpha.size() - 1)]));
        }
        DrawTitleScene(scene, {{"glows", 5}, {"sparks", 13}});
    }
}

int CSprite::Se() {
    return started;
}

} // namespace dc::game
