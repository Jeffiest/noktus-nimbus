#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "noktus/scene.hpp"

namespace noktus {

/**
 * What the game drew and changed in a tick, in order. Plain data with no GPU state. Playing it also applies its updates and copies, which can only
 * happen once, and it names what existed when it was recorded, so it can't simply be played a second time.
 */
struct Tick {
    struct DrawTo {
        TextureId target = TextureId::None;
    };
    struct Clear {
        Color               color;
        bool                clear_color = false;
        float               depth = 0.0f;
        bool                clear_depth = false;
        std::optional<Rect> area;
    };
    struct ClearShadowVolumes {};
    struct Mesh {
        std::uint32_t index = 0; /**< Into meshes. */
    };
    struct Flat {
        std::uint32_t index = 0; /**< Into flats. */
    };
    struct UpdateMesh {
        MeshId        mesh = MeshId::None;
        std::uint32_t first = 0;
        std::uint32_t first_vertex = 0; /**< Into vertices. */
        std::uint32_t vertex_count = 0;
    };
    struct UpdateTexture {
        TextureId     texture = TextureId::None;
        std::uint32_t level = 0;
        TexelRect     rect;
        std::size_t   first_byte = 0; /**< Into pixels. */
    };
    struct Blit {
        TextureId from = TextureId::None;
        TexelRect from_rect;
        TextureId to = TextureId::None;
        TexelRect to_rect;
        Filter    filter = Filter::Linear;
    };
    struct GrabScreen {
        TextureId surface = TextureId::None;
    };
    struct CopySceneDepth {
        Rect source;
    };
    using Command = std::variant<DrawTo, Clear, ClearShadowVolumes, Mesh, Flat, UpdateMesh, UpdateTexture, Blit, GrabScreen, CopySceneDepth>;

    /** A mesh draw, and where to find what's particular to it. */
    struct MeshRecord {
        MeshDraw      draw;
        std::uint32_t camera = 0;       /**< Into cameras. */
        bool          immediate = false; /**< Its vertices and indices live in this tick. */
        std::uint32_t first_vertex = 0;
        std::uint32_t vertex_count = 0;
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
    };

    /** A 2D draw, its vertices held in flat_vertices. */
    struct FlatRecord {
        Primitive2D   primitive = Primitive2D::Quads;
        Material      material;
        Layer2D       layer = Layer2D::Ui;
        Anchor        anchor;
        std::uint32_t first_vertex = 0;
        std::uint32_t vertex_count = 0;
    };

    static constexpr std::size_t kKeptPixelBytes = 32u << 20; // a load can need far more, once

    std::vector<Command>       commands;
    std::vector<Camera>        cameras;
    std::vector<MeshRecord>    meshes;
    std::vector<FlatRecord>    flats;
    std::vector<Vertex3D>      vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Vertex2D>      flat_vertices;
    std::vector<std::uint8_t>  pixels;

    /** Empties it, keeping the memory for the next tick, unless a load made its pixels far larger than a tick needs. */
    void Reset() {
        commands.clear();
        cameras.clear();
        meshes.clear();
        flats.clear();
        vertices.clear();
        indices.clear();
        flat_vertices.clear();
        pixels.clear();
        if (pixels.capacity() > 2 * kKeptPixelBytes) { // a vector can overshoot what it holds by double
            pixels.shrink_to_fit();
        }
    }

    /** The camera in force, added if it differs from the last. */
    std::uint32_t CameraIndex(const Camera &camera) {
        if (cameras.empty() || cameras.back().view != camera.view || cameras.back().projection != camera.projection) {
            cameras.push_back(camera);
        }
        return static_cast<std::uint32_t>(cameras.size() - 1);
    }

    std::span<const Vertex3D> Vertices(std::uint32_t first, std::uint32_t count) const { return std::span(vertices).subspan(first, count); }
    std::span<const std::uint32_t> Indices(const MeshRecord &record) const { return std::span(indices).subspan(record.first_index, record.index_count); }
    std::span<const Vertex2D> FlatVertices(const FlatRecord &record) const { return std::span(flat_vertices).subspan(record.first_vertex, record.vertex_count); }
};

} // namespace noktus
