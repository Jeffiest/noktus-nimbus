#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "data/model_meshes.hpp"
#include "dataalloc.hpp"
#include "dataset.hpp"
#include "mathutil.hpp"
#include "mdt.hpp"
#include "model_data.hpp"
#include "mglib.hpp"
#include "platform/load_work_profile.hpp"
#include "render/draw3d.hpp"
#include "render/renderer_calls.hpp"
#include "render/types.hpp"
#include "renderinfo.hpp"
#include "gameutil.hpp"
#include "morph_draw.hpp"
#include "skin_draw.hpp"
#include "texture.hpp"
#include "tim2.hpp"
#include "visual.hpp"
#include "vu0_ops.hpp"

namespace dc::game {

using namespace dc::render;

namespace {

// Rounds a texture dimension up to the next power of two and gives its exponent.
int CeilLog2(int size) {
    int log2 = 0;

    for (int rest = size; rest >= 2; rest >>= 1) {
        log2++;
    }

    if (size != (1 << log2)) {
        log2++;
    }

    return log2;
}

int SetShadowData(u_int *packet, float (*matrix)[4]) {
    packet[0] = 0;
    packet[1] = 0;
    packet[2] = 0;
    packet[3] = 0x6C080029;
    packet[4] = 0x8001;
    packet[5] = 0x102E8000;
    packet[6] = 0xE;
    packet[7] = 0;
    packet[8] = 0x68;
    packet[9] = 0x80;
    packet[10] = 0x42;
    packet[11] = 0;
    packet[12] = 0x8001;
    packet[13] = 0x102E8000;
    packet[14] = 0xE;
    packet[15] = 0;
    packet[16] = 0x62;
    packet[17] = 0x80;
    packet[18] = 0x42;
    packet[19] = 0;

    auto       *quads = reinterpret_cast<u_long128 *>(packet);
    const auto *rows = reinterpret_cast<const u_long128 *>(matrix);
    quads[5] = rows[0];
    quads[6] = rows[1];
    quads[7] = rows[2];
    quads[8] = rows[3];
    return 0x24;
}

int SetMaterial(u_int *packet, MDT_MATERIAL *material) {
    if (material == nullptr) {
        return 0x14;
    }

    packet[0] = 0;
    packet[1] = 0;
    packet[2] = 0;
    packet[3] = 0x6C040025;
    u_int last_row[4] = {3, 0, 0, 0};
    auto *quads = reinterpret_cast<u_long128 *>(packet);
    quads[1] = *reinterpret_cast<u_long128 *>(material->diffuse);
    quads[2] = *reinterpret_cast<u_long128 *>(material->ambient);
    quads[3] = *reinterpret_cast<u_long128 *>(material->specular);
    quads[4] = *reinterpret_cast<u_long128 *>(last_row);
    return 0x14;
}

int SetTEX0(u_int *packet, u_long tex0, u_long tex1) {
    packet[0] = 0;
    packet[1] = 0;
    packet[2] = 0;

    if (tex1 == 0) {
        tex1 = std::bit_cast<u_long>(mgTEX1Env);
    }

    if (tex1 != 0) {
        packet[3] = 0x50000003;
        packet[4] = 0x8002;
    } else {
        packet[3] = 0x50000002;
        packet[4] = 0x8001;
    }

    packet[5] = 0x10000000;
    packet[6] = 0xE;
    packet[7] = 0;

    packet[8] = static_cast<u_int>(tex0);
    packet[9] = static_cast<u_int>((tex0 >> 32) & 0xFFFFFFFF);
    packet[10] = SCE_GS_TEX0_1;
    packet[11] = 0;

    if (tex1 != 0) {
        packet[12] = static_cast<u_int>(tex1);
        packet[13] = static_cast<u_int>((tex1 >> 32) & 0xFFFFFFFF);
        packet[14] = SCE_GS_TEX1_1;
        packet[15] = 0;
        return 0x10;
    }

    return 0xC;
}

// Writes one vector-unit upload header followed by the gathered vertex streams and gives back
// its length in quadwords.
int SetVuData(int count, u_long128 *block, u_int *index, u_long128 *vertex, u_long128 *normal, u_long128 *uv, u_long128 *colour, int prim) {
    auto *words = reinterpret_cast<u_int *>(block);

    words[0] = count | 0x8000;
    words[1] = prim != 4 ? 0x302DC000 : 0x302E4000;
    words[2] = 0x412;
    words[3] = 0;
    words[4] = count;
    words[5] = prim;
    words[6] = colour != nullptr ? 0x100 : 0;

    const int vertex_start = 2;
    const int normal_start = vertex_start + count;
    const int uv_start = normal_start + count;
    const int colour_start = uv_start + count;
    int       next_index = 0;

    for (int out = 0; out < count; out++) {
        block[vertex_start + out] = vertex[index[next_index]];
        block[normal_start + out] = normal[index[next_index + 1]];
        block[uv_start + out] = uv[index[next_index + 2]];
        next_index += 3;

        if (colour != nullptr) {
            block[colour_start + out] = colour[index[next_index]];
            next_index++;
        }
    }

    if (colour != nullptr) {
        return count * 4 + 2;
    }

    return count * 3 + 2;
}

} // namespace

void SetTextureInfo(CTexture *tex, char *name, TM2_head *head) {
    auto     *picture = reinterpret_cast<TM2_picture *>(reinterpret_cast<u_char *>(head) + 16);
    const int width = head->image_width;
    const int height = head->image_height;
    int       bpp;
    int       psm = SCE_GS_PSMCT32;

    switch (head->image_type) {
        case TIM2_RGB16:
            psm = SCE_GS_PSMCT16;
            bpp = 2;
            break;
        case TIM2_RGB24:
            psm = SCE_GS_PSMCT24;
            bpp = 3;
            break;
        case TIM2_RGB32:
            bpp = 4;
            break;
        case TIM2_IDTEX4:
            psm = SCE_GS_PSMT4;
            bpp = 0;
            break;
        case TIM2_IDTEX8:
            psm = SCE_GS_PSMT8;
            bpp = 1;
            break;
    }

    u_char *image = reinterpret_cast<u_char *>(picture) + picture->header_size;
    u_char *clut = bpp < 2 ? image + picture->image_size : nullptr;

    std::array<u_char *, 4> mip{};

    if (picture->mipmap_count > 1) {
        u_char *next = image + picture->mipmap_size[0];

        for (int level = 1; std::cmp_less(level, picture->mipmap_count); level++) {
            mip[level] = next;
            next += picture->mipmap_size[level];
        }
    }

    const std::string_view source_name{name};
    std::ranges::copy(source_name, tex->name);
    tex->name[source_name.size()] = '\0';
    tex->width = width;
    tex->height = height;
    tex->bpp = bpp;
    tex->image[0] = reinterpret_cast<u_int *>(image);

    for (int level = 1; level < 4; level++) {
        tex->image[level] = reinterpret_cast<u_int *>(mip[level]);
    }

    tex->clut = reinterpret_cast<u_int *>(clut);

    const int width_log2 = CeilLog2(width);
    const int height_log2 = CeilLog2(height);
    const int buffer_width = std::max(width >> 6, 1);

    if (tex->bpp > 1) {
        tex->tex0 = SCE_GS_SET_TEX0(0, buffer_width, psm, width_log2, height_log2, 1, 0, 0, 0, 0, 0, 0);
    } else {
        tex->tex0 = SCE_GS_SET_TEX0(0, buffer_width, psm, width_log2, height_log2, 1, 0, 0, 0, 0, 0, 1);
    }
}

void SetTextureInfo(CTexture *tex, char *name, u_char *buffer) {
    auto                *head = reinterpret_cast<IMG_head *>(buffer);
    std::span<IMG_entry> entries{reinterpret_cast<IMG_entry *>(head + 1), head->pictures};

    for (IMG_entry &entry : entries) {
        if (name != nullptr && name[0] != '\0' && std::string_view{entry.name} != std::string_view{name}) {
            continue;
        }

        SetTextureInfo(tex, entry.name, reinterpret_cast<TM2_head *>(buffer + entry.offset));
    }
}

void CVisual::Initialize() {
    unk_00 = 0;
    unk_04 = 0;
}

CVisual::CVisual() {
    Initialize();
}

int CVisualVu1::RemakeData(unsigned int * /*data*/) {
    return 0;
}

namespace {

float InverseLength(float *vector) {
    return vu0::Rsqrt(1.0f, vu0::LengthSquared(vector));
}

} // namespace

int CVisualVu1::DrawVu1(sceVif1Packet * /*packet*/, float (*matrix)[4], RenderInfo *info, VU1_PROGRAM program,
                        u_long128 *draw_state, int unknown1, int unknown2) {
    return CVisualVu1::DrawVu1(static_cast<u_int *>(nullptr), matrix, info, program, draw_state, unknown1, unknown2);
}

void CVisualVu1::Initialize() {
    CVisual::Initialize();
    vu_data = nullptr;
    vu_size = 0;
    unk_00 = 0;
    unk_04 = 0;
}

CVisualVu1::CVisualVu1() {
    Initialize();
}

void CVisualMDTVu1::SetModelData(ModelData *model) {
    this->model = model;
}

ModelData *CVisualMDTVu1::GetModelData() {
    return model;
}

void CVisualMDTVu1::Initialize() {
    CVisualVu1::Initialize();
    copy_on_draw = false;
    model = nullptr;
    vu_data_buffer[1] = nullptr;
    vu_data_buffer[0] = nullptr;
}

CVisualMDTVu1::CVisualMDTVu1() {
    CVisualMDTVu1::Initialize();
}

namespace {

struct MdtView {
    const ModelData *model;
    u_int      *strip;
    int         strips;
    float (*vertex)[4];
    float (*normal)[4];
    float (*uv)[4];
    float (*colour)[4];
    MDT_MATERIAL *materials;
    int           stride;
};

MdtView View(const ModelData *model) {
    MdtView view = {};
    view.model = model;
    view.vertex = model->vertex;
    view.normal = model->normal;
    view.uv = model->uv;
    view.colour = model->colour;
    view.stride = model->corner_words;
    view.materials = model->materials;
    view.strips = model->strip_count;
    view.strip = model->strips;
    return view;
}

uint8_t ColourByte(float value) {
    const float scaled = value * 128.0f;
    if (scaled <= 0.0f) {
        return 0;
    }
    if (scaled >= 255.0f) {
        return 255;
    }
    return static_cast<uint8_t>(scaled + 0.5f);
}

void TakeMaterial(Draw3DStrip &strip, const MDT_MATERIAL &material) {
    std::memcpy(strip.diffuse, material.diffuse, sizeof(strip.diffuse));
    std::memcpy(strip.ambient, material.ambient, sizeof(strip.ambient));
    std::memcpy(strip.specular, material.specular, sizeof(strip.specular));
}

// VU1 took normalised STQ, and the GS scales S and T by 2^TW and 2^TH; the renderer normalises to
// the texture's own size, which only differs for a texture that is not a power of two.
void UvScale(const Draw3DStrip &strip, float &su, float &sv) {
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

struct TextureRun {
    uint32_t first_vertex;
    uint32_t count;
    int      texture;
};

struct GroundFace {
    std::array<uint32_t, 3> vertices;
    size_t                  strip;
    bool                    grassy;
};

bool SamePosition(const render::Vertex3D &a, const render::Vertex3D &b) {
    float distance = 0.0f;
    for (int axis = 0; axis < 3; axis++) {
        float difference = a.position[axis] - b.position[axis];
        distance += difference * difference;
    }
    return distance < 0.0004f;
}

float GroundAltitude(const render::Vertex3D &a, const render::Vertex3D &b, const render::Vertex3D &c) {
    float dx = b.position[0] - a.position[0];
    float dz = b.position[2] - a.position[2];
    float length = std::sqrt(dx * dx + dz * dz);
    if (length < 0.001f) {
        return 0.0f;
    }
    return std::fabs(dx * (c.position[2] - a.position[2]) - dz * (c.position[0] - a.position[0])) / length;
}

void GroundUvAt(const std::array<render::Vertex3D, 3> &source, const float position[3], float uv[2]) {
    float ax = source[1].position[0] - source[0].position[0];
    float az = source[1].position[2] - source[0].position[2];
    float bx = source[2].position[0] - source[0].position[0];
    float bz = source[2].position[2] - source[0].position[2];
    float px = position[0] - source[0].position[0];
    float pz = position[2] - source[0].position[2];
    float determinant = ax * bz - az * bx;
    if (std::fabs(determinant) < 0.000001f) {
        uv[0] = source[0].uv[0];
        uv[1] = source[0].uv[1];
        return;
    }
    float u = (px * bz - pz * bx) / determinant;
    float v = (ax * pz - az * px) / determinant;
    for (int axis = 0; axis < 2; axis++) {
        uv[axis] = source[0].uv[axis] + u * (source[1].uv[axis] - source[0].uv[axis]) +
                   v * (source[2].uv[axis] - source[0].uv[axis]);
    }
}

// Draw each ground texture a short distance into its neighbour at a fading opacity. The two
// half-opacity edges meet without a hard material boundary while the original art stays intact.
void AddGroundTransition(Draw3DVisual &visual, const GroundFace &target_face, const GroundFace &source_face,
                         int edge_a, int edge_b) {
    std::array<render::Vertex3D, 3> target = {};
    std::array<render::Vertex3D, 3> source = {};
    for (int i = 0; i < 3; i++) {
        target[i] = visual.vertices[target_face.vertices[i]];
        source[i] = visual.vertices[source_face.vertices[i]];
    }

    for (int edge = 0; edge < 3; edge++) {
        int next = (edge + 1) % 3;
        if ((edge == edge_a && next == edge_b) || (edge == edge_b && next == edge_a)) {
            edge_a = edge;
            edge_b = next;
            break;
        }
    }
    int   third = 3 - edge_a - edge_b;
    float altitude = GroundAltitude(target[edge_a], target[edge_b], target[third]);
    if (altitude < 0.01f) {
        return;
    }
    float                        fraction = std::min(4.0f / altitude, 0.25f);
    std::array<render::Vertex3D, 4> band = {target[edge_a], target[edge_b], target[edge_b], target[edge_a]};
    for (int axis = 0; axis < 3; axis++) {
        band[2].position[axis] += fraction * (target[third].position[axis] - band[2].position[axis]);
        band[3].position[axis] += fraction * (target[third].position[axis] - band[3].position[axis]);
    }
    for (size_t i = 0; i < band.size(); i++) {
        render::Vertex3D &vertex = band[i];
        GroundUvAt(source, vertex.position, vertex.uv);
        vertex.position[1] += 0.02f;
        vertex.color[0] = 0x80;
        vertex.color[1] = 0x80;
        vertex.color[2] = 0x80;
        vertex.color[3] = i < 2 ? 0x40 : 0;
    }

    const auto first_vertex = static_cast<uint32_t>(visual.vertices.size());
    visual.vertices.insert(visual.vertices.end(), band.begin(), band.end());
    Draw3DStrip strip = visual.strips[source_face.strip];
    strip.first_index = static_cast<uint32_t>(visual.indices.size());
    strip.index_count = 6;
    strip.ground_transition = true;
    visual.indices.insert(visual.indices.end(), {first_vertex, first_vertex + 1, first_vertex + 2,
                                                 first_vertex, first_vertex + 2, first_vertex + 3});
    visual.strips.push_back(strip);
    visual.vertex_colour = true;
}

void AddForestGroundTransitions(Draw3DVisual &visual) {
    std::vector<GroundFace> faces;
    size_t                  base_strips = visual.strips.size();
    for (size_t strip_no = 0; strip_no < base_strips; strip_no++) {
        const Draw3DStrip &strip = visual.strips[strip_no];
        if (strip.texture < 0) {
            continue;
        }
        const std::string_view name = TexManager.GetTexture(strip.texture)->name;
        const bool             grassy = name == "d02b05";
        if (!grassy && name != "d02b06") {
            continue;
        }
        for (uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count; i += 3) {
            GroundFace face = {
                .vertices = {visual.indices[i], visual.indices[i + 1], visual.indices[i + 2]},
                .strip = strip_no,
                .grassy = grassy
            };
            faces.push_back(face);
        }
    }

    for (size_t a = 0; a < faces.size(); a++) {
        for (size_t b = a + 1; b < faces.size(); b++) {
            if (faces[a].grassy == faces[b].grassy) {
                continue;
            }
            std::array<int, 2> first = {-1, -1};
            std::array<int, 2> second = {-1, -1};
            int                shared = 0;
            for (int va = 0; va < 3; va++) {
                for (int vb = 0; vb < 3; vb++) {
                    if (SamePosition(visual.vertices[faces[a].vertices[va]],
                                     visual.vertices[faces[b].vertices[vb]])) {
                        if (shared < 2) {
                            first[shared] = va;
                            second[shared] = vb;
                        }
                        shared++;
                    }
                }
            }
            if (shared == 2) {
                bool ground_edge = true;
                for (const int corner : first) {
                    const render::Vertex3D &vertex = visual.vertices[faces[a].vertices[corner]];
                    ground_edge = ground_edge && std::fabs(vertex.position[1]) < 1.5f &&
                                  vertex.normal[1] > 0.75f;
                }
                if (!ground_edge) {
                    continue;
                }
                AddGroundTransition(visual, faces[a], faces[b], first[0], first[1]);
                AddGroundTransition(visual, faces[b], faces[a], second[0], second[1]);
            }
        }
    }
}

void AddGroundBorderBand(Draw3DVisual &visual, const std::array<render::Vertex3D, 3> &face,
                         const Draw3DStrip &material, int edge_a, int edge_b, int soil_texture) {
    int   third = 3 - edge_a - edge_b;
    float altitude = GroundAltitude(face[edge_a], face[edge_b], face[third]);
    if (altitude < 0.01f) {
        return;
    }
    float                        fraction = std::min(1.0f / altitude, 0.25f);
    std::array<render::Vertex3D, 4> band = {face[edge_a], face[edge_b], face[edge_b], face[edge_a]};
    for (int axis = 0; axis < 3; axis++) {
        band[2].position[axis] += fraction * (face[third].position[axis] - band[2].position[axis]);
        band[3].position[axis] += fraction * (face[third].position[axis] - band[3].position[axis]);
    }
    for (size_t i = 0; i < band.size(); i++) {
        band[i].position[1] += 0.03f;
        band[i].color[0] = 0x80;
        band[i].color[1] = 0x80;
        band[i].color[2] = 0x80;
        band[i].color[3] = i < 2 ? 0x80 : 0;
    }

    const auto first_vertex = static_cast<uint32_t>(visual.vertices.size());
    visual.vertices.insert(visual.vertices.end(), band.begin(), band.end());
    Draw3DStrip     strip = material;
    const CTexture *soil = TexManager.GetTexture(soil_texture);
    strip.texture = soil_texture;
    strip.tex0 = soil->tex0;
    strip.tex1 = soil->tex1;
    strip.first_index = static_cast<uint32_t>(visual.indices.size());
    strip.index_count = 6;
    strip.ground_transition = true;
    strip.ground_world_uv = true;
    visual.indices.insert(visual.indices.end(), {first_vertex, first_vertex + 1, first_vertex + 2,
                                                 first_vertex, first_vertex + 2, first_vertex + 3});
    visual.strips.push_back(strip);
    visual.vertex_colour = true;
}

// Forest cells use different soil images at some matching outer edges. A shared world-space
// sample covers the edge itself and fades into each cell's original image a short way inward.
void AddForestGroundBorders(Draw3DVisual &visual) {
    std::string soil_name = "d02b04";
    const int   soil_texture = TexManager.GetTextureHandle(soil_name.data(), -1);
    if (soil_texture < 0) {
        return;
    }
    size_t base_strips = visual.strips.size();
    for (size_t strip_no = 0; strip_no < base_strips; strip_no++) {
        Draw3DStrip strip = visual.strips[strip_no];
        if (strip.texture < 0 || strip.ground_transition) {
            continue;
        }
        const std::string_view name = TexManager.GetTexture(strip.texture)->name;
        if (name != "d02b04" && name != "d02b05" && name != "d02b06") {
            continue;
        }
        for (uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count; i += 3) {
            std::array<render::Vertex3D, 3> face = {visual.vertices[visual.indices[i]],
                                                    visual.vertices[visual.indices[i + 1]],
                                                    visual.vertices[visual.indices[i + 2]]};
            for (int edge = 0; edge < 3; edge++) {
                int                  next = (edge + 1) % 3;
                const render::Vertex3D &a = face[edge];
                const render::Vertex3D &b = face[next];
                bool                 x_border = std::fabs(std::fabs(a.position[0]) - 80.0f) < 0.5f &&
                                                std::fabs(a.position[0] - b.position[0]) < 0.5f;
                bool                 z_border = std::fabs(std::fabs(a.position[2]) - 80.0f) < 0.5f &&
                                                std::fabs(a.position[2] - b.position[2]) < 0.5f;
                if ((x_border || z_border) && std::fabs(a.position[1]) < 2.0f &&
                    std::fabs(b.position[1]) < 2.0f && a.normal[1] > 0.6f && b.normal[1] > 0.6f) {
                    AddGroundBorderBand(visual, face, strip, edge, next, soil_texture);
                }
            }
        }
    }
}

// The models map a texture that tiles from one texel inside its near edge to two inside its far
// one (1 to size - 2), so the GS's clamp never filters past an edge. Where two such panels meet,
// the texels left out are a step in the picture: the title's sky dome repeats its clouds every
// quarter turn and shows the joints. A texture whose coordinates span exactly that range along an
// axis is given edge to edge along it, texel centre to texel centre, which is where it tiles.
void SpanWholeTexture(Draw3DVisual &visual, std::span<const TextureRun> runs) {
    for (size_t r = 0; r < runs.size(); r++) {
        int texture = runs[r].texture;
        if (texture < 0) {
            continue;
        }
        bool earlier = false;
        for (size_t k = 0; k < r; k++) {
            earlier = earlier || runs[k].texture == texture;
        }
        if (earlier) {
            continue;
        }
        const CTexture            *info = TexManager.GetTexture(texture);
        const std::array<float, 2> size = {static_cast<float>(info->width), static_cast<float>(info->height)};
        std::array<float, 2>       low = {INFINITY, INFINITY};
        std::array<float, 2>       high = {-INFINITY, -INFINITY};
        for (const TextureRun &run : runs) {
            if (run.texture != texture) {
                continue;
            }
            for (uint32_t i = run.first_vertex; i < run.first_vertex + run.count; i++) {
                for (int axis = 0; axis < 2; axis++) {
                    low[axis] = std::min(low[axis], visual.vertices[i].uv[axis] * size[axis]);
                    high[axis] = std::max(high[axis], visual.vertices[i].uv[axis] * size[axis]);
                }
            }
        }
        for (int axis = 0; axis < 2; axis++) {
            if (size[axis] < 8.0f || std::fabs(low[axis] - 1.0f) > 0.01f ||
                std::fabs(high[axis] - (size[axis] - 2.0f)) > 0.01f) {
                continue;
            }
            const float scale = (size[axis] - 1.0f) / (size[axis] - 3.0f);
            for (const TextureRun &run : runs) {
                if (run.texture != texture) {
                    continue;
                }
                for (uint32_t i = run.first_vertex; i < run.first_vertex + run.count; i++) {
                    float &uv = visual.vertices[i].uv[axis];
                    uv = ((uv * size[axis] - 1.0f) * scale + 0.5f) / size[axis];
                }
            }
        }
    }
}

void BuildFromMdt(Draw3DVisual &visual, const MdtView &view, std::vector<TextureRun> &runs);
bool BuildFromGltf(Draw3DVisual &visual, const MdtView &view, const data::model_meshes::Mesh &mesh, std::vector<TextureRun> &runs);
void FinishBuild(Draw3DVisual &visual, std::span<const TextureRun> runs);
void TakeStripMaterial(Draw3DStrip &current, MDT_MATERIAL &entry);

} // namespace

const data::model_meshes::Look *VisualLook(const void *visual) {
    return visual != nullptr ? render::Draw3DVisualLook(static_cast<const CVisualVu1 *>(visual)->vu_data) : nullptr;
}

int CVisualVu1::DrawVu1(u_int * /*packet*/, float (*matrix)[4], RenderInfo *info, VU1_PROGRAM program,
                        u_long128 * /*draw_state*/, int /*unknown1*/, int /*unknown2*/) {
    if (vu_data == nullptr || vu_size == 0) {
        return 0;
    }
    if (const Draw3DVisual *visual = Draw3DFindVisual(vu_data)) {
        Draw3DDrawVisual(*visual, matrix, *info, program);
    }
    return 0;
}

// The model's glTF mesh where the data has one for its key (data/model_meshes.hpp; not with DC_GLTF_MODELS=0). Otherwise every
// {v, n, uv[, colour]} entry of a strip becomes one vertex; strips (GS prim 4) become lists wound as their first triangle, other prims
// are lists already. A strip whose material is -1 keeps the previous strip's material and texture, as VU1's memory did.
int CVisualVu1::CreateVUdata(u_int *block, const ModelData *model) {
    const dc::platform::load_profile::Span profile(dc::platform::load_profile::Kind::Visual);
    vu_data = block;
    vu_size = kDraw3DBlockQuads;
    Draw3DVisual &visual = Draw3DRegisterVisual(block, false);
    MdtView       view = View(model);
    visual.vertex_colour = view.colour != nullptr;

    std::vector<TextureRun> runs;
    const std::shared_ptr<const data::model_meshes::Mesh> gltf = data::model_meshes::On() ? data::model_meshes::FindByKey(model->mesh_key) : nullptr;
    const bool                                            from_gltf = gltf && BuildFromGltf(visual, view, *gltf, runs);
    if (!from_gltf) {
        BuildFromMdt(visual, view, runs);
    }
    if (data::model_meshes::Checking()) {
        static std::size_t drawn[2] = {0, 0};
        drawn[from_gltf ? 1 : 0]++;
        if (!from_gltf) {
            std::println(stderr, "gltf models check: an MDT of {} vertices is drawn from its MDT: {}", view.model->vertex_num,
                         gltf ? "its glTF doesn't fit it" : "the data has no glTF for it");
        }
        if ((drawn[0] + drawn[1]) % 100 == 0) {
            std::println(stderr, "gltf models check: {} models drawn from their glTF, {} from their MDT", drawn[1], drawn[0]);
        }
    }
    FinishBuild(visual, runs);
    return vu_size;
}

namespace {

// One vertex for every {v, n, uv[, colour]} entry of a strip, as retail's VU1 data had them.
void BuildFromMdt(Draw3DVisual &visual, const MdtView &view, std::vector<TextureRun> &runs) {
    Draw3DStrip             current;
    u_int                  *index = view.strip;
    for (int s = 0; s < view.strips; s++) {
        uint32_t count = index[1];
        u_int    prim = index[0];
        int      material = static_cast<int>(index[2]);
        index += 3;

        if (material != -1) {
            TakeStripMaterial(current, view.materials[material]);
        }

        float su = 1.0f;
        float sv = 1.0f;
        UvScale(current, su, sv);
        const auto first_vertex = static_cast<uint32_t>(visual.vertices.size());
        for (uint32_t i = 0; i < count; i++, index += view.stride) {
            render::Vertex3D vertex = {};
            std::memcpy(vertex.position, view.vertex[index[0]], sizeof(vertex.position));
            std::memcpy(vertex.normal, view.normal[index[1]], sizeof(vertex.normal));
            vertex.uv[0] = view.uv[index[2]][0] * su;
            vertex.uv[1] = view.uv[index[2]][1] * sv;
            for (int c = 0; c < 4; c++) {
                vertex.color[c] = view.colour ? ColourByte(view.colour[index[3]][c]) : 0x80;
            }
            visual.vertices.push_back(vertex);
        }
        runs.push_back({.first_vertex = first_vertex, .count = count, .texture = current.texture});

        Draw3DStrip strip = current;
        strip.first_index = static_cast<uint32_t>(visual.indices.size());
        if (prim == 4) {
            Draw3DStripToList(visual.indices, first_vertex, count);
        } else {
            for (uint32_t i = 0; i + 2 < count; i += 3) {
                visual.indices.insert(visual.indices.end(), {first_vertex + i, first_vertex + i + 1, first_vertex + i + 2});
            }
        }
        strip.index_count = static_cast<uint32_t>(visual.indices.size()) - strip.first_index;
        visual.strips.push_back(strip);
    }
}

// The draw state a material gives its strips, as the MDT path takes it.
void TakeStripMaterial(Draw3DStrip &current, MDT_MATERIAL &entry) {
    int handle = TexManager.GetTextureHandle(entry.texture, -1);
    current.texture = handle;
    current.texture_name = handle >= 0 ? TexManager.GetTexture(handle)->name : "";
    current.tex0 = TexManager.GetTexture(handle)->tex0;
    current.tex1 = TexManager.GetTexture(handle)->tex1;
    TakeMaterial(current, entry);
}

// The model's glTF mesh (data/model_meshes.hpp): its welded vertices, a strip for each run of a material, each vertex remembering the MDT
// entries the game rewrites it from. False, with nothing built, where the glTF doesn't fit the MDT in memory.
bool BuildFromGltf(Draw3DVisual &visual, const MdtView &view, const data::model_meshes::Mesh &mesh, std::vector<TextureRun> &runs) {
    const auto material_count = static_cast<uint32_t>(std::max(view.model->material_num, 0));
    if (mesh.colours.empty() != (view.colour == nullptr) ||
        std::ranges::any_of(mesh.runs, [&](const data::model_meshes::Run &run) { return run.material && *run.material >= material_count; })) {
        return false;
    }
    Draw3DStrip current;
    for (const data::model_meshes::Run &run : mesh.runs) {
        if (run.material) {
            TakeStripMaterial(current, view.materials[*run.material]);
        }
        float su = 1.0f;
        float sv = 1.0f;
        UvScale(current, su, sv);
        for (uint32_t v = run.first_vertex; v < run.first_vertex + run.vertex_count; v++) {
            render::Vertex3D vertex = {};
            std::memcpy(vertex.position, mesh.positions[v].data(), sizeof(vertex.position));
            std::memcpy(vertex.normal, mesh.normals[v].data(), sizeof(vertex.normal));
            vertex.uv[0] = mesh.uvs[v][0] * su;
            vertex.uv[1] = mesh.uvs[v][1] * sv;
            for (int c = 0; c < 4; c++) {
                vertex.color[c] = mesh.colours.empty() ? 0x80 : ColourByte(mesh.colours[v][c]);
            }
            visual.vertices.push_back(vertex);
            visual.mdt_sources.push_back({mesh.sources[v][0], mesh.sources[v][3]});
        }
        runs.push_back({.first_vertex = run.first_vertex, .count = run.vertex_count, .texture = current.texture});
        Draw3DStrip strip = current;
        strip.look = run.look;
        strip.first_index = static_cast<uint32_t>(visual.indices.size());
        visual.indices.insert(visual.indices.end(), run.indices.begin(), run.indices.end());
        strip.index_count = static_cast<uint32_t>(run.indices.size());
        visual.strips.push_back(strip);
        visual.mdt_materials.push_back(run.material ? static_cast<int32_t>(*run.material) : -1);
    }
    // Its vertices are the mesh's, in order: so is their occlusion (the ground's transitions and borders, added after, are open).
    visual.occlusion = mesh.occlusion;
    return true;
}

void FinishBuild(Draw3DVisual &visual, std::span<const TextureRun> runs) {
    SpanWholeTexture(visual, runs);
    AddForestGroundTransitions(visual);
    AddForestGroundBorders(visual);
    for (Draw3DStrip &strip : visual.strips) {
        if (strip.texture >= 0 && std::string_view(TexManager.GetTexture(strip.texture)->name) == "e04b01") {
            strip.ground_world_uv = true;
            strip.ground_uv_period = 100.0f;
            strip.ground_uv_flip_v = true;
        }
    }
    visual.cache_strip_runs_on_finish = true;
    visual.keep_indices = skin_draw::KeepingIndices();
    Draw3DFinishVisual(visual);
}

} // namespace

namespace {

// Each corner's joints and weights, from the model's vertex it was built from (skin_draw::VertexWeights).
// Each vertex as built, the MDT position it was made from: as its glTF says, or each strip corner's in turn.
std::vector<uint32_t> CornerPositions(const Draw3DVisual &visual, const MdtView &view) {
    std::vector<uint32_t> positions;
    if (!visual.mdt_sources.empty()) {
        for (const std::array<uint16_t, 2> &source : visual.mdt_sources) {
            positions.push_back(source[0]);
        }
        return positions;
    }
    u_int *index = view.strip;
    for (int s = 0; s < view.strips; s++) {
        const uint32_t count = index[1];
        index += 3;
        for (uint32_t i = 0; i < count; i++, index += view.stride) {
            positions.push_back(index[0]);
        }
    }
    return positions;
}

// A morphed mesh's one joint, at rest: it moves only by its targets.
constexpr render::Matrix4 kRestJoint = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

// A frame's vertex channels (morph_draw.hpp) as morph targets of its mesh: a target for each key of the motion's, the offset of each corner from
// where it rests, built the first time the motion is met (and the mesh made again with every target so far); then posed with the key and the
// next weighed as MotionProc's t blends them. False, nothing changed, where the mesh can't be: not kept, skinned, or channels it can't read.
bool MorphOnGpu(Draw3DVisual &visual, const MdtView &view, const void *self, const morph_draw::Pending &pending) {
    const Mot_List *head = pending.first;
    // GPU morphs ride on GPU skinning's meshes; with it off (DC_GPU_SKINNING=0), MotionProc2 may skin on the CPU what a morph would pose.
    if (head == nullptr || !skin_draw::On() || visual.immediate || visual.skinned || visual.mesh == render::kNullMesh || visual.kept_indices.empty()) {
        return false;
    }
    morph_draw::Targets &targets = morph_draw::TargetsOf(self);
    // A motion by where its channels lie and what its first channel's keys hold: other motion data loaded at the same place is another motion.
    std::uint64_t print = 0xcbf29ce484222325ull;
    for (const std::byte byte : std::as_bytes(std::span(head->keys, head->key_count))) {
        print = (print ^ static_cast<std::uint64_t>(byte)) * 0x100000001b3ull;
    }
    auto motion = targets.first.find(head);
    if (motion != targets.first.end() && motion->second.print != print) {
        targets.first.erase(motion);
        motion = targets.first.end();
    }
    if (motion == targets.first.end()) {
        const std::vector<uint32_t> corners = CornerPositions(visual, view);
        if (corners.size() != visual.vertices.size() || head->key_count == 0) {
            return false;
        }
        // Each MDT vertex the channels move, and by which; every channel keyed as the first is (MotionProc reads them all by its keys).
        std::unordered_map<uint32_t, const Mot_List *> moved;
        std::vector<uint32_t>                          moved_set;
        for (const Mot_List *channel = head; channel != nullptr && channel->frame == head->frame; channel = channel->next) {
            if (channel->type != MOTION_KEY_VERTEX || channel->key_count != head->key_count || channel->target == 0 ||
                channel->target > static_cast<u32>(view.model->vertex_num)) {
                return false;
            }
            moved[channel->target - 1] = channel;
            moved_set.push_back(channel->target - 1);
        }
        // On the CPU a vertex one motion moved and the next doesn't stays where the first left it; targets measured from rest would put it back.
        // Every motion of the visual moving the same vertices, the two agree; otherwise it stays on the CPU.
        std::ranges::sort(moved_set);
        moved_set.erase(std::unique(moved_set.begin(), moved_set.end()), moved_set.end());
        if (!targets.first.empty() && moved_set != targets.moved) {
            return false;
        }
        const auto first = static_cast<uint32_t>(targets.count);
        for (u32 key = 0; key < head->key_count; key++) {
            for (const uint32_t corner : corners) {
                const auto found = moved.find(corner);
                if (found == moved.end()) {
                    targets.offsets.push_back({0.0f, 0.0f, 0.0f});
                    continue;
                }
                const float *to = found->second->keys[key].value;
                const float *rest = view.vertex[corner];
                targets.offsets.push_back({to[0] - rest[0], to[1] - rest[1], to[2] - rest[2]});
            }
        }
        targets.count += head->key_count;
        targets.moved = std::move(moved_set);
        // Made again with every target so far: a mesh takes its targets once, before it's posed.
        const std::vector<render::SkinWeights> weights(visual.vertices.size(), [] {
            render::SkinWeights whole;
            whole.weights[0] = 1.0f;
            return whole;
        }());
        const std::array<render::Matrix4, 1> binds = {kRestJoint};
        const std::array<int32_t, 1>         parents = {-1};
        if (!render::SkinMesh(visual.mesh, visual.vertices, visual.kept_indices, weights, binds, parents)) {
            targets.offsets.resize(static_cast<std::size_t>(first) * visual.vertices.size());
            targets.count = first;
            return false;
        }
        render::MorphMesh(visual.mesh, targets.offsets, targets.count);
        motion = targets.first.emplace(head, morph_draw::Targets::Motion{first, print}).first;
        visual.morphed = true;
    }
    // As MotionProc blends: the key alone near its start, the next alone near its end, between them by t.
    const uint32_t                  base = motion->second.first;
    std::vector<render::MorphWeight> weighed;
    if (pending.t <= 0.0001f || pending.key == pending.next) {
        weighed.push_back({base + static_cast<uint32_t>(pending.key), 1.0f});
    } else if (!(pending.t < 0.9999f)) {
        weighed.push_back({base + static_cast<uint32_t>(pending.next), 1.0f});
    } else {
        weighed.push_back({base + static_cast<uint32_t>(pending.key), 1.0f - pending.t});
        weighed.push_back({base + static_cast<uint32_t>(pending.next), pending.t});
    }
    const std::array<render::Matrix4, 1> joint = {kRestJoint};
    render::PoseMesh(visual.mesh, joint, weighed);
    return true;
}

// The vertex channels' moment as MotionProc set it on the CPU: each channel's vertex between its key and the next.
void MorphOnCpu(const MdtView &view, const morph_draw::Pending &pending) {
    const Mot_List *channel = pending.first;
    if (channel == nullptr) {
        return;
    }
    const u32   frame = channel->frame;
    const float t = pending.t;
    for (; channel != nullptr && channel->frame == frame; channel = channel->next) {
        float *vertex = view.vertex[channel->target - 1];
        if (!(t <= 0.0001f) && t < 0.9999f) {
            sceVu0InterVectorXYZ(vertex, channel->keys[pending.next].value, channel->keys[pending.key].value, t);
        } else if (t <= 0.0001f) {
            sceVu0CopyVectorXYZ(vertex, channel->keys[pending.key].value);
        } else {
            sceVu0CopyVectorXYZ(vertex, channel->keys[pending.next].value);
        }
    }
}

std::vector<render::SkinWeights> CornerWeights(const Draw3DVisual &visual, const MdtView &view, const skin_draw::Skin &skin, std::size_t *folded) {
    std::vector<render::SkinWeights> weights(visual.vertices.size());
    const std::vector<uint32_t>      positions = CornerPositions(visual, view);
    for (std::size_t corner = 0; corner < positions.size() && corner < weights.size(); corner++) {
        bool cut = false;
        weights[corner] = skin_draw::VertexWeights(skin, positions[corner], &cut);
        *folded += cut ? 1 : 0;
    }
    return weights;
}

// The mesh made skinned from its vertices at rest, as built: false if it can't be.
bool MakeSkinned(Draw3DVisual &visual, const MdtView &view, const skin_draw::Skin &skin) {
    std::size_t                            folded = 0;
    const std::vector<render::SkinWeights> weights = CornerWeights(visual, view, skin, &folded);
    // Past eight joints a corner can't be posed as the game poses it: the model stays skinned on the CPU, as it looked.
    if (folded > 0) {
        if (skin_draw::Checking()) {
            std::println(stderr, "skinning check: a model of {} corners stays skinned on the CPU: {} of its corners have more than eight joints",
                         visual.vertices.size(), folded);
        }
        return false;
    }
    if (!render::SkinMesh(visual.mesh, visual.vertices, visual.kept_indices, weights, skin_draw::InverseBinds(skin), skin_draw::Parents(skin))) {
        if (skin_draw::Checking()) {
            std::println(stderr, "skinning check: a model of {} corners stays skinned on the CPU: the renderer refused its skin", visual.vertices.size());
        }
        return false;
    }
    if (skin_draw::Checking()) {
        // Whether any vertex weighs past 1 in all, or below 0, its bones' weights alone: Noktus's box for a pose assumes neither.
        const auto rest = static_cast<std::uint16_t>(skin.frames.size());
        float      least = 1.0f;
        float      most = 0.0f;
        for (const render::SkinWeights &corner : weights) {
            float sum = 0.0f;
            for (std::size_t k = 0; k < 8; k++) {
                sum += corner.joints[k] == rest && skin_draw::RestJoint(skin) ? 0.0f : corner.weights[k];
            }
            least = std::min(least, sum);
            most = std::max(most, sum);
        }
        std::println(stderr, "skinning check: a model of {} corners made skinned, {} joints{}, weights summing {:.3f} to {:.3f}", visual.vertices.size(),
                     skin.frames.size(), skin_draw::RestJoint(skin) ? " and one for what's left at rest" : "", least, most);
    }
    visual.skinned = true;
    return true;
}

// DC_GPU_SKINNING_CHECK: where Noktus puts each corner, from the palette and the weights it was given, against where MotionProc2 put its vertex,
// the largest gap said as it grows.
void CheckPose(const void *owner, const Draw3DVisual &visual, const MdtView &view, const skin_draw::Skin &skin, std::span<const render::Matrix4> joints) {
    static std::map<const void *, float> largest;
    const std::vector<render::Matrix4>   binds = skin_draw::InverseBinds(skin);
    std::vector<render::Matrix4>         steps(joints.size());
    for (std::size_t j = 0; j < joints.size(); j++) {
        for (std::size_t c = 0; c < 4; c++) {
            for (std::size_t r = 0; r < 4; r++) {
                float sum = 0.0f;
                for (std::size_t k = 0; k < 4; k++) {
                    sum += joints[j][k * 4 + r] * binds[j][c * 4 + k];
                }
                steps[j][c * 4 + r] = sum;
            }
        }
    }
    const std::vector<uint32_t> positions = CornerPositions(visual, view);
    float                       gap = 0.0f;
    {
        for (std::size_t corner = 0; corner < positions.size() && corner < visual.vertices.size(); corner++) {
            const uint32_t             source = positions[corner];
            bool                       cut = false;
            const render::SkinWeights  weights = skin_draw::VertexWeights(skin, source, &cut);
            const float               *rest = visual.vertices[corner].position;
            std::array<float, 3>       posed = {0.0f, 0.0f, 0.0f};
            float                      still = 1.0f;
            for (std::size_t k = 0; k < 8; k++) {
                if (weights.weights[k] == 0.0f) {
                    continue;
                }
                const render::Matrix4 &m = steps[weights.joints[k]];
                for (int r = 0; r < 3; r++) {
                    posed[r] += weights.weights[k] * (m[r] * rest[0] + m[4 + r] * rest[1] + m[8 + r] * rest[2] + m[12 + r]);
                }
                still -= weights.weights[k];
            }
            for (int r = 0; r < 3; r++) {
                gap = std::max(gap, std::fabs(posed[r] + still * rest[r] - view.vertex[source][r]));
            }
        }
    }
    const auto [found, first] = largest.try_emplace(owner, gap);
    float     &worst = found->second;
    if (first || gap > worst * 2.0f + 1e-6f) {
        worst = gap;
        std::println(stderr, "skinning check: a model's GPU pose is within {:.6f} of the CPU's", gap);
    }
}

void RemakeFromStrips(Draw3DVisual &visual, const MdtView &view, bool posed);
bool MorphOnGpu(Draw3DVisual &visual, const MdtView &view, const void *self, const morph_draw::Pending &pending);
void MorphOnCpu(const MdtView &view, const morph_draw::Pending &pending);
void RemakeFromSources(Draw3DVisual &visual, const MdtView &view, bool posed);

// A skinned model the GPU can't pose (C3.3): its corners posed on the CPU as skin.comp poses them, from where they rest, its normals turned too,
// where MotionProc2's own rewrite moves positions only. DC_GPU_SKINNING_CHECK=1 says how far the positions lie from MotionProc2's.
void PoseOnCpu(const void *owner, Draw3DVisual &visual, const MdtView &view, const skin_draw::Skin &skin) {
    if (visual.rest_normals.size() != visual.vertices.size()) {
        // The normals as built: nothing has turned them before this first pose.
        visual.rest_normals.resize(visual.vertices.size());
        for (std::size_t corner = 0; corner < visual.vertices.size(); corner++) {
            std::memcpy(visual.rest_normals[corner].data(), visual.vertices[corner].normal, sizeof(float) * 3);
        }
    }
    const std::vector<skin_draw::PaletteJoint> palette = skin_draw::Palette(skin);
    const std::vector<uint32_t>                positions = CornerPositions(visual, view);
    float                                      gap = 0.0f;
    for (std::size_t corner = 0; corner < positions.size() && corner < visual.vertices.size(); corner++) {
        render::Vertex3D &out = visual.vertices[corner];
        if (!skin_draw::PoseVertex(skin, palette, positions[corner], visual.rest_normals[corner].data(), out.position, out.normal)) {
            continue;
        }
        for (int r = 0; r < 3 && skin_draw::Checking(); r++) {
            gap = std::max(gap, std::fabs(out.position[r] - view.vertex[positions[corner]][r]));
        }
    }
    if (skin_draw::Checking()) {
        static std::map<const void *, float> largest;
        const auto [found, first] = largest.try_emplace(owner, gap);
        if (first || gap > found->second * 2.0f + 1e-6f) {
            found->second = gap;
            std::println(stderr, "skinning check: a model posed on the CPU as the GPU poses is within {:.6f} of MotionProc2's", gap);
        }
    }
}

} // namespace

// Retail rewrites positions, colours and materials in place after skinning, morphs and material
// animation; normals and UVs stay as built.
int CVisualVu1::RemakeVUdata(u_int *block, ModelData *model) {
    vu_data = block;
    vu_size = kDraw3DBlockQuads;
    Draw3DVisual *visual = Draw3DFindVisual(block);
    if (visual == nullptr) {
        return vu_size;
    }
    MdtView view = View(model);
    // Skinned on the GPU (skin_draw.hpp): the mesh made skinned the first time, from its vertices as built, then posed from the game's bones. One
    // already rewritten, or whose indices weren't kept, stays rewritten.
    const skin_draw::Skin *learnt = skin_draw::On() ? skin_draw::Posed(this) : nullptr;
    const skin_draw::Skin *skin = visual->skin_refused ? nullptr : learnt;
    if (skin != nullptr && !visual->skinned) {
        if ((visual->rewritten || visual->kept_indices.empty()) && skin_draw::Checking()) {
            std::println(stderr, "skinning check: a model of {} corners stays skinned on the CPU: {}", visual->vertices.size(),
                         visual->rewritten ? "rewritten before its skin was whole" : "its indices weren't kept");
        }
        visual->skin_refused = visual->rewritten || visual->kept_indices.empty() || !MakeSkinned(*visual, view, *skin);
    } else if (skin == nullptr && visual->skinned && !visual->rewritten && skin_draw::Checking()) {
        std::println(stderr, "skinning check: a model made skinned is rewritten on the CPU: its pass changed or was cut short");
    }
    // Vertex channels (morph_draw.hpp): the mesh posed by morph targets on the GPU, or, where it can't be, its vertices moved on the CPU as
    // MotionProc moved them before.
    if (const std::optional<morph_draw::Pending> morph = morph_draw::On() ? morph_draw::Take(this) : std::nullopt) {
        const bool was_morphed = visual->morphed;
        // A skin the GPU poses, or one it can't (posed on the CPU, or MotionProc2's rewrite): a morph on the GPU would show it unskinned.
        if (skin != nullptr || skin_draw::Known(this) || !MorphOnGpu(*visual, view, this, *morph)) {
            morph_draw::Refuse(this);
            MorphOnCpu(view, *morph);
            visual->cpu_morphed = true;
            // Morphed before: from now on its vertices are the CPU's, uploaded with every remake (nothing poses the mesh again).
            visual->morphed = false;
            if (morph_draw::Checking()) {
                morph_draw::Counted(false);
            }
        } else if (!was_morphed && morph_draw::Checking()) {
            morph_draw::Counted(true);
        }
    }
    // Kept only to make the mesh skinned, or morphed (again, for a motion it hasn't met): once it is skinned, or can be neither, let go.
    if (visual->skinned || (skin == nullptr && !morph_draw::Wants(this))) {
        visual->kept_indices = {};
    }
    const bool posed = (skin != nullptr && visual->skinned) || visual->morphed;
    if (!visual->mdt_sources.empty()) {
        RemakeFromSources(*visual, view, posed);
    } else {
        RemakeFromStrips(*visual, view, posed);
    }
    // Record stationary poses too: a display frame needs both ends when animation starts or stops.
    Draw3DInvalidateStripRuns(*visual);
    if (posed && visual->morphed) {
        // Posed by MorphOnGpu, or holding its last pose.
    } else if (posed) {
        const std::vector<render::Matrix4> joints = skin_draw::Joints(*skin);
        if (skin_draw::Checking()) {
            CheckPose(this, *visual, view, *skin, joints);
        }
        render::PoseMesh(visual->mesh, joints);
    } else if (visual->mesh != render::kNullMesh) {
        // A skin the GPU can't pose is posed here with its arithmetic, normals turned too (C3.3); vertex channels keep MotionProc's way.
        if (learnt != nullptr && !visual->cpu_morphed) {
            PoseOnCpu(this, *visual, view, *learnt);
        } else if (!visual->rest_normals.empty()) {
            // No longer posed here (its pass broke, or vertex channels took it): MotionProc2's positions with the normals as built.
            for (std::size_t corner = 0; corner < visual->rest_normals.size() && corner < visual->vertices.size(); corner++) {
                std::memcpy(visual->vertices[corner].normal, visual->rest_normals[corner].data(), sizeof(float) * 3);
            }
            visual->rest_normals.clear();
        }
        render::UpdateMeshVertices(visual->mesh, 0, visual->vertices);
        visual->rewritten = true;
    }
    return vu_size;
}

namespace {

// A model built from its MDT: its strips' corners in turn, the materials as the strips name them.
void RemakeFromStrips(Draw3DVisual &visual, const MdtView &view, bool posed) {
    u_int *index = view.strip;
    size_t vertex = 0;
    size_t strip_number = 0;
    for (int s = 0; s < view.strips; s++) {
        uint32_t count = index[1];
        int      material = static_cast<int>(index[2]);
        index += 3;
        if (strip_number < visual.strips.size()) {
            Draw3DStrip &strip = visual.strips[strip_number];
            if (material != -1) {
                TakeMaterial(strip, view.materials[material]);
            } else if (strip_number > 0) {
                const Draw3DStrip &previous = visual.strips[strip_number - 1];
                std::memcpy(strip.diffuse, previous.diffuse, sizeof(strip.diffuse));
                std::memcpy(strip.ambient, previous.ambient, sizeof(strip.ambient));
                std::memcpy(strip.specular, previous.specular, sizeof(strip.specular));
            }
        }
        strip_number++;
        if (posed) {
            index += static_cast<std::size_t>(count) * view.stride;
            continue;
        }
        for (uint32_t i = 0; i < count && vertex < visual.vertices.size(); i++, index += view.stride, vertex++) {
            render::Vertex3D &out = visual.vertices[vertex];
            std::memcpy(out.position, view.vertex[index[0]], sizeof(out.position));
            if (view.colour) {
                for (int c = 0; c < 4; c++) {
                    out.color[c] = ColourByte(view.colour[index[3]][c]);
                }
            }
        }
    }
}

// A model built from its glTF: each vertex from the MDT position and colour it was made from, each strip's material as its run names it.
void RemakeFromSources(Draw3DVisual &visual, const MdtView &view, bool posed) {
    for (std::size_t s = 0; s < visual.mdt_materials.size() && s < visual.strips.size(); s++) {
        if (visual.mdt_materials[s] >= 0) {
            TakeMaterial(visual.strips[s], view.materials[visual.mdt_materials[s]]);
        }
    }
    if (posed) {
        return;
    }
    for (std::size_t v = 0; v < visual.mdt_sources.size() && v < visual.vertices.size(); v++) {
        render::Vertex3D &out = visual.vertices[v];
        std::memcpy(out.position, view.vertex[visual.mdt_sources[v][0]], sizeof(out.position));
        if (view.colour) {
            for (int c = 0; c < 4; c++) {
                out.color[c] = ColourByte(view.colour[visual.mdt_sources[v][1]][c]);
            }
        }
    }
}

} // namespace

// One host mesh serves every display buffer, so consecutive poses keep the same surface identity;
// the renderer orders a remake after a draw of the same frame by itself.
int CVisualMDTVu1::DrawVu1(u_int *packet, float (*matrix)[4], RenderInfo *info, VU1_PROGRAM program,
                           u_long128 *draw_state, int unknown1, int unknown2) {
    vu_data = vu_data_buffer[0];
    int result = CVisualVu1::DrawVu1(packet, matrix, info, program, draw_state, unknown1, unknown2);
    vu_data = vu_data_buffer[0];
    return result;
}

int CVisualMDTVu1::DrawVu1(sceVif1Packet * /*packet*/, float (*matrix)[4], RenderInfo *info, VU1_PROGRAM program,
                           u_long128 *draw_state, int unknown1, int unknown2) {
    vu_data = vu_data_buffer[0];
    return CVisualVu1::DrawVu1(static_cast<u_int *>(nullptr), matrix, info, program, draw_state, unknown1, unknown2);
}

int CVisualMDTVu1::RemakeData(u_int * /*block*/) {
    if (model == nullptr) {
        return 0;
    }
    return RemakeVUdata(vu_data_buffer[0], model);
}

} // namespace dc::game
