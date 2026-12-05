#include "dataset.hpp"

#include <libvu0.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <print>
#include <ranges>
#include <string>
#include <string_view>

#include "boxvu0.hpp"
#include "collisionmdt.hpp"
#include "data/data_read.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "frame.hpp"
#include "framevu1.hpp"
#include "mathutil.hpp"
#include "mds.hpp"
#include "data/pack_models.hpp"
#include "mdt.hpp"
#include "model_data.hpp"
#include "pack_model_draw.hpp"
#include "morph_draw.hpp"
#include "skin_draw.hpp"
#include "mglib.hpp"
#include "platform/arena.hpp"
#include "visual.hpp"
#include "data/model_index.hpp"
#include "data/mesh_records.hpp"
#include "data/model_scenes.hpp"

namespace dc::game {

using namespace dc::data;

void CCollisionMDT::Initialize() {
    model = nullptr;
    mesh = nullptr;
    mesh_count = 0;
}

u_int          *read_buffer;
CDataAlloc2<1> *WorkBuffer;
CDataAlloc2<1> *ActiveData;

CDataAlloc2<1>         VisualData(-1);
CDataAlloc2<1>         MotionData(-1);
CDataAlloc2<1>         TextureData(-1);
CDataAlloc2<1>         WaterData(-1);
CDataAlloc2<1>         VariousData(-1);
CDataAlloc2<1>         ActiveData0(-1);
CDataAlloc2<1>         ActiveData1(-1);
CDataAlloc<1, 1690000> GlobalDataBuffer;
CDataAlloc2<1>         workbuffer(-1);

int dset_mds_packet;
int dset_mds_objnum;

namespace {

// InitWorkBuffer (editloop.cpp, edit_in.cpp) starts EdMenuBuffer this far
// before read_buffer, in what retail's carving leaves of the preceding arena.
constexpr std::size_t kReadBufferLead = 0x180000;

constexpr int kMaxQuads = std::numeric_limits<int>::max() / kArenaHeadroom;

void Carve(CDataAlloc2<1> *arena, int quads) {
    if (arena == nullptr || quads <= 0 || quads > kMaxQuads) {
        ArenaOverflow(arena, quads, kMaxQuads);
    }
    DataReadForgetPackCapacities(arena);
    arena->base = ArenaBlock(arena, static_cast<std::size_t>(quads) * 16 * kArenaHeadroom);
    arena->limit = quads * kArenaHeadroom;
    arena->used = 0;
}

void CarveWorkBuffer(int quads) {
    Carve(&workbuffer, quads);
    WorkBuffer = &workbuffer;
}

u_long128 *CarvePackets(int quads, int which) {
    static constexpr std::array<char, 2> kPacketOwners{};
    if (which < 0 || which >= 2 || quads <= 0 || quads > kMaxQuads) {
        ArenaOverflow("VIF packet buffer", quads, kMaxQuads);
    }
    return reinterpret_cast<u_long128 *>(ArenaBlock(&kPacketOwners[which], static_cast<std::size_t>(quads) * 16 * kArenaHeadroom));
}

void CarveReadBuffer(int quads) {
    if (quads <= 0 || quads > kMaxQuads) {
        ArenaOverflow("file read buffer", quads, kMaxQuads);
    }
    DataReadForgetPackCapacities(read_buffer);
    read_buffer = reinterpret_cast<u_int *>(ArenaBlock(static_cast<const void *>(&read_buffer), static_cast<std::size_t>(quads) * 16 * kArenaHeadroom, kReadBufferLead));
}

} // namespace

void InitializeDataBuffer() {
    ArenaClearAll();
    DataReadClearPackCapacities();
    GlobalDataBuffer.used = 0;
    Carve(&WaterData, 10);
    Carve(&ActiveData0, 25000);
    Carve(&ActiveData1, 25000);
}

void SetDataBuffer(CDataAlloc2<1> *arena, int quads) {
    Carve(arena, quads);
}

void SetPacketReadBuffer(int packet_quads, int read_quads) {
    CarveReadBuffer(read_quads);
    MGInitVif1Packet(CarvePackets(packet_quads, 0), CarvePackets(packet_quads, 1));
    CarveWorkBuffer(2048);
}

void BufferAllClear() {
    ArenaClearAll();
    DataReadClearPackCapacities();
    GlobalDataBuffer.used = 0;
    Carve(&VisualData, 600000);
    Carve(&MotionData, 200000);
    Carve(&TextureData, 300000);
    Carve(&WaterData, 90000);
    Carve(&ActiveData0, 25000);
    Carve(&ActiveData1, 25000);
    CarveReadBuffer(100000);
    CarveWorkBuffer(4096);
    MGInitVif1Packet(CarvePackets(50000, 0), CarvePackets(50000, 1));
}

namespace {

// Bits of the attribute word LoadMDSFile and CreateVisual take.
constexpr int kAttrKeepModel = 2;
constexpr int kAttrDoubleBuffer = 4;
constexpr int kAttrShadow = 8;
constexpr int kAttrCopyOnDraw = 0x10;

constexpr int kMaxShadowEdges = 1024;

// Reserves a run for one object. Placed in a u_long128 run, the object takes the placement operator
// (dataalloc.hpp) that grows the arena's last run to the host's size of the object.
u_long128 *ObjectRun(CDataAlloc2<1> *alloc, int quads) {
    return reinterpret_cast<u_long128 *>(alloc->Alloc(quads));
}

/**
 * One edge of a shadow model while ArrangeShadowMDT pairs edges up. A paired
 * edge is skipped rather than removed.
 */
struct SHADOW_EDGE {
    short         v0;        /**< Index of the vertex the edge starts at. */
    short         v1;        /**< Index of the vertex the edge ends at. */
    short         done;      /**< Whether the edge has already been paired. */
    int          *edge_flag; /**< Model's flag for the edge, set when the edge is interior. */
    sceVu0FVECTOR normal;    /**< Normal of the triangle the edge belongs to. */
};

template <typename T>
T *AtOffset(void *base, std::size_t offset) {
    return reinterpret_cast<T *>(static_cast<char *>(base) + offset);
}

// Where the allocator will hand out its next block.
u_int *NextBlock(CDataAlloc2<1> *alloc) {
    return reinterpret_cast<u_int *>(&alloc->base[static_cast<std::ptrdiff_t>(alloc->used) * 16]);
}

int htoi(std::string_view text) {
    int value = 0;
    int place = 1;

    for (const char ch : text | std::views::reverse) {
        int digit = 0;

        if (ch >= '0' && ch <= '9') {
            digit = ch - '0';
        }

        if (ch >= 'a' && ch <= 'f') {
            digit = ch - 'a' + 10;
        }

        if (ch >= 'A' && ch <= 'F') {
            digit = ch - 'A' + 10;
        }

        value += digit * place;
        place <<= 4;
    }

    return value;
}

// A record's name fills its 32 bytes without an end where it's that long; the frame's copy keeps 31 and its end, where retail's copy ran
// past both.
void CopyName(char *dest, const char *src) {
    const std::string_view name(src, strnlen(src, sizeof(CFrame::name) - 1));
    std::ranges::copy(name, dest);
    dest[name.size()] = '\0';
}

// An absent vertex array yields an empty box.
void CreateBBox(CBox3<float> *box, sceVu0FVECTOR *vertex, int num) {
    if (vertex == nullptr) {
        box->max[0] = box->min[0] = 0.0f;
        box->max[1] = box->min[1] = 0.0f;
        box->max[2] = box->min[2] = 0.0f;
        return;
    }

    box->max[0] = vertex[0][0];
    box->max[1] = vertex[0][1];
    box->max[2] = vertex[0][2];
    box->min[0] = vertex[0][0];
    box->min[1] = vertex[0][1];
    box->min[2] = vertex[0][2];

    for (int i = 0; i < num; i++) {
        box->max[0] = std::max(box->max[0], vertex[i][0]);
        box->max[1] = std::max(box->max[1], vertex[i][1]);
        box->max[2] = std::max(box->max[2], vertex[i][2]);
        box->min[0] = std::min(box->min[0], vertex[i][0]);
        box->min[1] = std::min(box->min[1], vertex[i][1]);
        box->min[2] = std::min(box->min[2], vertex[i][2]);
    }
}

// A frame's eight corners from its box.
void SetFrameCorners(CFrameVu1 *node) {
    const std::array<float *, 2> extremes = {node->min, node->max};

    for (int corner = 0; corner < 8; corner++) {
        node->corner[corner][3] = 1.0f;
        node->corner[corner][0] = extremes[(corner & 1) != 0][0];
        node->corner[corner][1] = extremes[(corner & 2) != 0][1];
        node->corner[corner][2] = extremes[(corner & 4) != 0][2];
    }
}

// Route C (C2): a scene's frames from its document where the data's documents hold them and they fit the file's records (as many, a mesh
// where the file has one). With DC_ROUTE_C_CHECK=1 each is compared with the file's, bit for bit, and on any difference the file is read.
std::shared_ptr<const data::model_scenes::Scene> DocumentScene(u_int *data, MDS_HEADER *header) {
    if (!data::model_scenes::On()) {
        return nullptr;
    }
    std::shared_ptr<const data::model_scenes::Scene> scene = data::model_scenes::Find(data);
    if (!scene) {
        return nullptr;
    }
    std::string problem;
    if (scene->frames.size() != header->object_num) {
        problem = std::format("{} frames where the file has {}", scene->frames.size(), header->object_num);
    }
    for (u_int i = 0; problem.empty() && i < header->object_num; i++) {
        const auto                         *object = AtOffset<MDS_OBJECT>(header, sizeof(MDS_HEADER) + (i * sizeof(MDS_OBJECT)));
        const data::model_scenes::Frame &frame = scene->frames[i];
        if ((object->data_ofs != 0) != frame.bounds.has_value()) {
            problem = std::format("frame {} {} a mesh", i, frame.bounds ? "has" : "lacks");
        } else if (data::model_index::Checking()) {
            const std::string_view name(object->name, strnlen(object->name, sizeof(object->name)));
            if (name != frame.name) {
                problem = std::format("frame {} is named {} where the file says {}", i, frame.name, name);
            } else if (object->parent != frame.parent) {
                problem = std::format("frame {}'s parent is {} where the file says {}", i, frame.parent, object->parent);
            } else if (std::memcmp(object->matrix, frame.matrix.data(), sizeof(frame.matrix)) != 0) {
                problem = std::format("frame {}'s matrix", i);
            } else if (frame.bounds) {
                CBox3<float> box;
                auto        *model = AtOffset<MDT_HEADER>(header, object->data_ofs);
                CreateBBox(&box, reinterpret_cast<sceVu0FVECTOR *>(reinterpret_cast<char *>(model) + model->vertex_ofs), model->vertex_num);
                if (std::memcmp(box.min, (*frame.bounds)[0].data(), sizeof(float) * 3) != 0 ||
                    std::memcmp(box.max, (*frame.bounds)[1].data(), sizeof(float) * 3) != 0) {
                    problem = std::format("frame {}'s box", i);
                }
            }
        }
    }
    if (!problem.empty()) {
        data::model_index::Differs("LoadMDSFile", scene->alias, problem);
        return nullptr;
    }
    return scene;
}

// Route C (C3): a frame's mesh, as its host data is made: from its converted records where the scene's document has them, else from its
// MDT. With DC_ROUTE_C_CHECK=1 both are made and compared, and on a difference the MDT is read. The records outlive the source's views.
struct MeshSource {
    std::shared_ptr<const data::mesh_records::Records> records;
    std::optional<ModelSource>                         source;
};

MeshSource MeshSourceOf(const data::model_scenes::Scene *scene, const data::model_scenes::Frame *document, u_int *mdt) {
    MeshSource mesh;
    if (scene != nullptr && document != nullptr && document->mesh) {
        mesh.records = data::mesh_records::Read(*scene, *document->mesh);
    }
    if (!mesh.records) {
        mesh.source = ModelSourceOfMDT(mdt);
        return mesh;
    }
    mesh.source = ModelSourceOfRecords(*mesh.records);
    if (data::model_index::Checking()) {
        const std::optional<ModelSource> disc = ModelSourceOfMDT(mdt);
        std::string                      problem = disc ? "" : "the MDT's strips run past it";
        if (disc) {
            const auto placed = [](const ModelSource &source, std::vector<std::uint8_t> &bytes) {
                bytes.resize(ModelDataBytes(source) + 16);
                return PlaceModelData(reinterpret_cast<void *>((reinterpret_cast<std::uintptr_t>(bytes.data()) + 15) & ~std::uintptr_t{15}), source);
            };
            std::vector<std::uint8_t> a;
            std::vector<std::uint8_t> b;
            problem = ModelDataDiffers(*placed(*mesh.source, a), *placed(*disc, b));
        }
        if (!problem.empty()) {
            data::model_index::Differs("CreateVisual", scene->alias, std::format("frame {}'s mesh: {}", document->name, problem));
            mesh.records = nullptr;
            mesh.source = disc;
        }
    }
    return mesh;
}

// Fills a frame's bound and its eight corners from the model's vertices.
void SetFrameBounds(CFrameVu1 *node, MDT_HEADER *model) {
    auto     *vertex = reinterpret_cast<sceVu0FVECTOR *>(reinterpret_cast<char *>(model) + model->vertex_ofs);
    const int vertex_num = model->vertex_num;

    CreateBBox(reinterpret_cast<CBox3<float> *>(node->max), vertex, vertex_num);
    SetFrameCorners(node);
}

// Two edges with the same corners in opposite order are shared by two
// triangles; if those face nearly the same way the edge is interior and its
// flag is set in the model's host data, leaving the silhouette edges clear.
void ArrangeShadow(ModelData &model) {
    auto          edges = std::make_unique<SHADOW_EDGE[]>(kMaxShadowEdges);
    sceVu0FVECTOR side0;
    sceVu0FVECTOR side1;
    sceVu0FVECTOR face;

    // A shadow model's strips are its shapes (MDT_SSHAPE): a corner's words its vertex, a spare and its edge flag.
    auto *vertex = model.vertex;

    const int   shape_num = model.strip_count;
    auto       *shape = reinterpret_cast<MDT_SSHAPE *>(model.strips);
    int         edge_count = 0;

    for (int shape_index = 0; shape_index < shape_num; shape_index++) {
        const int    triangle_count = shape->index_num / 3;
        MDT_SVERTEX *corner = shape->vertex;

        for (int triangle = 0; triangle < triangle_count; triangle++) {
            sceVu0SubVector(side0, vertex[corner[1].index], vertex[corner[0].index]);
            sceVu0SubVector(side1, vertex[corner[2].index], vertex[corner[0].index]);
            sceVu0OuterProduct(face, side0, side1);
            sceVu0Normalize(edges[edge_count].normal, face);
            sceVu0CopyVector(edges[edge_count + 1].normal, edges[edge_count].normal);
            sceVu0CopyVector(edges[edge_count + 2].normal, edges[edge_count].normal);

            for (int side = 0; side < 3; side++) {
                SHADOW_EDGE &edge = edges[edge_count];
                edge.v0 = static_cast<short>(corner[side].index);
                edge.v1 = static_cast<short>(corner[(side + 1) % 3].index);
                edge.done = 0;
                edge.edge_flag = &corner[side].edge;
                corner[side].edge = 0;
                edge_count++;
            }

            if (edge_count > 1020) {
                std::println("shadow initialize failed");

                for (;;) {
                }
            }

            corner += 3;
        }

        // The next shape starts directly after this one's last corner.
        shape = reinterpret_cast<MDT_SSHAPE *>(corner);
    }

    for (int k = 0; k < edge_count - 1; k++) {
        if (edges[k].done != 0) {
            continue;
        }

        for (int m = k + 1; m < edge_count; m++) {
            if (edges[m].done != 0) {
                continue;
            }

            if (edges[k].v0 != edges[m].v1) {
                continue;
            }

            if (edges[k].v1 != edges[m].v0) {
                continue;
            }

            if (DistVector(edges[k].normal, edges[m].normal) < 0.0008f) {
                edges[k].done = 1;
                *edges[k].edge_flag = 1;
                edges[m].done = 1;
                *edges[m].edge_flag = 1;
                break;
            }
        }
    }
}

} // namespace

bool FrameNameIsFace(const char *name) {
    const char *codes = std::strstr(name, "__");
    if (codes == nullptr) {
        return false;
    }
    std::string stem(name, codes);
    std::ranges::transform(stem, stem.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    // Eyes come in pairs too: l_eye, r_eye.
    if (stem.starts_with("l_") || stem.starts_with("r_")) {
        stem.erase(0, 2);
    }
    return stem == "face" || stem == "eye";
}

bool FrameNameIsShade(const char *name) {
    // Asked of every frame drawn, so it reads the name in place: "kage" (shadow) anywhere before the codes, in any case, but not "tukikage"
    // (moonlight), which is a light. Every other such name in the game's data is a shadow card.
    const auto lower = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
    for (const char *at = name; at[0] != '\0' && !(at[0] == '_' && at[1] == '_'); at++) {
        if (lower(at[0]) == 'k' && lower(at[1]) == 'a' && lower(at[2]) == 'g' && lower(at[3]) == 'e') {
            const bool moonlight = at - name >= 4 && lower(at[-4]) == 't' && lower(at[-3]) == 'u' && lower(at[-2]) == 'k' && lower(at[-1]) == 'i';
            return !moonlight;
        }
    }
    return false;
}

bool FrameNameIsLight(const char *name) {
    const char *codes = std::strstr(name, "__");
    // The sky domes of the title (sky__CFS) and the attract movie (tenkyu__CFS, the celestial sphere) are named self-lit and unfogged too, and every
    // sky's name begins with one or the other: a sky isn't a light.
    const auto begins = [&](std::string_view stem) {
        return std::ranges::equal(std::string_view(name).substr(0, stem.size()), stem,
                                  [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
    };
    if (codes == nullptr || begins("sky") || begins("tenkyu")) {
        return false;
    }
    bool self_lit = false;
    bool unfogged = false;
    for (const char *at = codes + 2; *at != '\0'; at++) {
        switch (*at) {
            case 'c':
            case 'C':
                self_lit = true;
                break;
            case 'f':
            case 'F':
                unfogged = true;
                break;
            case 'a':
            case 'A':
                // Two characters follow (a blend, or an alpha test's reference in hex, such as 7F), which aren't codes of their own.
                if (at[1] == '\0' || at[2] == '\0') {
                    return false;
                }
                at += 2;
                break;
            case 'b':
            case 'B':
                if (at[1] != '\0') {
                    at++;
                }
                break;
            default:
                break;
        }
    }
    return self_lit && unfogged;
}

namespace {

// The codes after a name's first "__" read into attr, as SetFrameAttr reads them; true where V asks for the frame's flags to be 2.
bool ApplyFrameCodes(const char *name, CFrameAttr &attr) {
    bool has_codes = true;
    bool flagged = false;

    if (name[0] == '\0') {
        has_codes = false;
    }

    // Attribute codes follow the first "__" in the name.
    int pos = 1;

    for (;;) {
        if (name[pos] == '\0') {
            has_codes = false;
            break;
        }

        if (name[pos] == '_' && name[pos - 1] == '_') {
            break;
        }

        pos++;
    }

    while (has_codes) {
        if (name[pos] == '\0') {
            break;
        }

        switch (name[pos]) {
            case 'c':
            case 'C':
                attr.use_color = true;
                attr.color[0] = 128.0f;
                attr.color[1] = 128.0f;
                attr.color[2] = 128.0f;
                attr.color[3] = 128.0f;
                break;
            case 'n':
            case 'N':
                attr.clip_enable = false;
                break;
            case 'a':
            case 'A': {
                std::array<char, 3> blend_code{};
                blend_code[0] = name[pos + 1];
                pos += 2;
                blend_code[1] = name[pos];
                blend_code[2] = '\0';

                if (blend_code[0] >= 'a' && blend_code[0] <= 'z') {
                    blend_code[0] -= 32;
                }

                if (blend_code[1] >= 'a' && blend_code[1] <= 'z') {
                    blend_code[1] -= 32;
                }

                if (blend_code[0] == 'P' && blend_code[1] == 'P') {
                    attr.blend_mode = 1;
                } else if (blend_code[0] == 'N' && blend_code[1] == 'N') {
                    attr.blend_mode = -1;
                } else {
                    attr.alpha_ref = htoi(blend_code.data());
                }

                break;
            }
            case 'z':
            case 'Z':
                attr.depth_write = false;
                break;
            case 'f':
            case 'F':
                attr.fog_enable = false;
                break;
            case 's':
            case 'S':
                attr.program_option = 1;
                break;
            case 'm':
            case 'M':
                attr.eye_relative = true;
                break;
            case 'b':
            case 'B':
                pos++;

                if (name[pos] == '\0') {
                    pos--;
                    break;
                }

                if (name[pos] == 'Y' || name[pos] == 'y') {
                    attr.billboard = 2;
                }

                if (name[pos] == 'A' || name[pos] == 'a') {
                    attr.billboard = 3;
                }

                break;
            case 't':
            case 'T':
                attr.ambient_boost = true;
                break;
            case 'o':
            case 'O':
                attr.ignore_depth = true;
                break;
            case 'v':
            case 'V':
                attr.draw_on = 2;
                flagged = true;
                break;
            default:
                break;
        }

        pos++;
    }

    return flagged;
}

} // namespace

void SetFrameAttr(CFrame *frame, int recurse) {
    frame->attr.clip_enable = true;
    frame->attr.clip_depth = 150.0f;
    if (ApplyFrameCodes(frame->name, frame->attr)) {
        frame->flags = 2;
    }

    if (recurse != 0) {
        for (CFrame *child = frame->child; child != nullptr; child = child->brother) {
            SetFrameAttr(child, recurse);
        }
    }
}

CFrameAttr NamedFrameAttr(const char *name) {
    CFrameAttr attr;
    attr.clip_enable = true;
    attr.clip_depth = 150.0f;
    ApplyFrameCodes(name, attr);
    return attr;
}

const void *FrameBlock(CFrameVu1 *frame) {
    CVisualVu1 *visual = frame != nullptr ? frame->GetVisual() : nullptr;
    return visual != nullptr ? visual->vu_data : nullptr;
}

// A frame's MDT in the file: the disc's reading where the document has no records for its mesh, and what the check compares them with.
// Gone with the disc's model files (route C, C8.2).
MDT_HEADER *DiscModel(MDS_HEADER *header, const MDS_OBJECT *object, const data::model_scenes::Frame * /*document*/) {
    return object->data_ofs != 0 ? AtOffset<MDT_HEADER>(header, object->data_ofs) : nullptr;
}

// The pack model for a scene (game/pack_model_draw.hpp): by its name where the data has its document, else by the MDS's bytes. Under the
// check both, which must agree. Shadow models stay the game's.
std::optional<data::pack_models::Identity> PackIdentity(u_int *data, const data::model_scenes::Scene *scene, int attr) {
    if ((attr & kAttrShadow) != 0) {
        return std::nullopt;
    }
    if (scene == nullptr) {
        return data::pack_models::Identify(data);
    }
    std::optional<data::pack_models::Identity> named = data::pack_models::IdentifyNamed(scene->alias);
    if (data::model_index::Checking()) {
        const std::optional<data::pack_models::Identity> bytes = data::pack_models::Identify(data);
        if (named.has_value() != bytes.has_value() || (named && (named->path != bytes->path || named->paths != bytes->paths))) {
            data::model_index::Differs("LoadMDSFile", scene->alias,
                                       std::format("its pack model by name is {}, by its bytes {}", named ? named->path : "none",
                                                   bytes ? bytes->path : "none"));
        }
    }
    return named;
}

// Every object gets a frame in file order, so a parent index indexes the
// returned array; objects named "func_..." are left uninitialised.

CFrameVu1 *LoadMDSFile(u_int *data, CDataAlloc2<1> *alloc, int attr, char **double_names, char **retain_names) {
    if (data == nullptr) {
        return nullptr;
    }
    data::model_index::Check("LoadMDSFile", data, {"model"});

    // Everything inside the file is addressed in quadwords from its start.
    if (reinterpret_cast<std::uintptr_t>(data) % 16 != 0) {
        std::println("address error!! {} ", static_cast<int>(reinterpret_cast<std::uintptr_t>(data)));
    }

    auto *header = reinterpret_cast<MDS_HEADER *>(data);

    // The frames, their names, matrices, parents, boxes and meshes from the scene's document where the data holds it (route C); the file
    // only where it doesn't.
    const std::shared_ptr<const data::model_scenes::Scene> scene = DocumentScene(data, header);
    const u_int                                            object_num = scene ? static_cast<u_int>(scene->frames.size()) : header->object_num;

    // A pack's model for this one (game/pack_model_draw.hpp), known by its name (C8), or by the MDS's bytes before anything is built from
    // them where the data has no document for it. Shadow models stay the game's.
    const std::optional<data::pack_models::Identity> pack_identity = PackIdentity(data, scene.get(), attr);
    std::vector<std::string>                         pack_names;
    std::vector<std::vector<const void *>>           pack_blocks;
    if (pack_identity) {
        pack_names.resize(object_num);
        pack_blocks.resize(object_num);
    }

    dset_mds_packet = 0;
    dset_mds_objnum = object_num;

    u_char *block = alloc->Alloc(static_cast<int>(object_num * sizeof(CFrameVu1) / 16));
    auto   *frames = new (block) CFrameVu1[object_num];

    for (u_int i = 0; i < object_num; i++) {
        // The file's object, read only where there's no document (and by the document's check, DocumentScene).
        auto                             *object = AtOffset<MDS_OBJECT>(header, sizeof(MDS_HEADER) + (i * sizeof(MDS_OBJECT)));
        const data::model_scenes::Frame *document = scene ? &scene->frames[i] : nullptr;
        const std::string                name =
            document ? document->name : std::string(object->name, strnlen(object->name, sizeof(object->name)));

        if (pack_identity) {
            pack_names[i] = name;
        }
        if (name.starts_with("func_")) {
            continue;
        }

        CFrameVu1 *node = &frames[i];
        node->Initialize();
        node->SetScale(1.0f, 1.0f, 1.0f);
        node->SetRotation(0.0f, 0.0f, 0.0f);
        node->SetPosition(0.0f, 0.0f, 0.0f);

        sceVu0FMATRIX matrix;

        if (document) {
            std::memcpy(matrix, document->matrix.data(), sizeof(matrix));
        } else {
            for (int col = 0; col < 4; col++) {
                for (int row = 0; row < 4; row++) {
                    matrix[row][col] = object->matrix[row][col];
                }
            }
        }

        CopyName(node->name, name.c_str());
        node->SetTransMatrix(matrix);
        SetFrameAttr(node, 0);

        const int parent = document ? document->parent : object->parent;
        if (parent < 0) {
            node->SetParent(nullptr);
        } else {
            node->SetParent(&frames[parent]);
        }

        if (document ? document->bounds.has_value() : object->data_ofs != 0) {
            // The MDT, for the disc's reading where the document has no records for the mesh, or to compare under the check.
            auto *model = DiscModel(header, object, document);
            if (document) {
                std::copy_n((*document->bounds)[0].data(), 3, node->min);
                std::copy_n((*document->bounds)[1].data(), 3, node->max);
                SetFrameCorners(node);
            } else {
                SetFrameBounds(node, model);
            }

            int object_attr = attr;

            if (double_names != nullptr) {
                for (char **entry = double_names; *entry != nullptr; entry++) {
                    if (FrameNameComp(node->name, *entry) != 0) {
                        object_attr |= kAttrKeepModel | kAttrDoubleBuffer;
                        break;
                    }
                }
            }

            if (retain_names != nullptr) {
                for (char **entry = retain_names; *entry != nullptr; entry++) {
                    if (FrameNameComp(node->name, *entry) != 0) {
                        object_attr |= kAttrKeepModel;
                        break;
                    }
                }
            }

            const MeshSource mesh = MeshSourceOf(scene.get(), document, reinterpret_cast<u_int *>(model));
            if (!mesh.source) {
                std::println(stderr, "{}: frame {}'s model can't be read: its strips run past it", node->name, i);
                continue;
            }
            CVisualMDTVu1 *visual = CreateVisual(*mesh.source, alloc, object_attr);
            node->SetVisual(visual);
            if (pack_identity && visual != nullptr) {
                pack_blocks[i].push_back(visual->vu_data);
                if ((object_attr & kAttrKeepModel) != 0) {
                    pack_blocks[i].push_back(visual->vu_data_buffer[0]);
                    pack_blocks[i].push_back(visual->vu_data_buffer[1]);
                }
            }
        }
    }
    if (pack_identity) {
        pack_model_draw::Attach(*pack_identity, frames, pack_names, pack_blocks);
    }

    return frames;
}

// The attribute picks the visual's kind, whether the model's host data is kept beside the built block, and whether a second block is
// built to alternate with. A kept model's data (model_data.hpp) is placed in the arena, where its MDT's copy was; another's only lives
// while its block is built.
CVisualMDTVu1 *CreateVisual(const ModelSource &source, CDataAlloc2<1> *alloc, int attr) {
    CVisualMDTVu1 *visual = nullptr;

    if ((attr & kAttrKeepModel) != 0) {
        if ((attr & kAttrShadow) != 0) {
            visual = new (ObjectRun(alloc, 3)) CVisualShadow;
        } else {
            visual = new (ObjectRun(alloc, 3)) CVisualMDTVu1;
        }
    } else {
        if ((attr & kAttrShadow) != 0) {
            visual = new (ObjectRun(alloc, 3)) CVisualShadow;
        } else {
            visual = static_cast<CVisualMDTVu1 *>(new (ObjectRun(alloc, 2)) CVisualVu1);
        }
    }

    visual->Initialize();
    alloc->Align64();
    // A kept model may be skinned, posed on the GPU: its visuals keep their indices to be made skinned again from (skin_draw.hpp).
    skin_draw::Forget(visual);
    morph_draw::Forget(visual);
    // A shadow model's remake is its own (CVisualShadow): its vertex channels stay on the CPU, where its shadow volume reads them.
    if ((attr & kAttrShadow) != 0) {
        morph_draw::Refuse(visual);
    }
    const skin_draw::KeepIndices keep((attr & kAttrKeepModel) != 0 && (attr & kAttrShadow) == 0 && skin_draw::On());  // skinned, or morphed (morph_draw)

    const std::size_t         bytes = ModelDataBytes(source);
    std::vector<std::uint8_t> passing;
    ModelData                *model = nullptr;
    if ((attr & kAttrKeepModel) != 0) {
        model = PlaceModelData(alloc->Alloc(static_cast<int>(bytes / 16)), source);
        alloc->Align64();
    } else {
        passing.resize(bytes + 16);
        model = PlaceModelData(reinterpret_cast<void *>((reinterpret_cast<std::uintptr_t>(passing.data()) + 15) & ~std::uintptr_t{15}), source);
    }

    // The block is built at the allocator's next address and reserved after,
    // since only the visual knows how large it turned out.
    if ((attr & kAttrShadow) != 0) {
        static_cast<CVisualShadow *>(visual)->CreateVUdataShadow(NextBlock(alloc), model);
        visual->vu_data_buffer[0] = visual->vu_data;
        visual->vu_data_buffer[1] = visual->vu_data;
        ArrangeShadow(*model);
    } else {
        visual->CreateVUdata(NextBlock(alloc), model);
    }

    alloc->Alloc(visual->vu_size);
    dset_mds_packet += visual->vu_size;
    alloc->Align64();

    if ((attr & kAttrKeepModel) != 0) {
        visual->SetModelData(model);

        if ((attr & kAttrCopyOnDraw) != 0) {
            visual->copy_on_draw = true;
        }

        if ((attr & kAttrDoubleBuffer) != 0 && (attr & kAttrCopyOnDraw) == 0) {
            alloc->Align64();
            visual->vu_data_buffer[0] = visual->vu_data;

            if ((attr & kAttrShadow) != 0) {
                static_cast<CVisualShadow *>(visual)->CreateVUdataShadow(NextBlock(alloc), model);
            } else {
                // Only the first block is rebuilt for drawing (RemakeData), so only it can be made skinned.
                const skin_draw::KeepIndices second(false);
                visual->CreateVUdata(NextBlock(alloc), model);
            }

            alloc->Alloc(visual->vu_size);
            visual->vu_data_buffer[1] = visual->vu_data;
        } else {
            visual->vu_data_buffer[0] = visual->vu_data;
            visual->vu_data_buffer[1] = visual->vu_data;
        }
    }

    alloc->Align64();
    return visual;
}

void LoadMDSFileLOD(CFrameVu1 **frame, u_int **data, CDataAlloc2<1> *alloc, int attr) {
    for (int level = 0; level < 4; level++) {
        if (data[level] == nullptr) {
            frame[level] = nullptr;
        } else {
            frame[level] = LoadMDSFile(data[level], alloc, attr, nullptr, nullptr);
        }
    }
}

// The scene loader without drawing: each object carries a collision shape and
// the file's transform as-is.
// Route C (C4): a collision mesh's source, as MeshSourceOf makes a drawn one's: its converted records where the scene's document has them,
// else its MDT, both compared with DC_ROUTE_C_CHECK=1.
struct CollisionMeshSource {
    std::shared_ptr<const data::mesh_records::Records> records;
    std::optional<CollisionSource>                     source;
};

CollisionMeshSource CollisionSourceOf(const data::model_scenes::Scene *scene, const data::model_scenes::Frame *document, u_int *mdt) {
    CollisionMeshSource mesh;
    if (scene != nullptr && document != nullptr && document->mesh) {
        mesh.records = data::mesh_records::ReadCollision(*scene, *document->mesh);
        if (mesh.records && !mesh.records->collision) {
            data::model_index::Differs("LoadCollisionFile", scene->alias, std::format("frame {}'s mesh was converted as a drawn one", document->name));
            mesh.records = nullptr;
        }
    }
    if (!mesh.records) {
        mesh.source = CollisionSourceOfMDT(mdt);
        return mesh;
    }
    mesh.source = CollisionSourceOfRecords(*mesh.records);
    if (data::model_index::Checking()) {
        const std::optional<CollisionSource> disc = CollisionSourceOfMDT(mdt);
        std::string                          problem = disc ? "" : "the MDT's triangles run past it";
        if (disc) {
            const auto placed = [](const CollisionSource &source, std::vector<std::uint8_t> &bytes) {
                bytes.resize(CollisionDataBytes(source) + 16);
                return PlaceCollisionData(reinterpret_cast<void *>((reinterpret_cast<std::uintptr_t>(bytes.data()) + 15) & ~std::uintptr_t{15}), source);
            };
            std::vector<std::uint8_t> a;
            std::vector<std::uint8_t> b;
            problem = CollisionDataDiffers(*placed(*mesh.source, a), *placed(*disc, b));
        }
        if (!problem.empty()) {
            data::model_index::Differs("LoadCollisionFile", scene->alias, std::format("frame {}'s mesh: {}", document->name, problem));
            mesh.records = nullptr;
            mesh.source = disc;
        }
    }
    return mesh;
}

CFrameVu1 *LoadCollisionFile(u_int *data, CDataAlloc2<1> *alloc) {
    data::model_index::Check("LoadCollisionFile", data, {"model"});
    auto *header = reinterpret_cast<MDS_HEADER *>(data);

    // Route C (C2, C4, C8): the frames and their collision meshes from the scene's document, where the data holds it; the file otherwise.
    const std::shared_ptr<const data::model_scenes::Scene> scene = DocumentScene(data, header);
    const u_int                                            object_num = scene ? static_cast<u_int>(scene->frames.size()) : header->object_num;
    if (object_num == 0) {
        return nullptr;
    }

    u_char *block = alloc->Alloc(static_cast<int>(object_num * sizeof(CFrameVu1) / 16));
    auto   *frames = new (block) CFrameVu1[object_num];

    for (u_int i = 0; i < object_num; i++) {
        auto                            *object = AtOffset<MDS_OBJECT>(header, sizeof(MDS_HEADER) + (i * sizeof(MDS_OBJECT)));
        const data::model_scenes::Frame *document = scene ? &scene->frames[i] : nullptr;

        CFrameVu1 *node = &frames[i];
        node->Initialize();

        sceVu0FMATRIX matrix;

        if (document) {
            std::memcpy(matrix, document->matrix.data(), sizeof(matrix));
        } else {
            for (int col = 0; col < 4; col++) {
                for (int row = 0; row < 4; row++) {
                    matrix[row][col] = object->matrix[row][col];
                }
            }
        }

        CopyName(node->name, document ? document->name.c_str() : object->name);
        node->SetTransMatrix(matrix);

        const int parent = document ? document->parent : object->parent;
        if (parent < 0) {
            node->SetParent(nullptr);
        } else {
            node->SetParent(&frames[parent]);
        }

        if (document ? document->bounds.has_value() : object->data_ofs != 0) {
            auto *model = DiscModel(header, object, document);

            const CollisionMeshSource mesh = CollisionSourceOf(scene.get(), document, reinterpret_cast<u_int *>(model));
            // The collision audit: every collision mesh read, and whose records it took (the converter's own for it, a drawn mesh's copy
            // beside, or none: the file), so the converter can be told which meshes collision loaders read.
            if (data::model_index::Checking()) {
                const bool copy = scene && document && document->mesh && *document->mesh < scene->collision_meshes.size() &&
                                  scene->collision_meshes[*document->mesh];
                std::println(stderr, "route C check: collision {} frame {} from {}", data::model_index::AliasOf(data).value_or("?"), node->name,
                             !mesh.records ? "the file" : copy ? "a drawn mesh's copy" : "its own records");
            }
            if (mesh.source) {
                node->SetCollision(CreateCollisionMDT(*mesh.source, alloc));
            } else {
                std::println(stderr, "{}: frame {}'s collision can't be read: its triangles run past it", node->name, i);
            }
            if (document) {
                std::copy_n((*document->bounds)[0].data(), 3, node->min);
                std::copy_n((*document->bounds)[1].data(), 3, node->max);
                SetFrameCorners(node);
            } else {
                SetFrameBounds(node, model);
            }
        }
    }

    return frames;
}

CCollisionMDT *CreateCollisionMDT(const CollisionSource &source, CDataAlloc2<1> *alloc) {
    CollisionData *model = PlaceCollisionData(alloc->Alloc64(static_cast<int>(CollisionDataBytes(source) / 16)), source);

    auto *collision = new (ObjectRun(alloc, 4)) CCollisionMDT;
    collision->model = model;
    collision->CreateBBox();

    auto       *vertex = reinterpret_cast<u_long128 *>(model->vertex);
    MDT_CPOLY  *poly = model->polys;

    auto       *built = reinterpret_cast<CCPolyBox *>(alloc->Alloc(static_cast<int>(model->poly_num * sizeof(CCPolyBox) / 16)));
    const auto  poly_count = static_cast<u_int>(model->poly_num);

    for (u_int i = 0; i < poly_count; i++) {
        CCPoly &out = built[i].poly;

        std::memcpy(out.vertex[0], &vertex[poly[i].vertex[0]], sizeof(u_long128));
        std::memcpy(out.vertex[1], &vertex[poly[i].vertex[1]], sizeof(u_long128));
        std::memcpy(out.vertex[2], &vertex[poly[i].vertex[2]], sizeof(u_long128));

        const int index = poly[i].info_index;

        if (model->info == nullptr || index < 0 || index >= model->info_held) {
            std::memset(&out.info, 0, 16);
        } else {
            std::memcpy(&out.info, &model->info[index], 16);
        }

        VectorMaxMin(built[i].box.max, built[i].box.min, out.vertex[0], out.vertex[1], out.vertex[2]);
        PlaneNormal(out.normal, out.vertex[0], out.vertex[1], out.vertex[2]);
    }

    collision->mesh = built;
    collision->mesh_count = poly_count;
    if (static_cast<std::size_t>(poly_count) < source.polys.size() / 5) {
        std::println(stderr, "collision: {} of {} triangles name positions the mesh doesn't hold, left out", source.polys.size() / 5 - poly_count,
                     source.polys.size() / 5);
    }
    return collision;
}

CFrameVu1 *LoadMDSFile(u_int *data, int attr, int /*unused*/) {
    return LoadMDSFile(data, &VisualData, attr, nullptr, nullptr);
}

// Copies are assigned from their originals and then re-parented, so the
// subtree's links point into the copy.
CFrameVu1 *CopyFrameVu1(CFrameVu1 *frame, CDataAlloc2<1> *alloc) {
    if (frame == nullptr) {
        return nullptr;
    }

    auto *copy = new (ObjectRun(alloc, sizeof(CFrameVu1) / 16)) CFrameVu1;
    copy->Initialize();
    *copy = *frame;

    for (CFrame *child = frame->child; child != nullptr; child = child->brother) {
        CopyFrameVu1(static_cast<CFrameVu1 *>(child), alloc)->SetParent(copy);
    }

    return copy;
}

CFrame *CopyFrame(CFrame *frame, CDataAlloc2<1> *alloc) {
    if (frame == nullptr) {
        return nullptr;
    }

    auto *copy = new (ObjectRun(alloc, sizeof(CFrame) / 16)) CFrame;
    copy->Initialize();
    *copy = *frame;

    for (CFrame *child = frame->child; child != nullptr; child = child->brother) {
        CopyFrame(child, alloc)->SetParent(copy);
    }

    return copy;
}

void LoadLODData(CFrameVu1 ** /*frame*/, char ** /*name*/, u_int * /*data*/, int /*attr*/) {
}

CFrameVu1 *LoadCollisionFile(u_int *data) {
    return LoadCollisionFile(data, &VisualData);
}

int CCollision::GetPolygon(int /*index*/, sceVu0FMATRIX /*v0*/, sceVu0FMATRIX /*v1*/, sceVu0FMATRIX /*v2*/) {
    return 0;
}

int CCollision::GetMaxY(float * /*position*/) {
    return 0;
}

int CCollision::Intersection(float * /*from*/, float * /*to*/, float * /*hit*/) {
    return 0;
}

int CCollision::PickUpNearPoly(CCPoly * /*poly*/) {
    return 0;
}

int CCollision::PickUpNearPoly(CCPoly * /*poly*/, const CBoxVu0 & /*box*/) {
    return 0;
}

int CCollision::PickUpNearPoly(CCPoly * /*poly*/, float * /*position*/, float /*radius*/) {
    return 0;
}

void CCollision::Initialize() {
}

} // namespace dc::game
