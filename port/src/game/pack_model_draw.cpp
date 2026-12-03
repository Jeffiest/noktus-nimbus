#include "pack_model_draw.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <memory>
#include <print>
#include <string>
#include <string_view>
#include <utility>

#include "framevu1.hpp"
#include "render/draw3d.hpp"
#include "render/renderer_calls.hpp"
#include "render/texture_registry.hpp"
#include "render/types.hpp"
#include "renderinfo.hpp"
#include "texture.hpp"

namespace dc::game::pack_model_draw {

using render::PortDecodedTexture;
using render::PortReleaseKey;
using render::PortTextureOwner;
using render::PortCreateTexture;

namespace {

using data::pack_models::Matrix;
using data::pack_models::Model;

constexpr Matrix kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

// Set as the game exits: the visuals holding what's made here outlive the texture registry and the renderer then, so nothing is let go.
std::atomic<bool> g_exiting = false;

// DC_PACK_MODELS_TRACE=1: which frames draw which of a pack's meshes, and each frame's first draw.
bool Tracing() {
    static const bool tracing = [] {
        const char *value = std::getenv("DC_PACK_MODELS_TRACE");
        return value != nullptr && std::string_view(value) == "1";
    }();
    return tracing;
}

// The pack's own pictures, made once for the model and gone with the last of its frames' pieces.
struct Pictures {
    std::vector<unsigned> keys; // by picture, 0 for one the game's texture stands for
    ~Pictures() {
        if (g_exiting) {
            return;
        }
        for (const unsigned key : keys) {
            if (key != 0) {
                PortReleaseKey(key);
            }
        }
    }
};

// One of the pack's meshes, built as the game builds a visual, and the frames its skin's joints are.
struct Piece {
    render::Draw3DVisual     visual;
    std::vector<std::size_t> joints;
    Piece() = default;
    Piece(const Piece &) = delete;
    Piece &operator=(const Piece &) = delete;
    ~Piece() {
        if (!g_exiting) {
            render::Draw3DReleaseVisual(visual);
        }
    }
};

class Replacement final : public render::Draw3DReplacement {
public:
    Replacement(CFrameVu1 *frames, std::shared_ptr<const Model> model, std::shared_ptr<const Pictures> pictures, std::string frame)
        : frames_(frames), model_(std::move(model)), pictures_(std::move(pictures)), frame_(std::move(frame)) {}

    std::vector<std::unique_ptr<Piece>> pieces;
    std::vector<std::size_t>            own_meshes; // the pack's meshes on this frame's own node, unskinned, for LoneMesh
    bool                                own_skinned = false;

    const Model                    &model() const { return *model_; }
    const Pictures                 &pictures() const { return *pictures_; }
    const std::string              &frame() const { return frame_; }

