#include "morph_draw.hpp"

#include <cstdio>
#include <cstdlib>
#include <print>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace dc::game::morph_draw {

namespace {

// Game thread.
std::unordered_map<const void *, Pending> pending;
std::unordered_set<const void *>          refused;
std::unordered_map<const void *, Targets> made;

} // namespace

bool On() {
    static const bool on = [] {
        const char *value = std::getenv("DC_GPU_MORPHS");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return on;
}

bool Wants(const void *visual) {
    return On() && visual != nullptr && !refused.contains(visual);
}

void Note(const void *visual, const Pending &noted) {
    pending[visual] = noted;
}

std::optional<Pending> Take(const void *visual) {
    const auto found = pending.find(visual);
    if (found == pending.end()) {
        return std::nullopt;
    }
    const Pending taken = found->second;
    pending.erase(found);
    return taken;
}

void Refuse(const void *visual) {
    refused.insert(visual);
}

bool Checking() {
    static const bool checking = [] {
        const char *value = std::getenv("DC_GPU_MORPHS_CHECK");
        return value != nullptr && std::string_view(value) == "1";
    }();
    return checking;
}

void Counted(bool on_gpu) {
    static std::size_t gpu = 0;
    static std::size_t cpu = 0;
    (on_gpu ? gpu : cpu)++;
    std::println(stderr, "morphs check: {} visuals morphed on the GPU, {} on the CPU", gpu, cpu);
}

Targets &TargetsOf(const void *visual) {
    return made[visual];
}

void Forget(const void *visual) {
    pending.erase(visual);
    refused.erase(visual);
    made.erase(visual);
}

} // namespace morph_draw
