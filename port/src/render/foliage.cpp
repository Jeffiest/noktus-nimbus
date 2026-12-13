#include "render/foliage.hpp"

#include <cstdlib>
#include <string_view>

namespace dc::render::foliage {

namespace {

bool g_foliage = false; // game thread
bool g_volume = false;  // game thread
bool g_thin = false;    // game thread
float g_lift = 0.0f;    // game thread

} // namespace

bool On() {
    static const bool allowed = [] {
        const char *value = std::getenv("DC_FOLIAGE");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return allowed;
}

Scope::Scope(bool foliage) : previous(g_foliage) {
    g_foliage = foliage;
}

Scope::~Scope() {
    g_foliage = previous;
}

bool Wanted() {
    return g_foliage && On();
}

Volume::Volume() : previous(g_volume) {
    g_volume = true;
}

Volume::~Volume() {
    g_volume = previous;
}

bool InVolume() {
    return g_volume;
}

Thin::Thin() : previous(g_thin) {
    g_thin = true;
}

Thin::~Thin() {
    g_thin = previous;
}

bool InThin() {
    return g_thin;
}

Lift::Lift(float by) : previous(g_lift) {
    g_lift = by;
}

Lift::~Lift() {
    g_lift = previous;
}

float Lifted() {
    return g_lift;
}

} // namespace dc::render::foliage