    void Draw(const float model[4][4], const RenderInfo &info, int program) const override {
        if (Tracing() && !drawn_.exchange(true)) {
            std::println(stderr, "pack models: {} frame {} draws {} pieces", model_->file, frame_, pieces.size());
        }
        Matrix drawing{};
        std::memcpy(drawing.data(), model, sizeof(drawing));
        const std::optional<Matrix> back = data::pack_models::Inverse(drawing);
        for (const std::unique_ptr<Piece> &piece : pieces) {
            if (!piece->joints.empty()) {
                if (!back) {
                    continue;
                }
                std::vector<render::Matrix4> joints;
                joints.reserve(piece->joints.size());
                for (const std::size_t frame : piece->joints) {
                    sceVu0FMATRIX world;
                    frames_[frame].GetLWMatrix(world);
                    Matrix at{};
                    std::memcpy(at.data(), world, sizeof(at));
                    joints.push_back(data::pack_models::Multiply(*back, at));
                }
                render::PoseMesh(piece->visual.mesh, joints);
            }
            render::Draw3DDrawVisual(piece->visual, model, info, program);
        }
    }

private:
    CFrameVu1                      *frames_;
    std::shared_ptr<const Model>    model_;
    std::shared_ptr<const Pictures> pictures_;
    std::string                     frame_;
    mutable std::atomic<bool>       drawn_ = false;
};

std::uint8_t ColourByte(float value) {
    const float scaled = value * 128.0f; // the game's 0x80 is the art's own brightness
    return scaled <= 0.0f ? 0 : scaled >= 255.0f ? 255 : static_cast<std::uint8_t>(scaled + 0.5f);
}

std::array<float, 3> Place(const Matrix &m, const std::array<float, 3> &p) {
    return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
            m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}

std::array<float, 3> Turn(const Matrix &m, const std::array<float, 3> &n) {
    const std::array<float, 3> out = {m[0] * n[0] + m[4] * n[1] + m[8] * n[2], m[1] * n[0] + m[5] * n[1] + m[9] * n[2],
                                      m[2] * n[0] + m[6] * n[1] + m[10] * n[2]};
    const float length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    return length > 1e-20f ? std::array<float, 3>{out[0] / length, out[1] / length, out[2] / length} : n;
}

// Each node's place at rest in the model, from its parents'.
std::vector<Matrix> RestWorlds(const Model &model) {
    std::vector<Matrix> worlds(model.nodes.size(), kIdentity);
    std::vector<bool>   done(model.nodes.size(), false);
    const auto          place = [&](auto &self, std::size_t n, int depth) -> const Matrix & {
        if (!done[n]) {
            const int parent = model.nodes[n].parent;
            worlds[n] = parent >= 0 && depth < 256 ? data::pack_models::Multiply(self(self, static_cast<std::size_t>(parent), depth + 1), model.nodes[n].local)
                                                   : model.nodes[n].local;
            done[n] = true;
        }
        return worlds[n];
    };
    for (std::size_t n = 0; n < model.nodes.size(); n++) {
        place(place, n, 0);
    }
    return worlds;
}

enum class Kind { Rigid, Skinned, Carried };

// A game texture's coordinates as the game scales them (visualvu1.cpp's UvScale): to its own size from the power of two the GS samples.
void UvScale(const render::Draw3DStrip &strip, float &su, float &sv) {
    su = 1.0f;
    sv = 1.0f;
    if (strip.texture < 0) {
        return;
    }
    CTexture  *texture = TexManager.GetTexture(strip.texture);
    const auto tw = static_cast<unsigned>((strip.tex0 >> 26) & 0xF);
    const auto th = static_cast<unsigned>((strip.tex0 >> 30) & 0xF);
    if (texture->width > 0) {
        su = static_cast<float>(1u << tw) / static_cast<float>(texture->width);
    }
    if (texture->height > 0) {
        sv = static_cast<float>(1u << th) / static_cast<float>(texture->height);
    }
}

std::unique_ptr<Piece> Build(const Model &model, std::size_t m, Kind kind, const std::vector<Matrix> &rest, const Pictures &pictures,
                             CFrameVu1 *frames, std::size_t frame_count) {
    const data::pack_models::Mesh &mesh = model.meshes[m];
    auto                           piece = std::make_unique<Piece>();
    render::Draw3DVisual          &visual = piece->visual;
    std::vector<render::Matrix4>   binds;
    std::vector<render::SkinWeights> weights;
    // Carried: the mesh in the model's space at rest, bound wholly to the frame nearest above its node.
    Matrix                         carry = kIdentity;
    if (kind == Kind::Skinned) {
        const data::pack_models::Skin &skin = model.skins[*mesh.skin];
        piece->joints = skin.frames;
        binds.assign(skin.inverse_binds.begin(), skin.inverse_binds.end());
    } else if (kind == Kind::Carried) {
        carry = rest[mesh.node];
        int above = static_cast<int>(mesh.node);
        while (above >= 0 && !model.nodes[static_cast<std::size_t>(above)].frame) {
            above = model.nodes[static_cast<std::size_t>(above)].parent;
        }
        piece->joints = {above >= 0 ? *model.nodes[static_cast<std::size_t>(above)].frame : 0};
        binds = {above >= 0 ? data::pack_models::Inverse(rest[static_cast<std::size_t>(above)]).value_or(kIdentity) : kIdentity};
    }
    for (const data::pack_models::Primitive &primitive : mesh.primitives) {
        render::Draw3DStrip strip;
        float               su = 1.0f;
        float               sv = 1.0f;
        if (primitive.material && *primitive.material < model.materials.size()) {
            const data::pack_models::Material &material = model.materials[*primitive.material];
            strip.look = material.look;
            for (int c = 0; c < 4; c++) {
                strip.diffuse[c] = material.colour[c];
                strip.ambient[c] = material.colour[c];
            }
            if (material.picture) {
                const data::pack_models::Picture &picture = model.pictures[*material.picture];
                if (picture.game_texture) {
                    std::string name = *picture.game_texture;
                    const int   handle = TexManager.GetTextureHandle(name.data(), -1);
                    if (handle >= 0) {
                        strip.texture = handle;
                        strip.texture_name = TexManager.GetTexture(handle)->name;
                        strip.tex0 = TexManager.GetTexture(handle)->tex0;
                        strip.tex1 = TexManager.GetTexture(handle)->tex1;
                        UvScale(strip, su, sv);
                    }
                } else if (pictures.keys[*material.picture] != 0) {
                    strip.own_texture = true;
                    strip.tex0 = static_cast<u_long>(pictures.keys[*material.picture]) | (1ull << 34); // TCC: its alpha counts
                }
            }
        }
        const auto first = static_cast<std::uint32_t>(visual.vertices.size());
        // Occlusion from the shape where the pack's model keeps it; open for the primitives without, once any has it.
        if (!primitive.occlusion.empty() || !visual.occlusion.empty()) {
            visual.occlusion.resize(first, 1.0f);
            if (primitive.occlusion.empty()) {
                visual.occlusion.resize(first + primitive.positions.size(), 1.0f);
            } else {
                visual.occlusion.insert(visual.occlusion.end(), primitive.occlusion.begin(), primitive.occlusion.end());
            }
        }
        for (std::size_t v = 0; v < primitive.positions.size(); v++) {
            render::Vertex3D vertex = {};
            const auto       position = kind == Kind::Carried ? Place(carry, primitive.positions[v]) : primitive.positions[v];
            const auto       normal = kind == Kind::Carried ? Turn(carry, primitive.normals[v]) : primitive.normals[v];
            std::memcpy(vertex.position, position.data(), sizeof(vertex.position));
            std::memcpy(vertex.normal, normal.data(), sizeof(vertex.normal));
            vertex.uv[0] = primitive.uvs[v][0] * su;
            vertex.uv[1] = primitive.uvs[v][1] * sv;
            for (int c = 0; c < 4; c++) {
                vertex.color[c] = primitive.colours.empty() ? 0x80 : ColourByte(primitive.colours[v][static_cast<std::size_t>(c)]);
            }
            visual.vertices.push_back(vertex);
            if (kind == Kind::Skinned) {
                render::SkinWeights weight;
                weight.joints = primitive.joints[v];
                weight.weights = primitive.weights[v];
                weights.push_back(weight);
            } else if (kind == Kind::Carried) {
                render::SkinWeights weight;
                weight.weights[0] = 1.0f;
                weights.push_back(weight);
            }
        }
        visual.vertex_colour = visual.vertex_colour || !primitive.colours.empty();
        strip.first_index = static_cast<std::uint32_t>(visual.indices.size());
        for (const std::uint32_t index : primitive.indices) {
            visual.indices.push_back(first + index);
        }
        strip.index_count = static_cast<std::uint32_t>(primitive.indices.size());
        visual.strips.push_back(std::move(strip));
    }
    visual.cache_strip_runs_on_finish = true;
    visual.keep_indices = !piece->joints.empty();
    render::Draw3DFinishVisual(visual);
    if (!piece->joints.empty()) {
        // Joints interpolate about their parents between ticks: each joint's frame's parent, where that is a joint too.
        std::vector<std::int32_t> parents;
        for (const std::size_t frame : piece->joints) {
            std::int32_t parent = -1;
            const CFrame *above = frames[frame].reference == 0 ? frames[frame].parent : nullptr;
            for (std::size_t j = 0; above != nullptr && j < piece->joints.size(); j++) {
                if (piece->joints[j] < frame_count && static_cast<const CFrame *>(&frames[piece->joints[j]]) == above) {
                    parent = static_cast<std::int32_t>(j);
                    break;
                }
            }
            parents.push_back(parent);
        }
        if (!render::SkinMesh(visual.mesh, visual.vertices, visual.kept_indices, weights, binds, parents)) {
            std::println(stderr, "datapacks: {}: a mesh can't be skinned; it's left out", model.file);
            render::Draw3DReleaseVisual(visual);
            visual.strips.clear();
            piece->joints.clear();
        }
    }
    return piece;
}

} // namespace

std::optional<FrameMesh> LoneMesh(const void *block) {
    const render::Draw3DVisual *visual = render::Draw3DFindVisual(block);
    if (visual == nullptr || !visual->replacement) {
        return std::nullopt;
    }
    const auto *replacement = dynamic_cast<const Replacement *>(visual->replacement.get());
    if (replacement == nullptr || (replacement->own_meshes.empty() && !replacement->own_skinned)) {
        return std::nullopt;
    }
    const Model &model = replacement->model();
    FrameMesh    found;
    found.file = model.file;
    found.frame = replacement->frame();
    found.drawing = visual->replacement;
    if (replacement->own_meshes.size() != 1 || replacement->own_skinned ||
        model.meshes[replacement->own_meshes.front()].primitives.size() != 1) {
        return found;
    }
    const data::pack_models::Primitive &primitive = model.meshes[replacement->own_meshes.front()].primitives.front();
    found.lone = true;
    found.positions = primitive.positions;
    found.uvs = primitive.uvs;
    found.indices = primitive.indices;
    if (primitive.material && *primitive.material < model.materials.size()) {
        const data::pack_models::Material &material = model.materials[*primitive.material];
        found.colour = material.colour;
        if (material.picture) {
            found.picture = true;
            if (model.pictures[*material.picture].game_texture) {
                found.game_texture = model.pictures[*material.picture].game_texture;
            } else {
                found.own_texture = replacement->pictures().keys[*material.picture];
            }
        }
    }
    return found;
}

void Attach(const data::pack_models::Identity &identity, CFrameVu1 *frames, std::span<const std::string> names,
            std::span<const std::vector<const void *>> blocks) {
    const std::shared_ptr<const Model> model = data::pack_models::Find(identity, names);
    if (!model || frames == nullptr) {
        return;
    }
    // Registered after the registry and the visuals' table were made, so it runs before either is destroyed.
    static const bool registered = [] { return std::atexit([] { g_exiting = true; }) == 0; }();
    (void)registered;
    const auto first_mesh = std::ranges::find_if(blocks, [](const std::vector<const void *> &list) { return !list.empty(); });
    if (first_mesh == blocks.end()) {
        return;
    }
    const auto root = static_cast<std::size_t>(first_mesh - blocks.begin());

    auto pictures = std::make_shared<Pictures>();
    for (const data::pack_models::Picture &picture : model->pictures) {
        unsigned key = 0;
        if (!picture.game_texture) {
            PortDecodedTexture decoded;
            decoded.width = picture.width;
            decoded.height = picture.height;
            decoded.format = gfx::TextureFormat::Rgba8;
            decoded.has_alpha = true;
            decoded.levels.push_back(picture.rgba);
            key = PortCreateTexture(decoded, PortTextureOwner::Other, nullptr);
        }
        pictures->keys.push_back(key);
    }

    const std::vector<Matrix> rest = RestWorlds(*model);
    std::vector<std::shared_ptr<Replacement>> replacements(blocks.size());
    for (std::size_t f = 0; f < blocks.size(); f++) {
        if (!blocks[f].empty()) {
            replacements[f] = std::make_shared<Replacement>(frames, model, pictures, names[f]);
        }
    }
    for (std::size_t m = 0; m < model->meshes.size(); m++) {
        const data::pack_models::Mesh &mesh = model->meshes[m];
        const std::optional<std::size_t> frame = model->nodes[mesh.node].frame;
        const bool                       own = frame && *frame < blocks.size() && !blocks[*frame].empty();
        const Kind kind = mesh.skin ? Kind::Skinned : (own ? Kind::Rigid : Kind::Carried);
        replacements[own ? *frame : root]->pieces.push_back(Build(*model, m, kind, rest, *pictures, frames, blocks.size()));
        if (own) {
            if (kind == Kind::Rigid) {
                replacements[*frame]->own_meshes.push_back(m);
            } else {
                replacements[*frame]->own_skinned = true;
            }
        }
    }
    for (std::size_t f = 0; f < blocks.size(); f++) {
        std::size_t found = 0;
        for (const void *block : blocks[f]) {
            if (render::Draw3DVisual *visual = render::Draw3DFindVisual(block)) {
                visual->replacement = replacements[f];
                found++;
            }
        }
        if (Tracing() && !blocks[f].empty()) {
            std::println(stderr, "pack models: {} frame {}: {} pieces on {} of {} blocks", model->file, names[f], replacements[f]->pieces.size(), found,
                         blocks[f].size());
        }
    }
    std::println(stderr, "datapacks: {}: drawn as {} ({} meshes)", model->file, identity.path, model->meshes.size());
}

} // namespace dc::game::pack_model_draw
