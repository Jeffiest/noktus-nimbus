#include "render/surface_detail.hpp"

#include <cstdlib>
#include <string_view>

#include "platform/config.hpp"

namespace dc::render::surface_detail {

namespace {

bool g_wanted = false; // game thread

} // namespace

bool On() {
    // DC_SURFACE_DETAIL=0 turns it off whatever the Options say, for comparing.
    static const bool allowed = [] {
        const char *value = std::getenv("DC_SURFACE_DETAIL");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return allowed && platform::ConfigGet().surface_detail;
}

Scope::Scope(bool wanted) : previous(g_wanted) {
    g_wanted = wanted;
}

Scope::~Scope() {
    g_wanted = previous;
}

bool Wanted() {
    return g_wanted && On();
}

} // namespace dc::render::surface_detail
