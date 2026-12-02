#include <cstdlib>
#include <cstring>
#include <format>
#include <memory>
#include <tuple>
#include <print>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "mglib.hpp"
#include "platform/load_work_profile.hpp"
#include "render/draw3d.hpp"
#include "render/passes.hpp"
#include "render/renderer_calls.hpp"
#include "render/surface_detail.hpp"
#include "renderinfo.hpp"
#include "texture.hpp"

namespace dc::render {

using namespace dc::game;

namespace {

constexpr uint32_t kBlockTag = 0x44334443; // "CD3D"

std::unordered_map<const void *, std::unique_ptr<Draw3DVisual>> g_visuals;
std::unordered_map<const void *, std::unique_ptr<Draw3DVisual>> g_transient;
unsigned                                                        g_visual_sweep_frame = 0;

void Release(Draw3DVisual &visual) {
    if (visual.mesh != gfx::kNullMesh) {
        NoktusDestroyMesh(visual.mesh);
        gfx::DestroyMesh(visual.mesh);
        visual.mesh = gfx::kNullMesh;
    }
}

bool SameMaterial(const Draw3DStrip &a, const Draw3DStrip &b) {
    return a.texture == b.texture && a.tex0 == b.tex0 && a.tex1 == b.tex1 &&
           a.texture_name == b.texture_name &&
           std::memcmp(a.diffuse, b.diffuse, sizeof(a.diffuse)) == 0 &&
           std::memcmp(a.ambient, b.ambient, sizeof(a.ambient)) == 0 &&
           std::memcmp(a.specular, b.specular, sizeof(a.specular)) == 0 &&
           a.ground_transition == b.ground_transition && a.ground_world_uv == b.ground_world_uv &&
           a.ground_uv_period == b.ground_uv_period && a.ground_uv_flip_v == b.ground_uv_flip_v && a.look == b.look &&
           a.own_texture == b.own_texture;
}

void BuildStripRuns(Draw3DVisual &visual) {
    visual.strip_runs.clear();
    for (size_t strip_index = 0; strip_index < visual.strips.size();) {
        const size_t       first_strip = strip_index;
        const Draw3DStrip &strip = visual.strips[strip_index++];
        uint32_t           index_count = strip.index_count;
        while (strip_index < visual.strips.size()) {
            const Draw3DStrip &next = visual.strips[strip_index];
            if (strip.first_index + index_count != next.first_index || !SameMaterial(strip, next)) {
                break;
            }
            index_count += next.index_count;
            ++strip_index;
        }
        visual.strip_runs.push_back(
            {.first_strip = first_strip, .strip_count = strip_index - first_strip, .index_count = index_count});
    }
    visual.strip_runs_cached = true;
}

// CreateVisual places the block right behind a visual whose host size outgrows the two or three
// quadwords retail allocates for it, and then writes the visual's pointer fields over the block's
// first two quadwords; the tag sits past them.
void TagBlock(unsigned int *block) {
    block[8] = kBlockTag;
    block[9] = 0;
    block[10] = 0;
    block[11] = 0;
}

} // namespace

Draw3DVisual *Draw3DFindVisual(const void *block) {
    if (block == nullptr) {
        return nullptr;
    }
    if (auto it = g_transient.find(block); it != g_transient.end()) {
        return it->second.get();
    }
    if (auto it = g_visuals.find(block); it != g_visuals.end()) {
        if (static_cast<const unsigned int *>(block)[8] != kBlockTag) {
            Release(*it->second);
            g_visuals.erase(it);
            return nullptr;
        }
        return it->second.get();
    }
    return nullptr;
}

Draw3DVisual &Draw3DRegisterVisual(unsigned int *block, bool transient) {
    auto &table = transient ? g_transient : g_visuals;
    auto &slot = table[block];
    if (slot) {
        Release(*slot);
    }
    slot = std::make_unique<Draw3DVisual>();
    slot->immediate = transient;
    TagBlock(block);
    return *slot;
}

// Arenas are cleared or reused when the game moves on (BufferAllClear, a mode's own SetDataBuffer),
// and nothing tells the records; a block whose tag is gone no longer holds a visual.
void Draw3DSweepVisuals() {
    g_transient.clear();
    if ((++g_visual_sweep_frame & 15u) != 0) {
        return;
    }
    std::erase_if(g_visuals, [](auto &entry) {
        const auto *block = static_cast<const unsigned int *>(entry.first);
        if (block[8] == kBlockTag) {
            return false;
        }
        Release(*entry.second);
        return true;
    });
}

void Draw3DReleaseVisual(Draw3DVisual &visual) {
    Release(visual);
}

void Draw3DFinishVisual(Draw3DVisual &visual) {
    const dc::platform::load_profile::Span profile(dc::platform::load_profile::Kind::Mesh);
    if (visual.immediate) {
        return;
    }
    if (visual.cache_strip_runs_on_finish) {
        BuildStripRuns(visual);
    }
    if (visual.vertices.empty() || visual.indices.empty()) {
        return;
    }
    visual.mesh = gfx::CreateMesh(visual.vertices, visual.indices);
    NoktusCreateMesh(visual.mesh, visual.vertices, visual.indices, visual.occlusion);
    visual.occlusion.clear();
    visual.occlusion.shrink_to_fit();
    if (visual.keep_indices) {
        visual.kept_indices = std::move(visual.indices);
    }
    visual.indices.clear();
    visual.indices.shrink_to_fit();
}

void Draw3DInvalidateStripRuns(Draw3DVisual &visual) {
    visual.strip_runs.clear();
    visual.strip_runs_cached = false;
}

void Draw3DStripToList(std::vector<uint32_t> &indices, uint32_t first_vertex, uint32_t count) {
    for (uint32_t k = 0; k + 2 < count; k++) {
        uint32_t a = first_vertex + k;
        if (k & 1) {
            indices.insert(indices.end(), {a + 1, a, a + 2});
        } else {
            indices.insert(indices.end(), {a, a + 1, a + 2});
        }
    }
}

namespace {

const Draw3DFrameOwns          *g_owns = nullptr; // game thread: the CFrame being drawn's, on the scene
const char                     *g_frame_name = nullptr;
const data::model_meshes::Look *g_named = nullptr;

// A surface's draw state from its look, over what the frame's registers gave; what the frame owns (changed by the game's code since its
// name set it) stays the frame's. The rest is the draw's own: fog, the scissor, TEXA.
gfx::DrawState LookState(gfx::DrawState state, const data::model_meshes::Look &look, const Draw3DFrameOwns &owns) {
    using Blend = data::model_meshes::Look::Blend;
    if (!owns.blend) {
        state.blend = look.blend != Blend::Opaque;
        if (look.blend == Blend::Alpha) {
            state.alpha.a = 0, state.alpha.b = 1, state.alpha.c = 0, state.alpha.d = 1; // Cs·As + Cd·(1 − As), mgAlpha
        } else if (look.blend == Blend::Add) {
            state.alpha.a = 0, state.alpha.b = 2, state.alpha.c = 0, state.alpha.d = 1; // Cs·As + Cd
        } else if (look.blend == Blend::Subtract) {
            state.alpha.a = 2, state.alpha.b = 0, state.alpha.c = 0, state.alpha.d = 1; // Cd − Cs·As
        }
    }
    if (!owns.alpha_ref) {
        state.alpha_test = mgPixelTest.bits.ate != 0;
        state.alpha_func = static_cast<gfx::AlphaFunc>(mgPixelTest.bits.atst);
        state.alpha_ref = static_cast<uint8_t>(look.alpha_ref >= 0 ? look.alpha_ref : mgPixelTest.bits.aref);
    }
    if (!owns.depth_write) {
        state.depth_write = look.depth_write;
    }
    if (!owns.ignore_depth) {
        state.depth_test = look.ignore_depth ? gfx::DepthTest::Always : static_cast<gfx::DepthTest>(mgPixelTest.bits.ztst);
    }
    if (!owns.cull) {
        state.cull = look.cull ? gfx::CullMode::Back : gfx::CullMode::None;
    }
    return state;
}

// Under the check, each frame and way a look's state differs from its attributes', said once.
void Report(const std::string &what) {
    static std::set<std::string> said;
    static int                   count = 0;
    count++;
    if (said.size() < 200 && said.insert(what).second) {
        std::println(stderr, "model materials check: {} ({} differing draws so far)", what, count);
    }
}

std::string Describe(const gfx::DrawState &from_look, const gfx::DrawState &from_frame) {
    std::string out;
    const auto  add = [&](std::string_view field, int look, int frame) {
        out += std::format("{}{} {} (frame {})", out.empty() ? "" : ", ", field, look, frame);
    };
    if (from_look.blend != from_frame.blend) {
        add("blend", from_look.blend, from_frame.blend);
    }
    if (std::tie(from_look.alpha.a, from_look.alpha.b, from_look.alpha.c, from_look.alpha.d) !=
        std::tie(from_frame.alpha.a, from_frame.alpha.b, from_frame.alpha.c, from_frame.alpha.d)) {
        add("equation", from_look.alpha.a * 1000 + from_look.alpha.b * 100 + from_look.alpha.c * 10 + from_look.alpha.d,
            from_frame.alpha.a * 1000 + from_frame.alpha.b * 100 + from_frame.alpha.c * 10 + from_frame.alpha.d);
    }
    if (from_look.alpha_test != from_frame.alpha_test || from_look.alpha_ref != from_frame.alpha_ref ||
        from_look.alpha_func != from_frame.alpha_func) {
        add("alpha test reference", from_look.alpha_test ? from_look.alpha_ref : -1, from_frame.alpha_test ? from_frame.alpha_ref : -1);
    }
    if (from_look.depth_write != from_frame.depth_write) {
        add("depth write", from_look.depth_write, from_frame.depth_write);
    }
    if (from_look.depth_test != from_frame.depth_test) {
        add("depth test", static_cast<int>(from_look.depth_test), static_cast<int>(from_frame.depth_test));
    }
    if (from_look.cull != from_frame.cull) {
        add("cull", static_cast<int>(from_look.cull), static_cast<int>(from_frame.cull));
    }
    return out.empty() ? "another field" : out;
}

} // namespace

bool Draw3DMaterialsOn() {
    return data::model_meshes::LooksOn();
}

bool Draw3DMaterialsChecking() {
    return data::model_meshes::LooksChecking();
}

Draw3DFrameScope::Draw3DFrameScope(const Draw3DFrameOwns &owns, const char *name, const data::model_meshes::Look *named)
    : previous_owns(g_owns), previous_name(g_frame_name), previous_named(g_named) {
    g_owns = &owns;
    g_frame_name = name;
    g_named = named;
}

Draw3DFrameScope::~Draw3DFrameScope() {
    g_owns = previous_owns;
    g_frame_name = previous_name;
    g_named = previous_named;
}

const data::model_meshes::Look *Draw3DVisualLook(const void *vu_data) {
    const Draw3DVisual *visual = vu_data != nullptr ? Draw3DFindVisual(vu_data) : nullptr;
    if (visual != nullptr) {
        for (const Draw3DStrip &strip : visual->strips) {
            if (strip.look) {
                return &*strip.look;
            }
        }
    }
    return nullptr;
}

void Draw3DCheckFrameLighting(const char *name, bool attr_use_color, bool attr_boosted, bool attr_light, bool use_color, bool boosted,
                              bool light) {
    if (attr_use_color != use_color || attr_boosted != boosted || attr_light != light) {
        Report(std::format("{}: lighting self-lit {} boosted {} light {} (frame {} {} {})", name != nullptr ? name : "?", use_color, boosted,
                           light, attr_use_color, attr_boosted, attr_light));
    }
}

// The VU1 header's PRMODE: TME only when lit (not on shadow passes, not with unlit), IIP off on
// shadow passes, FGE when the frame takes fog and it is not a shadow pass, ABE always.
void Draw3DDrawVisual(const Draw3DVisual &visual, const float model[4][4], const RenderInfo &info,
                      [[maybe_unused]] int program) {
    if (visual.replacement) {
        visual.replacement->Draw(model, info, program);
        return;
    }
    if (visual.strips.empty() || (!visual.immediate && visual.mesh == gfx::kNullMesh)) {
        return;
    }
    bool projected = info.shadow_pass == 1 || info.shadow_pass == 2;
    if (projected && !Draw3DShadowTargetActive()) {
        return;
    }
    bool lit = info.shadow_pass == 0 && info.unlit == 0;
    bool fog = info.fog_enabled != 0 && info.shadow_pass == 0;

    gfx::MeshConstants constants = {};
    gfx::MeshTransform transform = {};
    Draw3DSceneConstants(constants, info, model, &transform);
    // A visual drawn outside a CFrame is known by its record, unless the record lasts one tick.
    bool unkeyed = gfx::CurrentInterpKey() == 0 && !visual.immediate;
    if (unkeyed) {
        render::SetInterpKey(reinterpret_cast<uintptr_t>(&visual));
    }
    if (projected) {
        constants.flags = gfx::kMeshShadow;
    } else {
        constants.flags = (lit ? gfx::kMeshLit : 0u) | (visual.vertex_colour ? gfx::kMeshVertexColor : 0u) |
                          (fog ? gfx::kMeshFog : 0u);
    }

    gfx::DrawState state = Draw3DState(info, fog);
    // Clip flag 4 (the 'S' frame-name code, program_option) sends the vertices through Vu_prog0f's
    // culling outputs (OUTPUTCN, OUTPUTCN_STR and the scissored kick): a triangle whose screen
    // cross product has negative z, clockwise on the y-down GS window, is kicked with ADC set and
    // not drawn. The title's sky dome is one; drawn two-sided, its near half hides the clouds.
    if (!projected && (info.clip_flags & 4) != 0) {
        state.cull = gfx::CullMode::Back;
    }
    if (projected || (info.shadow_pass == 8 && Draw3DShadowTargetActive())) {
        // The first of the two passes SetShadowData hands VU1, counted once wherever the
        // projection covers; a shade frame covers the volumes' stencil the same way.
        Draw3DShadowCount(state, false);
    }

    static const float kWhite[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    uint32_t           base_flags = constants.flags;
    size_t             strip_run_index = 0;
    for (size_t strip_index = 0; strip_index < visual.strips.size();) {
        const Draw3DStrip *strip_ptr = nullptr;
        uint32_t           index_count = 0;
        if (visual.strip_runs_cached) {
            const Draw3DStripRun &run = visual.strip_runs[strip_run_index++];
            strip_ptr = &visual.strips[run.first_strip];
            index_count = run.index_count;
            strip_index += run.strip_count;
        } else {
            strip_ptr = &visual.strips[strip_index++];
            index_count = strip_ptr->index_count;
            while (strip_index < visual.strips.size()) {
                const Draw3DStrip &next = visual.strips[strip_index];
                if (strip_ptr->first_index + index_count != next.first_index || !SameMaterial(*strip_ptr, next)) {
                    break;
                }
                index_count += next.index_count;
                ++strip_index;
            }
        }
        const Draw3DStrip &strip = *strip_ptr;
        if (index_count == 0) {
            continue;
        }
        if (projected && strip.ground_transition) {
            continue;
        }
        constants.flags = base_flags | (strip.ground_world_uv ? gfx::kMeshWorldUv : 0u);
        if (strip.ground_world_uv) {
            for (int axis = 0; axis < 4; axis++) {
                constants.world_uv[0][axis] = model[axis][0] / strip.ground_uv_period;
                constants.world_uv[1][axis] = model[axis][2] / strip.ground_uv_period *
                                              (strip.ground_uv_flip_v ? -1.0f : 1.0f);
            }
        }
        if (projected) {
            Draw3DMaterial(constants, info, kWhite, kWhite, strip.specular);
            constants.diffuse[3] = 1.0f;
        } else {
            Draw3DMaterial(constants, info, strip.diffuse, strip.ambient, strip.specular);
        }

        gfx::TextureBinding binding;
        if (lit && (strip.texture >= 0 || strip.own_texture)) {
            PortTextureRef ref;
            if (strip.own_texture) {
                ref = PortTextureFromTex0(strip.tex0, strip.tex1);
            } else {
                int handle = strip.texture;
                if (!strip.texture_name.empty() &&
                    std::string_view(TexManager.GetTexture(handle)->name) != strip.texture_name) {
                    std::string name = strip.texture_name;
                    int         moved = TexManager.GetTextureHandle(name.data(), -1);
                    if (moved >= 0) {
                        handle = moved;
                    }
                }
                ref = Draw3DResolveHandle(handle);
            }
            if (ref.valid) {
                binding = ref.binding;
                // SetEnv sends CLAMP_1 = 5 every frame; TEX1's MMAG picks the filter.
                binding.wrap_u = gfx::Wrap::Clamp;
                binding.wrap_v = gfx::Wrap::Clamp;
                // A pack's own picture repeats, as glTF's default sampler does.
                if (strip.ground_transition || strip.ground_world_uv || strip.own_texture) {
                    binding.wrap_u = gfx::Wrap::Repeat;
                    binding.wrap_v = gfx::Wrap::Repeat;
                }
                u_long tex1 = strip.tex1 ? strip.tex1 : *reinterpret_cast<const u_long *>(&mgTEX1Env);
                binding.filter = (tex1 >> 5) & 1 ? gfx::Filter::Linear : gfx::Filter::Nearest;
            }
        }
        gfx::DrawState strip_state = state;
        if (strip.ground_transition) {
            strip_state.alpha = {.a = 0, .b = 1, .c = 0, .d = 1, .fix = 0x80};
            strip_state.depth_write = false;
        } else if (strip.look && g_owns != nullptr && info.shadow_pass == 0 && (Draw3DMaterialsOn() || Draw3DMaterialsChecking())) {
            const data::model_meshes::Look &look = strip.look->coded && g_named != nullptr ? *g_named : *strip.look;
            const gfx::DrawState            looked = LookState(strip_state, look, *g_owns);
            if (Draw3DMaterialsChecking() && !(looked == strip_state)) {
                Report(std::format("{}: {}", g_frame_name != nullptr ? g_frame_name : "?", Describe(looked, strip_state)));
            }
            if (Draw3DMaterialsOn()) {
                strip_state = looked;
            }
        }

        // Surface detail's maps, where the texture has them (render/surface_detail.hpp).
        const surface_detail::Scope detail(lit && !projected);
        if (visual.immediate) {
            render::DrawMeshImmediate(visual.vertices,
                                   std::span<const uint32_t>(visual.indices).subspan(strip.first_index, index_count),
                                   constants, binding, strip_state, &transform);
        } else {
            render::DrawMesh(visual.mesh, strip.first_index, index_count, constants, binding, strip_state,
                          &transform);
        }
    }
    if (unkeyed) {
        render::SetInterpKey(0);
    }

    if (projected) {
        // The GS is left with the second pass's ALPHA, Cd - Cs.
        MGPortCurrent().alpha.bits.a = 2;
        MGPortCurrent().alpha.bits.b = 0;
        MGPortCurrent().alpha.bits.c = 2;
        MGPortCurrent().alpha.bits.d = 1;
        MGPortCurrent().alpha.bits.fix = 0x80;
    }
}

Draw3DIdentityScope::Draw3DIdentityScope(const void *object, float teleport_distance, bool blend_vertices)
    : key(gfx::CurrentInterpKey()), no_interpolation(gfx::CurrentNoInterpolation()) {
    render::SetInterpKey(reinterpret_cast<uintptr_t>(object), false, teleport_distance, blend_vertices);
}

Draw3DIdentityScope::~Draw3DIdentityScope() {
    render::SetInterpKey(key, no_interpolation);
}

namespace {
bool g_light = false; // game thread
} // namespace

Draw3DLightScope::Draw3DLightScope(bool light) : previous(g_light) {
    g_light = light;
}

Draw3DLightScope::~Draw3DLightScope() {
    g_light = previous;
}

bool Draw3DIsLight() {
    return g_light;
}

namespace {
bool g_self_lit = false; // game thread
} // namespace

Draw3DSelfLitScope::Draw3DSelfLitScope(bool self_lit) : previous(g_self_lit) {
    g_self_lit = self_lit;
}

Draw3DSelfLitScope::~Draw3DSelfLitScope() {
    g_self_lit = previous;
}

bool Draw3DSelfLit() {
    return g_self_lit;
}

} // namespace dc::render
