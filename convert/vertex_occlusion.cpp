#include "vertex_occlusion.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <numeric>
#include <optional>
#include <thread>

#include "model_math.hpp"

namespace noktus::convert {

namespace {

using Json = nlohmann::json;
using Point = std::array<float, 3>;

// 32 directions about +z, cosine-weighted (Hammersley's points, r = sqrt(u)), worked out once: no trigonometry here, so the same bytes
// everywhere.
constexpr std::array<Point, 32> kDirections = {{
    {0.1243981f, 0.0122521f, 0.9921567f},   {-0.2154638f, -0.0212213f, 0.9762812f}, {-0.0273966f, 0.2781626f, 0.9601432f},
    {0.0324161f, -0.3291264f, 0.9437293f},  {0.2378975f, 0.2898789f, 0.9270248f},   {-0.2630056f, -0.3204732f, 0.9100137f},
    {-0.3483911f, 0.2859172f, 0.8926786f},  {0.3742321f, -0.3071243f, 0.8750000f},  {0.4545318f, 0.2429523f, 0.8569568f},
    {-0.4805257f, -0.2568463f, 0.8385255f}, {-0.2700264f, 0.5051839f, 0.8196798f},  {0.2825924f, -0.5286932f, 0.8003905f},
    {0.1814279f, 0.5980877f, 0.7806247f},   {-0.1885454f, -0.6215510f, 0.7603453f}, {-0.6441602f, 0.1954039f, 0.7395100f},
    {0.6660023f, -0.2020296f, 0.7180703f},  {0.6871505f, 0.2084448f, 0.6959705f},   {-0.7076669f, -0.2146684f, 0.6731456f},
    {-0.2207166f, 0.7276051f, 0.6495191f},  {0.2266034f, -0.7470113f, 0.6250000f},  {0.3773015f, 0.7058814f, 0.5994789f},
    {-0.3863944f, -0.7228931f, 0.5728220f}, {-0.7395135f, 0.3952782f, 0.5448624f},  {0.7557684f, -0.4039667f, 0.5153882f},
    {0.6763841f, 0.5550941f, 0.4841229f},   {-0.6900499f, -0.5663093f, 0.4506939f}, {-0.5773066f, 0.7034501f, 0.4145781f},
    {0.5880983f, -0.7165999f, 0.3750000f},  {0.0925016f, 0.9391850f, 0.3307189f},   {-0.0941105f, -0.9555199f, 0.2795085f},
    {-0.9715801f, 0.0956923f, 0.2165064f},  {0.9873792f, -0.0972484f, 0.1250000f},
}};

Point Sub(const Point &a, const Point &b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Point Cross(const Point &a, const Point &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

float Dot(const Point &a, const Point &b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// A box of triangles, and either its two children (first, first + 1) or its triangles (first, count of them in the order).
struct Node {
    Point         low;
    Point         high;
    std::uint32_t first = 0;
    std::uint32_t count = 0; // 0: an inner node
};

class Bvh {
public:
    explicit Bvh(const Occluders &occluders) : occluders_(occluders) {
        const std::size_t triangles = occluders.indices.size() / 3;
        order_.resize(triangles);
        std::iota(order_.begin(), order_.end(), 0u);
        centres_.resize(triangles);
        for (std::size_t t = 0; t < triangles; t++) {
            const Point &a = Corner(t, 0);
            const Point &b = Corner(t, 1);
            const Point &c = Corner(t, 2);
            for (int k = 0; k < 3; k++) {
                centres_[t][k] = a[k] + b[k] + c[k];
            }
        }
        if (triangles != 0) {
            nodes_.push_back({});
            Build(0, 0, static_cast<std::uint32_t>(triangles));
        }
    }

    // The nearest hit's distance along the ray, below `reach`; none past it.
    std::optional<float> Nearest(const Point &origin, const Point &direction, float reach) const {
        if (nodes_.empty()) {
            return std::nullopt;
        }
        Point inverse;
        for (int k = 0; k < 3; k++) {
            inverse[k] = direction[k] != 0.0f ? 1.0f / direction[k] : std::numeric_limits<float>::infinity();
        }
        float                       best = reach;
        bool                        hit = false;
        std::array<std::uint32_t, 64> stack;
        std::size_t                 depth = 0;
        stack[depth++] = 0;
        while (depth != 0) {
            const Node &node = nodes_[stack[--depth]];
            if (!Enters(node, origin, inverse, best)) {
                continue;
            }
            if (node.count == 0) {
                if (depth + 2 > stack.size()) {
                    continue; // deeper than any model's tree; never on the disc
                }
                // The nearer child first, so the nearest hit is found early and closes off more of the tree.
                const std::optional<float> a = Entry(nodes_[node.first], origin, inverse, best);
                const std::optional<float> b = Entry(nodes_[node.first + 1], origin, inverse, best);
                if (a && b) {
                    const bool second_first = *b < *a;
                    stack[depth++] = second_first ? node.first : node.first + 1;
                    stack[depth++] = second_first ? node.first + 1 : node.first;
                } else if (a || b) {
                    stack[depth++] = a ? node.first : node.first + 1;
                }
                continue;
            }
            for (std::uint32_t i = node.first; i < node.first + node.count; i++) {
                if (const std::optional<float> t = Crosses(order_[i], origin, direction); t && *t < best) {
                    best = *t;
                    hit = true;
                }
            }
        }
        return hit ? std::optional(best) : std::nullopt;
    }

private:
    const Point &Corner(std::size_t triangle, int corner) const {
        return occluders_.positions[occluders_.indices[triangle * 3 + corner]];
    }

    void Build(std::uint32_t at, std::uint32_t first, std::uint32_t count) {
        Node node;
        node.low = {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
        node.high = {-node.low[0], -node.low[1], -node.low[2]};
        Point centre_low = node.low;
        Point centre_high = node.high;
        for (std::uint32_t i = first; i < first + count; i++) {
            for (int corner = 0; corner < 3; corner++) {
                const Point &p = Corner(order_[i], corner);
                for (int k = 0; k < 3; k++) {
                    node.low[k] = std::min(node.low[k], p[k]);
                    node.high[k] = std::max(node.high[k], p[k]);
                }
            }
            for (int k = 0; k < 3; k++) {
                centre_low[k] = std::min(centre_low[k], centres_[order_[i]][k]);
                centre_high[k] = std::max(centre_high[k], centres_[order_[i]][k]);
            }
        }
        if (count <= 4) {
            node.first = first;
            node.count = count;
            nodes_[at] = node;
            return;
        }
        int axis = 0;
        for (int k = 1; k < 3; k++) {
            if (centre_high[k] - centre_low[k] > centre_high[axis] - centre_low[axis]) {
                axis = k;
            }
        }
        // Halved at the median along the widest spread of centres, ties by the triangle's place: the same tree on every standard library.
        const auto begin = order_.begin() + first;
        std::stable_sort(begin, begin + count, [&](std::uint32_t a, std::uint32_t b) {
            return centres_[a][axis] < centres_[b][axis] || (centres_[a][axis] == centres_[b][axis] && a < b);
        });
        const auto children = static_cast<std::uint32_t>(nodes_.size());
        nodes_.push_back({});
        nodes_.push_back({});
        node.first = children;
        node.count = 0;
        nodes_[at] = node;
        const std::uint32_t half = count / 2;
        Build(children, first, half);
        Build(children + 1, first + half, count - half);
    }

    static bool Enters(const Node &node, const Point &origin, const Point &inverse, float reach) {
        return Entry(node, origin, inverse, reach).has_value();
    }

    // Where the ray enters the node's box, before `reach`; none if it misses it.
    static std::optional<float> Entry(const Node &node, const Point &origin, const Point &inverse, float reach) {
        float near = 0.0f;
        float far = reach;
        for (int k = 0; k < 3; k++) {
            float a = (node.low[k] - origin[k]) * inverse[k];
            float b = (node.high[k] - origin[k]) * inverse[k];
            if (std::isnan(a) || std::isnan(b)) {
                // Parallel to the slab, from its edge: inside it or not.
                if (origin[k] < node.low[k] || origin[k] > node.high[k]) {
                    return std::nullopt;
                }
                continue;
            }
            if (a > b) {
                std::swap(a, b);
            }
            near = std::max(near, a);
            far = std::min(far, b);
        }
        return near <= far ? std::optional(near) : std::nullopt;
    }

    // Moller and Trumbore's test, both faces: the distance where the ray crosses the triangle. From 0 on: a ray leaves its own surface (lifted
    // off it, every direction above it), so what it meets at 0 is another, as the floor at a wall's foot.
    std::optional<float> Crosses(std::uint32_t triangle, const Point &origin, const Point &direction) const {
        const Point &a = Corner(triangle, 0);
        const Point  ab = Sub(Corner(triangle, 1), a);
        const Point  ac = Sub(Corner(triangle, 2), a);
        const Point  p = Cross(direction, ac);
        const float  det = Dot(ab, p);
        if (std::abs(det) < 1e-12f) {
            return std::nullopt;
        }
        const float inv = 1.0f / det;
        const Point s = Sub(origin, a);
        const float u = Dot(s, p) * inv;
        if (u < 0.0f || u > 1.0f) {
            return std::nullopt;
        }
        const Point q = Cross(s, ab);
        const float v = Dot(direction, q) * inv;
        if (v < 0.0f || u + v > 1.0f) {
            return std::nullopt;
        }
        const float t = Dot(ac, q) * inv;
        return t > -1e-4f ? std::optional(std::max(t, 0.0f)) : std::nullopt;
    }

    const Occluders            &occluders_;
    std::vector<std::uint32_t> order_;
    std::vector<Point>         centres_;
    std::vector<Node>          nodes_;
};

// An orthonormal frame about a unit normal without trigonometry (Duff and others, 2017).
std::array<Point, 2> Frame(const Point &n) {
    const float sign = n[2] >= 0.0f ? 1.0f : -1.0f;
    const float a = -1.0f / (sign + n[2]);
    const float b = n[0] * n[1] * a;
    return {{{1.0f + sign * n[0] * n[0] * a, sign * b, -sign * n[0]}, {b, sign + n[1] * n[1] * a, -n[1]}}};
}

// A glTF accessor's elements as floats, `width` of them each (float components only); empty where it isn't one this reads.
std::vector<float> ReadFloats(const GltfDocument &gltf, std::size_t accessor, std::size_t width) {
    const Json &a = gltf.doc["accessors"][accessor];
    if (a.value("componentType", 0) != 5126 || !a.contains("bufferView") || a.contains("sparse")) {
        return {};
    }
    const Json       &view = gltf.doc["bufferViews"][a["bufferView"].get<std::size_t>()];
    const std::size_t buffer = view.value("buffer", std::size_t{0});
    if (buffer >= gltf.buffers.size()) {
        return {};
    }
    const std::size_t count = a.value("count", std::size_t{0});
    const std::size_t stride = view.value("byteStride", width * 4);
    const std::size_t start = view.value("byteOffset", std::size_t{0}) + a.value("byteOffset", std::size_t{0});
    const Bytes      &bytes = gltf.buffers[buffer];
    if (count != 0 && start + (count - 1) * stride + width * 4 > bytes.size()) {
        return {};
    }
    std::vector<float> out(count * width);
    for (std::size_t i = 0; i < count; i++) {
        std::memcpy(&out[i * width], bytes.data() + start + i * stride, width * 4);
    }
    return out;
}

std::vector<std::uint32_t> ReadIndices(const GltfDocument &gltf, std::size_t accessor) {
    const Json &a = gltf.doc["accessors"][accessor];
    const int   type = a.value("componentType", 0);
    const std::size_t size = type == 5121 ? 1 : (type == 5123 ? 2 : (type == 5125 ? 4 : 0));
    if (size == 0 || !a.contains("bufferView")) {
        return {};
    }
    const Json       &view = gltf.doc["bufferViews"][a["bufferView"].get<std::size_t>()];
    const std::size_t buffer = view.value("buffer", std::size_t{0});
    const std::size_t count = a.value("count", std::size_t{0});
    const std::size_t start = view.value("byteOffset", std::size_t{0}) + a.value("byteOffset", std::size_t{0});
    if (buffer >= gltf.buffers.size() || start + count * size > gltf.buffers[buffer].size()) {
        return {};
    }
    std::vector<std::uint32_t> out(count);
    for (std::size_t i = 0; i < count; i++) {
        std::uint32_t value = 0;
        std::memcpy(&value, gltf.buffers[buffer].data() + start + i * size, size); // little-endian, as glTF is
        out[i] = value;
    }
    return out;
}

// An accessor's unsigned integer elements, `width` a vertex (a skin's joints), by its stride.
std::vector<std::uint32_t> ReadUints(const GltfDocument &gltf, std::size_t accessor, std::size_t width) {
    const Json       &a = gltf.doc["accessors"][accessor];
    const int         type = a.value("componentType", 0);
    const std::size_t size = type == 5121 ? 1 : (type == 5123 ? 2 : (type == 5125 ? 4 : 0));
    if (size == 0 || !a.contains("bufferView")) {
        return {};
    }
    const Json       &view = gltf.doc["bufferViews"][a["bufferView"].get<std::size_t>()];
    const std::size_t buffer = view.value("buffer", std::size_t{0});
    const std::size_t count = a.value("count", std::size_t{0});
    const std::size_t stride = view.value("byteStride", width * size);
    const std::size_t start = view.value("byteOffset", std::size_t{0}) + a.value("byteOffset", std::size_t{0});
    if (buffer >= gltf.buffers.size() || (count != 0 && start + (count - 1) * stride + width * size > gltf.buffers[buffer].size())) {
        return {};
    }
    std::vector<std::uint32_t> out(count * width);
    for (std::size_t i = 0; i < count; i++) {
        for (std::size_t k = 0; k < width; k++) {
            std::uint32_t value = 0;
            std::memcpy(&value, gltf.buffers[buffer].data() + start + i * stride + k * size, size); // little-endian, as glTF is
            out[i * width + k] = value;
        }
    }
    return out;
}

Matrix Local(const Json &node) {
    if (node.contains("matrix")) {
        Matrix m{};
        for (std::size_t i = 0; i < 16; i++) {
            m[i] = node["matrix"][i].get<float>();
        }
        return m;
    }
    Matrix m = Identity();
    const Json t = node.value("translation", Json::array({0.0f, 0.0f, 0.0f}));
    const Json r = node.value("rotation", Json::array({0.0f, 0.0f, 0.0f, 1.0f}));
    const Json s = node.value("scale", Json::array({1.0f, 1.0f, 1.0f}));
    const Basis turn = RotationBasis({r[0].get<float>(), r[1].get<float>(), r[2].get<float>(), r[3].get<float>()});
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            m[column * 4 + row] = turn[row][column] * s[column].get<float>();
        }
        m[12 + row] = t[row].get<float>();
    }
    return m;
}

Point Place(const Matrix &m, const Point &p) {
    return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
            m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}

// A normal through a node: by its turn's cofactors, which an uneven scale bends as it should, turned back where the node mirrors (the
// cofactors are the determinant times the inverse transpose); made unit again.
std::optional<Point> Turn(const Matrix &m, const Point &n) {
    const Point x = {m[0], m[1], m[2]};
    const Point y = {m[4], m[5], m[6]};
    const Point z = {m[8], m[9], m[10]};
    const Point cx = Cross(y, z);
    const Point cy = Cross(z, x);
    const Point cz = Cross(x, y);
    const float side = Dot(x, cx) < 0.0f ? -1.0f : 1.0f;
    const Point out = {side * (cx[0] * n[0] + cy[0] * n[1] + cz[0] * n[2]), side * (cx[1] * n[0] + cy[1] * n[1] + cz[1] * n[2]),
                       side * (cx[2] * n[0] + cy[2] * n[1] + cz[2] * n[2])};
    const float length = std::sqrt(Dot(out, out));
    if (!(length > 1e-12f)) {
        return std::nullopt;
    }
    return Point{out[0] / length, out[1] / length, out[2] / length};
}


// One vertex's share of the sky, into `out` (left as it is for a vertex without a normal).
void Bake(const Bvh &bvh, const Point &point, const Point &n, float reach, float &out) {
    const float  length = std::sqrt(Dot(n, n));
    if (!(length > 1e-6f)) {
        return;
    }
    const Point                unit = {n[0] / length, n[1] / length, n[2] / length};
    const std::array<Point, 2> frame = Frame(unit);
    // Lifted a little off its surface, so its own triangles don't close it.
    const Point origin = {point[0] + unit[0] * 0.01f, point[1] + unit[1] * 0.01f, point[2] + unit[2] * 0.01f};
    float       closed = -0.0f;
    for (const Point &d : kDirections) {
        const Point direction = {frame[0][0] * d[0] + frame[1][0] * d[1] + unit[0] * d[2], frame[0][1] * d[0] + frame[1][1] * d[1] + unit[1] * d[2],
                                 frame[0][2] * d[0] + frame[1][2] * d[1] + unit[2] * d[2]};
        if (const std::optional<float> t = bvh.Nearest(origin, direction, reach)) {
            const float near = 1.0f - *t / reach;
            closed += near * near;
        }
    }
    out = 1.0f - closed / static_cast<float>(kDirections.size());
}

} // namespace

std::vector<float> VertexOcclusion(const Occluders &occluders, std::span<const Point> points, std::span<const Point> normals, float reach) {
    const Bvh          bvh(occluders);
    std::vector<float> out(points.size(), 1.0f);
    // Each vertex on its own, so a large model's are shared among threads (a town's whole scene is one model): the same answer whichever does it.
    constexpr std::size_t kSlice = 4096;
    const std::size_t     slices = (points.size() + kSlice - 1) / kSlice;
    std::atomic<std::size_t> next = 0;
    const auto work = [&] {
        for (std::size_t slice = next++; slice < slices; slice = next++) {
            for (std::size_t i = slice * kSlice; i < std::min(points.size(), (slice + 1) * kSlice); i++) {
                Bake(bvh, points[i], normals[i], reach, out[i]);
            }
        }
    };
    const std::size_t helpers = std::min<std::size_t>(slices, std::max(1u, std::thread::hardware_concurrency())) - (slices != 0 ? 1 : 0);
    std::vector<std::jthread> threads;
    for (std::size_t t = 0; t < helpers; t++) {
        threads.emplace_back(work);
    }
    work();
    threads.clear();
    return out;
}

bool AnimatedModel(std::string_view path) {
    std::string lower(path);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    for (const std::string_view folder : {"chara/", "dun/monstor/", "dun/mainchara/", "commenu/shopchara/"}) {
        if (lower.starts_with(folder)) {
            return true;
        }
    }
    return lower.find("/chara/") != std::string::npos;
}

std::size_t BakeVertexOcclusion(GltfDocument &gltf, float share) {
    Json &doc = gltf.doc;
    if (!doc.contains("meshes") || !doc.contains("nodes") || !doc.contains("accessors")) {
        return 0;
    }
    // Baked already: a character's bundle is published again to place motions from other packs (PublishExternal).
    for (const Json &mesh : doc["meshes"]) {
        for (const Json &primitive : mesh.value("primitives", Json::array())) {
            if (primitive.contains("attributes") && primitive["attributes"].contains("_OCCLUSION")) {
                return 0;
            }
        }
    }
    // Each node's place at rest, from the roots down.
    const std::size_t   node_count = doc["nodes"].size();
    std::vector<Matrix> world(node_count, Identity());
    std::vector<bool>   placed(node_count, false);
    std::vector<int>    parent(node_count, -1);
    for (std::size_t n = 0; n < node_count; n++) {
        if (doc["nodes"][n].contains("children")) {
            for (const Json &child : doc["nodes"][n]["children"]) {
                if (child.get<std::size_t>() < node_count) {
                    parent[child.get<std::size_t>()] = static_cast<int>(n);
                }
            }
        }
    }
    const auto place = [&](auto &self, std::size_t n, int depth) -> const Matrix & {
        if (!placed[n]) {
            const Matrix local = Local(doc["nodes"][n]);
            world[n] = parent[n] >= 0 && depth < 256 ? Multiply(self(self, static_cast<std::size_t>(parent[n]), depth + 1), local) : local;
            placed[n] = true;
        }
        return world[n];
    };
    // Each skin's joints at rest: what carries a vertex from its bind to its rest pose.
    std::vector<std::vector<Matrix>> rest_skins;
    if (doc.contains("skins")) {
        for (const Json &skin : doc["skins"]) {
            std::vector<Matrix> joints;
            const std::vector<float> binds = skin.contains("inverseBindMatrices") ? ReadFloats(gltf, skin["inverseBindMatrices"].get<std::size_t>(), 16)
                                                                                  : std::vector<float>{};
            for (std::size_t j = 0; j < skin["joints"].size(); j++) {
                Matrix bind = Identity();
                if (binds.size() >= (j + 1) * 16) {
                    std::copy_n(binds.begin() + static_cast<std::ptrdiff_t>(j * 16), 16, bind.begin());
                }
                const std::size_t joint = skin["joints"][j].get<std::size_t>();
                joints.push_back(joint < node_count ? Multiply(place(place, joint, 0), bind) : bind);
            }
            rest_skins.push_back(std::move(joints));
        }
    }

    // A primitive's part in a scene's bake.
    struct Taking {
        std::size_t mesh;
        std::size_t primitive;
        std::size_t first; // its vertices' place among the scene's
        std::size_t count;
    };
    Bytes       bytes;
    std::size_t baked = 0;
    std::set<std::pair<std::size_t, std::size_t>> done; // a mesh drawn in two scenes is baked in the first
    const std::size_t buffer = gltf.buffers.size();
    // Without scenes, one of every root.
    const Json        scenes = doc.contains("scenes") ? doc["scenes"] : Json::array({Json::object()});
    for (const Json &scene : scenes) {
        // The scene's nodes: a character's bundle holds its shadow model as a scene of its own, which mustn't close its body in.
        std::vector<std::size_t> nodes;
        std::vector<std::size_t> stack;
        if (scene.contains("nodes")) {
            for (const Json &root : scene["nodes"]) {
                stack.push_back(root.get<std::size_t>());
            }
        } else {
            for (std::size_t n = 0; n < node_count; n++) {
                if (parent[n] < 0) {
                    stack.push_back(n);
                }
            }
        }
        std::set<std::size_t> seen;
        while (!stack.empty()) {
            const std::size_t n = stack.back();
            stack.pop_back();
            if (n >= node_count || !seen.insert(n).second) {
                continue;
            }
            nodes.push_back(n);
            if (doc["nodes"][n].contains("children")) {
                for (const Json &child : doc["nodes"][n]["children"]) {
                    stack.push_back(child.get<std::size_t>());
                }
            }
        }
        std::ranges::sort(nodes);

        std::vector<Taking> taking;
        Occluders           occluders;
        std::vector<Point>  normals;
        for (const std::size_t n : nodes) {
            const Json &node = doc["nodes"][n];
            if (!node.contains("mesh")) {
                continue;
            }
            const std::size_t m = node["mesh"].get<std::size_t>();
            if (m >= doc["meshes"].size()) {
                continue;
            }
            const Json &mesh = doc["meshes"][m];
            if (mesh.contains("extras") && mesh["extras"].is_object() && mesh["extras"].contains("collision")) {
                continue;
            }
            const std::optional<std::size_t> skin = node.contains("skin") ? std::optional(node["skin"].get<std::size_t>()) : std::nullopt;
            const Matrix &at = place(place, n, 0);
            for (std::size_t p = 0; p < mesh["primitives"].size(); p++) {
                const Json &primitive = mesh["primitives"][p];
                const Json &attributes = primitive["attributes"];
                if (primitive.value("mode", 4) != 4 || !attributes.contains("POSITION") || !attributes.contains("NORMAL") || !primitive.contains("indices")) {
                    continue;
                }
                const std::vector<float>         positions = ReadFloats(gltf, attributes["POSITION"].get<std::size_t>(), 3);
                const std::vector<float>         vertex_normals = ReadFloats(gltf, attributes["NORMAL"].get<std::size_t>(), 3);
                const std::vector<std::uint32_t> indices = ReadIndices(gltf, primitive["indices"].get<std::size_t>());
                const std::size_t                count = positions.size() / 3;
                if (count == 0 || vertex_normals.size() != positions.size() || std::ranges::any_of(indices, [&](std::uint32_t i) { return i >= count; })) {
                    continue;
                }
                // A skinned primitive at rest: each vertex carried by its joints' rest from its bind, as linear blend skinning poses it.
                std::vector<Matrix> carriers(count, at);
                if (skin && *skin < rest_skins.size()) {
                    const std::vector<Matrix> &joints = rest_skins[*skin];
                    std::vector<float>         blend(count * 16, -0.0f);
                    std::vector<float>         total(count, -0.0f);
                    for (std::size_t set = 0; set < 2; set++) {
                        const std::string joint_name = "JOINTS_" + std::to_string(set);
                        const std::string weight_name = "WEIGHTS_" + std::to_string(set);
                        if (!attributes.contains(joint_name) || !attributes.contains(weight_name)) {
                            continue;
                        }
                        const std::vector<std::uint32_t> js = ReadUints(gltf, attributes[joint_name].get<std::size_t>(), 4);
                        const std::vector<float>         ws = ReadFloats(gltf, attributes[weight_name].get<std::size_t>(), 4);
                        if (js.size() != count * 4 || ws.size() != count * 4) {
                            continue;
                        }
                        for (std::size_t v = 0; v < count; v++) {
                            for (std::size_t k = 0; k < 4; k++) {
                                const float w = ws[v * 4 + k];
                                if (w > 0.0f && js[v * 4 + k] < joints.size()) {
                                    for (std::size_t e = 0; e < 16; e++) {
                                        blend[v * 16 + e] += w * joints[js[v * 4 + k]][e];
                                    }
                                    total[v] += w;
                                }
                            }
                        }
                    }
                    for (std::size_t v = 0; v < count; v++) {
                        if (total[v] > 0.0f) {
                            for (std::size_t e = 0; e < 16; e++) {
                                carriers[v][e] = blend[v * 16 + e] / total[v]; // weights that don't sum to 1 don't scale it
                            }
                        }
                    }
                }
                const auto first = static_cast<std::uint32_t>(occluders.positions.size());
                for (std::size_t v = 0; v < count; v++) {
                    occluders.positions.push_back(Place(carriers[v], {positions[v * 3], positions[v * 3 + 1], positions[v * 3 + 2]}));
                    normals.push_back(Turn(carriers[v], {vertex_normals[v * 3], vertex_normals[v * 3 + 1], vertex_normals[v * 3 + 2]}).value_or(Point{}));
                }
                for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
                    occluders.indices.push_back(first + indices[i]);
                    occluders.indices.push_back(first + indices[i + 1]);
                    occluders.indices.push_back(first + indices[i + 2]);
                }
                if (done.insert({m, p}).second) {
                    taking.push_back({m, p, first, count});
                }
            }
        }
        if (taking.empty()) {
            continue;
        }
        // How far the rays reach: a share of the model's size, so a mouse's creases are its own as a giant's are.
        Point low = occluders.positions.front();
        Point high = low;
        for (const Point &p : occluders.positions) {
            for (int k = 0; k < 3; k++) {
                low[k] = std::min(low[k], p[k]);
                high[k] = std::max(high[k], p[k]);
            }
        }
        const float size = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
        if (!(size > 0.0f)) {
            continue;
        }
        // Smoothed as the shape is, not as its pieces are: the game's meshes come in strips, a corner split among them with normals of its
        // own, so every vertex at one place facing the same side is baked once, facing the way its pieces face together, and shares the
        // answer. The two sides of a card (a brim, hair) stay apart.
        std::map<std::array<std::int64_t, 3>, std::vector<std::size_t>> welded; // the groups at each place
        std::vector<std::size_t>                                       group(occluders.positions.size());
        std::vector<Point>                                             points;
        std::vector<Point>                                             facing;
        std::vector<Point>                                             first_facing; // each group's first normal, which says its side
        const float                                                    grid = size * 1e-4f;
        for (std::size_t v = 0; v < occluders.positions.size(); v++) {
            const Point &p = occluders.positions[v];
            const std::array<std::int64_t, 3> key = {std::llround(p[0] / grid), std::llround(p[1] / grid), std::llround(p[2] / grid)};
            std::vector<std::size_t> &here = welded[key];
            const auto side = std::ranges::find_if(here, [&](std::size_t g) { return Dot(first_facing[g], normals[v]) > 0.0f; });
            std::size_t g = 0;
            if (side != here.end()) {
                g = *side;
            } else {
                g = points.size();
                here.push_back(g);
                points.push_back(p);
                facing.push_back({-0.0f, -0.0f, -0.0f});
                first_facing.push_back(normals[v]);
            }
            group[v] = g;
            Point &sum = facing[g];
            sum = {sum[0] + normals[v][0], sum[1] + normals[v][1], sum[2] + normals[v][2]};
        }
        const std::vector<float> sampled = VertexOcclusion(occluders, points, facing, size * share);

        for (const Taking &t : taking) {
            while (bytes.size() % 4 != 0) {
                bytes.push_back(0);
            }
            const std::size_t offset = bytes.size();
            for (std::size_t v = 0; v < t.count; v++) {
                bytes.push_back(static_cast<unsigned char>(std::lround(std::clamp(sampled[group[t.first + v]], 0.0f, 1.0f) * 255.0f)));
            }
            doc["bufferViews"].push_back({{"buffer", buffer}, {"byteOffset", offset}, {"byteLength", t.count}});
            doc["accessors"].push_back({{"bufferView", doc["bufferViews"].size() - 1}, {"componentType", 5121}, {"normalized", true},
                                        {"count", t.count}, {"type", "SCALAR"}});
            doc["meshes"][t.mesh]["primitives"][t.primitive]["attributes"]["_OCCLUSION"] = doc["accessors"].size() - 1;
            baked += t.count;
        }
    }
    if (bytes.empty()) {
        return 0;
    }
    doc["buffers"].push_back({{"byteLength", bytes.size()}});
    gltf.buffers.push_back(std::move(bytes));
    return baked;
}

} // namespace noktus::convert
