#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_window.hpp"

// Light on a lit mesh, worked out for each pixel: across a face as well as at its corners; on a solid mesh with the linear scene, in linear light, as modern
// games light, and past the game's clamps; never NaN where a face's corners turn opposite ways.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

struct Lit {
    float          light = 1.0f;   // the light's colour, grey, shining straight at the quad
    float          ambient = 0.0f; // the ambient, grey
    noktus::Vec3   left_normal = {0, 0, -1};
    noktus::Vec3   right_normal = {0, 0, -1};
    float          opacity = 1.0f; // less than 1: a see-through mesh, which blends
    noktus::Vec3   light_direction = {0, 0, 1}; // where the light shines: down the view unless asked
    float          second_light = 0.0f; // a second light, grey, shining as the first
    noktus::Vec3   up = {0, 0, 0};      // the scene's up (SceneLight), none unless asked
    float          ground = 1.0f;       // the scene's ambient from below, as a share of that from above
};

// A white quad over the whole frame, its left corners turned one way and its right another, lit by one light. Returns the red
// level at the middle and at the left edge, along the middle row.
std::array<int, 2> Draw(bool linear, const Lit &lit) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = linear;
    auto renderer = noktus::CreateVulkanRenderer(host);
    renderer->SetCamera({kIdentity, kIdentity});
    renderer->SetSceneLight({.up = lit.up, .ground = lit.ground});
    const noktus::TextureId           white = renderer->CreateTexture({.name = "white", .width = 1, .height = 1, .has_alpha = false});
    const std::array<std::uint8_t, 4> texel = {255, 255, 255, 255};
    renderer->UpdateTexture(white, 0, {0, 0, 1, 1}, texel);

    // Vertex colours run to 2, as the game's do: 1 is the art's own brightness.
    const noktus::Color                    colour = {1, 1, 1, 1};
    const std::array<noktus::Vertex3D, 4>  quad = {noktus::Vertex3D{.position = {-1, -1, 0.5f}, .normal = lit.left_normal, .u = 0, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {1, -1, 0.5f}, .normal = lit.right_normal, .u = 1, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {1, 1, 0.5f}, .normal = lit.right_normal, .u = 1, .v = 1, .color = colour},
                                                   noktus::Vertex3D{.position = {-1, 1, 0.5f}, .normal = lit.left_normal, .u = 0, .v = 1, .color = colour}};
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       draw;
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.albedo = white;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.lit = true;
    draw.material.fogged = false;
    draw.material.tint = {1, 1, 1, 1};
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual; // tested against depth, as a wall is: what ignores depth is the screen's
    draw.material.depth_write = lit.opacity >= 1.0f;
    draw.material.blend = lit.opacity >= 1.0f ? noktus::Blend::Opaque : noktus::Blend::Alpha;
    draw.ambient_tint = {1, 1, 1, 1};
    draw.opacity = lit.opacity;
    draw.vertex_colors = true;
    draw.index_count = 6;
    draw.lighting.ambient = {lit.ambient, lit.ambient, lit.ambient, 1};
    draw.lighting.light_count = lit.second_light > 0.0f ? 2 : 1;
    draw.lighting.lights[0].direction = lit.light_direction;
    draw.lighting.lights[0].color = {lit.light, lit.light, lit.light, 1};
    draw.lighting.lights[1].direction = lit.light_direction;
    draw.lighting.lights[1].color = {lit.second_light, lit.second_light, lit.second_light, 1};

    renderer->BeginTick();
    renderer->SetPass(noktus::Pass::Ground);
    renderer->Draw(quad, indices, draw);
    renderer->EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
    const auto at = [&](std::uint32_t x) { return static_cast<int>(pixels[(static_cast<std::size_t>(height / 2) * width + x) * 4]); };
    const std::array<int, 2> seen = {at(width / 2), at(4)};
    renderer->DestroyTexture(white);
    return seen;
}

// A white quad ten units in front of the eye, filling the view and facing it, through a perspective (eye distance growing along +z), lit by point lights
// alone and an ambient. Ticks: the lights of each tick in turn; drawn at moment between the last two when there are two. Returns the red level along the
// middle row.
std::vector<int> PointLitRow(const std::vector<std::vector<noktus::PointLight>> &ticks, float ambient = 0.0f, float moment = 1.0f, bool point_lit = true,
                             std::uint32_t most_lights = 256, bool held_while_running = false) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = true;
    host.point_lights = held_while_running ? 256 : most_lights; // held while running: begun with all, the ticks played and read once, then held
    auto renderer = noktus::CreateVulkanRenderer(host);
    constexpr float near = 1.0f;
    constexpr float far = 100.0f;
    noktus::Mat4    projection = {};
    projection[0] = 1.0f;
    projection[5] = 1.0f;
    projection[10] = far / (far - near);
    projection[11] = 1.0f;
    projection[14] = -near * far / (far - near);
    renderer->SetCamera({kIdentity, projection});
    const noktus::TextureId           white = renderer->CreateTexture({.name = "white", .width = 1, .height = 1, .has_alpha = false});
    const std::array<std::uint8_t, 4> texel = {255, 255, 255, 255};
    renderer->UpdateTexture(white, 0, {0, 0, 1, 1}, texel);

    const noktus::Color                    colour = {1, 1, 1, 1};
    const noktus::Vec3                     facing = {0, 0, -1};
    const std::array<noktus::Vertex3D, 4>  quad = {noktus::Vertex3D{.position = {-10, -10, 10}, .normal = facing, .u = 0, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {10, -10, 10}, .normal = facing, .u = 1, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {10, 10, 10}, .normal = facing, .u = 1, .v = 1, .color = colour},
                                                   noktus::Vertex3D{.position = {-10, 10, 10}, .normal = facing, .u = 0, .v = 1, .color = colour}};
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       draw;
    draw.key = static_cast<noktus::ObjectKey>(1);
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.albedo = white;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.lit = true;
    draw.material.fogged = false;
    draw.material.tint = {1, 1, 1, 1};
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.material.depth_write = true;
    draw.material.blend = noktus::Blend::Opaque;
    draw.material.cull = noktus::Cull::None;
    draw.ambient_tint = {1, 1, 1, 1};
    draw.vertex_colors = true;
    draw.index_count = 6;
    draw.lighting.ambient = {ambient, ambient, ambient, 1};
    draw.lighting.light_count = 0;
    draw.point_lit = point_lit;

    const auto play = [&] {
        for (const std::vector<noktus::PointLight> &lights : ticks) {
            renderer->BeginTick();
            renderer->SetPass(noktus::Pass::Ground);
            for (const noktus::PointLight &light : lights) {
                renderer->AddPointLight(light);
            }
            renderer->Draw(quad, indices, draw);
            renderer->EndTick();
        }
    };
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    if (held_while_running) {
        play();
        noktus::ReadScreen(*renderer, &width, &height);
        noktus::SetPointLights(*renderer, most_lights);
    }
    play();
    const std::vector<std::uint8_t> pixels = ticks.size() > 1 ? noktus::ReadMoment(*renderer, moment, &width, &height) : noktus::ReadScreen(*renderer, &width, &height);
    std::vector<int>                row(width);
    for (std::uint32_t x = 0; x < width; x++) {
        row[x] = static_cast<int>(pixels[(static_cast<std::size_t>(height / 2) * width + x) * 4]);
    }
    renderer->DestroyTexture(white);
    return row;
}

// A contact shadow (ContactShadow): the same white quad, under an ambient of a half, with a contact shadow standing at its middle, its up towards the
// camera (so the quad is its ground), reaching three units round. The quad is drawn in the pass asked, lit by the ambient alone or with a light of a half
// straight on as well, that light the sun's (its shadow map given, nothing casting; for SunFar, its shadow distance stopping short of the quad) or not.
// The row across the middle.
enum class ContactLight {
    None,
    Unmarked,
    Sun,
    SunFar
};

std::vector<int> ContactRow(noktus::Pass pass, float strength, ContactLight lit = ContactLight::None) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = true;
    auto renderer = noktus::CreateVulkanRenderer(host);
    constexpr float near = 1.0f;
    constexpr float far = 100.0f;
    noktus::Mat4    projection = {};
    projection[0] = 1.0f;
    projection[5] = 1.0f;
    projection[10] = far / (far - near);
    projection[11] = 1.0f;
    projection[14] = -near * far / (far - near);
    renderer->SetCamera({kIdentity, projection});
    const noktus::Color                    colour = {1, 1, 1, 1};
    const noktus::Vec3                     facing = {0, 0, -1};
    const std::array<noktus::Vertex3D, 4>  quad = {noktus::Vertex3D{.position = {-10, -10, 10}, .normal = facing, .color = colour},
                                                   noktus::Vertex3D{.position = {10, -10, 10}, .normal = facing, .color = colour},
                                                   noktus::Vertex3D{.position = {10, 10, 10}, .normal = facing, .color = colour},
                                                   noktus::Vertex3D{.position = {-10, 10, 10}, .normal = facing, .color = colour}};
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       draw;
    draw.key = static_cast<noktus::ObjectKey>(1);
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.lit = true;
    draw.material.fogged = false;
    draw.material.tint = {1, 1, 1, 1};
    draw.ambient_tint = {1, 1, 1, 1};
    draw.vertex_colors = true;
    draw.index_count = 6;
    draw.lighting.ambient = {0.5f, 0.5f, 0.5f, 1};
    if (lit != ContactLight::None) {
        draw.lighting.light_count = 1;
        draw.lighting.lights[0] = {
            .direction = {0, 0, 1},
            .color = {0.5f, 0.5f, 0.5f, 1},
            .shadowed = lit != ContactLight::Unmarked
        };
    }
    renderer->BeginTick();
    renderer->SetPass(pass);
    if (lit == ContactLight::Sun || lit == ContactLight::SunFar) {
        renderer->SetSun({
            .direction = {0, 0, 1},
            .distance = lit == ContactLight::Sun ? 100.0f : 5.0f
        });
    }
    renderer->AddContactShadow({.position = {0, 0, 10}, .up = {0, 0, -1}, .radius = 3.0f, .strength = strength});
    renderer->Draw(quad, indices, draw);
    renderer->EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
    std::vector<int>                row(width);
    for (std::uint32_t x = 0; x < width; x++) {
        row[x] = static_cast<int>(pixels[(static_cast<std::size_t>(height / 2) * width + x) * 4]);
    }
    return row;
}

// The same, at the middle.
int PointLit(const std::vector<std::vector<noktus::PointLight>> &ticks, float ambient = 0.0f, float moment = 1.0f) {
    const std::vector<int> row = PointLitRow(ticks, ambient, moment);
    return row[row.size() / 2];
}

// The sun's shadow: the same white quad ten units off, lit by one light shining in at 45 degrees (along +x and +z), and a small quad five units in front
// of it, two units across, casting. Its shadow falls five units to the right of it on the far quad (from 4 to 6 across, the quad's x running -10 to 10 over
// the frame), clear of the small quad itself on the screen. Returns the red level along the middle row.
struct Shaded {
    bool  sun = true;          // a sun is given
    bool  shadowed = true;     // the light is marked the sun's
    bool  casts = true;        // the small quad casts
    float distance = 100.0f;   // the sun's shadow distance
    bool  posed = false;       // the small quad is a mesh of its own, posed during the tick two units to the right (its shadow from 6 to 8)
    bool  skinned = false;     // with posed, a skinned mesh, its one joint moved two units right
    bool  shadow_only = false; // the small quad casts and isn't seen
    bool  on_top = false;      // the small quad drawn over what's there whatever its depth, so it's seen (this projection's depth runs the other way)
    bool  cut = false;         // the small quad casts only up to x 0 (MeshDraw::cast_up along +x): its shadow from 4 to 5
    float shift = 0.0f;        // the small quad moved along x by its transform, the cut staying where it is in the world
    bool  between = false;     // read halfway to the next tick, as a frame between ticks draws it (its far cascades kept from the tick's)
    std::uint32_t map_size = 0; // the sun's map at start (VulkanHost::shadow_map_size), or the default
    std::uint32_t resized = 0;  // then drawn and read once, the map set to this size while running, and the tick played again
};
std::vector<int> SunShadowRow(const Shaded &shaded) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = true;
    if (shaded.map_size != 0) {
        host.shadow_map_size = shaded.map_size;
    }
    auto renderer = noktus::CreateVulkanRenderer(host);
    constexpr float near = 1.0f;
    constexpr float far = 100.0f;
    noktus::Mat4    projection = {};
    projection[0] = 1.0f;
    projection[5] = 1.0f;
    projection[10] = far / (far - near);
    projection[11] = 1.0f;
    projection[14] = -near * far / (far - near);
    renderer->SetCamera({kIdentity, projection});
    const noktus::TextureId           white = renderer->CreateTexture({.name = "white", .width = 1, .height = 1, .has_alpha = false});
    const std::array<std::uint8_t, 4> texel = {255, 255, 255, 255};
    renderer->UpdateTexture(white, 0, {0, 0, 1, 1}, texel);
    const noktus::Color                    colour = {1, 1, 1, 1};
    const noktus::Vec3                     facing = {0, 0, -1};
    const noktus::Color                    darker = {0.25f, 0.25f, 0.25f, 1}; // the small quad's, so where it's seen (pixels 256 to 384) shows
    const auto                             quad = [&](float x0, float x1, float y0, float y1, float z, const noktus::Color &c) {
        return std::array<noktus::Vertex3D, 4>{
            noktus::Vertex3D{.position = {x0, y0, z}, .normal = facing, .u = 0, .v = 0, .color = c},
            noktus::Vertex3D{.position = {x1, y0, z}, .normal = facing, .u = 1, .v = 0, .color = c},
            noktus::Vertex3D{.position = {x1, y1, z}, .normal = facing, .u = 1, .v = 1, .color = c},
            noktus::Vertex3D{.position = {x0, y1, z}, .normal = facing, .u = 0, .v = 1, .color = c}
        };
    };
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    const float                            across = 1.0f / std::sqrt(2.0f);
    noktus::MeshDraw                       draw;
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.albedo = white;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.lit = true;
    draw.material.fogged = false;
    draw.material.tint = {1, 1, 1, 1};
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.material.depth_write = true;
    draw.material.blend = noktus::Blend::Opaque;
    draw.material.cull = noktus::Cull::None;
    draw.ambient_tint = {1, 1, 1, 1};
    draw.vertex_colors = true;
    draw.index_count = 6;
    draw.lighting.ambient = {0, 0, 0, 1};
    draw.lighting.light_count = 1;
    draw.lighting.lights[0] = {.direction = {across, 0, across}, .color = {1, 1, 1, 1}, .shadowed = shaded.shadowed};

    if (shaded.resized != 0) {
        renderer->BeginTick();
        renderer->SetPass(noktus::Pass::Ground);
        renderer->SetSun({.direction = {across, 0, across}, .distance = shaded.distance});
        renderer->Draw(quad(-10, 10, -10, 10, 10, colour), indices, [&] {
            noktus::MeshDraw far_quad = draw;
            far_quad.casts_shadow = true;
            return far_quad;
        }());
        renderer->EndTick();
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        noktus::ReadScreen(*renderer, &width, &height); // the map made at its first size, and drawn into
        noktus::SetShadowMapSize(*renderer, shaded.resized);
    }
    renderer->BeginTick();
    renderer->SetPass(noktus::Pass::Ground);
    if (shaded.sun) {
        renderer->SetSun({.direction = {across, 0, across}, .distance = shaded.distance});
    }
    noktus::MeshDraw far_quad = draw;
    far_quad.key = static_cast<noktus::ObjectKey>(1);
    far_quad.casts_shadow = true;
    renderer->Draw(quad(-10, 10, -10, 10, 10, colour), indices, far_quad);
    noktus::MeshDraw caster = draw;
    caster.key = static_cast<noktus::ObjectKey>(2);
    caster.casts_shadow = shaded.casts;
    caster.shadow_only = shaded.shadow_only;
    if (shaded.cut) {
        caster.cast_up = {1, 0, 0};
        caster.cast_height = 0.0f;
    }
    caster.transform[12] = shaded.shift;
    if (shaded.on_top) {
        caster.material.depth_test = noktus::DepthTest::Always;
    }
    noktus::MeshId posed = noktus::MeshId::None;
    if (shaded.posed) {
        const auto rest = quad(-1, 1, -1, 1, 5, darker);
        if (shaded.skinned) {
            std::vector<noktus::SkinWeights> weights(rest.size());
            for (noktus::SkinWeights &weight : weights) {
                weight.weights[0] = 1.0f;
            }
            noktus::Mat4                      moved = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 2, 0, 0, 1};
            const std::array<noktus::Mat4, 1> bind = {noktus::Mat4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
            posed = renderer->CreateSkinnedMesh(rest, indices, weights, bind);
            renderer->PoseMesh(posed, std::span(&moved, 1));
        } else {
            posed = renderer->CreateMesh(rest, indices);
            renderer->UpdateMesh(posed, 0, quad(1, 3, -1, 1, 5, darker));
        }
        caster.mesh = posed;
        renderer->Draw(caster);
    } else {
        renderer->Draw(quad(-1, 1, -1, 1, 5, darker), indices, caster);
    }
    renderer->EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = shaded.between ? noktus::ReadMoment(*renderer, 0.5f, &width, &height) : noktus::ReadScreen(*renderer, &width, &height);
    std::vector<int>                row(width);
    for (std::uint32_t x = 0; x < width; x++) {
        row[x] = static_cast<int>(pixels[(static_cast<std::size_t>(height / 2) * width + x) * 4]);
    }
    renderer->DestroyTexture(white);
    if (posed != noktus::MeshId::None) {
        renderer->DestroyMesh(posed);
    }
    return row;
}

// Ambient occlusion (step 9): a corner. The same white back quad ten units off, facing the eye, and a side wall meeting it at x 2, from 5 to 10 units
// off, facing left (towards the eye's side). The back quad's corner with it is at pixel 384 along the middle row, the side wall running from there to 448.
// Lit by an ambient and a light shining down the view, or not, that light the sun's if asked (its shadow map given, nothing casting, the world casting
// in it or not). The scene lit by one point light giving nothing, far behind, or with no lights at all, and by a fire of the light asked at the eye.
// Returns the red level along the middle row.
std::vector<int> CornerRow(bool occlusion, float ambient, float light, bool point_light = true, noktus::Pass back_pass = noktus::Pass::Ground,
                           noktus::Pass side_pass = noktus::Pass::Ground, bool sun = false, float fire = 0.0f, bool world_casts = true, bool switched = false) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = true;
    host.ambient_occlusion = switched ? !occlusion : occlusion; // switched: begun the other way, drawn and read once, then set while running
    auto renderer = noktus::CreateVulkanRenderer(host);
    constexpr float near = 1.0f;
    constexpr float far = 100.0f;
    noktus::Mat4    projection = {};
    projection[0] = 1.0f;
    projection[5] = 1.0f;
    projection[10] = near / (near - far); // reverse depth, nearer more, as Noktus's projections go: the side wall in front of the back quad
    projection[11] = 1.0f;
    projection[14] = near * far / (far - near);
    renderer->SetCamera({kIdentity, projection});
    const noktus::TextureId           white = renderer->CreateTexture({.name = "white", .width = 1, .height = 1, .has_alpha = false});
    const std::array<std::uint8_t, 4> texel = {255, 255, 255, 255};
    renderer->UpdateTexture(white, 0, {0, 0, 1, 1}, texel);
    const noktus::Color                    colour = {1, 1, 1, 1};
    const noktus::Vec3                     facing = {0, 0, -1};
    const noktus::Vec3                     left = {-1, 0, 0};
    const std::array<noktus::Vertex3D, 4>  back = {noktus::Vertex3D{.position = {-10, -10, 10}, .normal = facing, .u = 0, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {10, -10, 10}, .normal = facing, .u = 1, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {10, 10, 10}, .normal = facing, .u = 1, .v = 1, .color = colour},
                                                   noktus::Vertex3D{.position = {-10, 10, 10}, .normal = facing, .u = 0, .v = 1, .color = colour}};
    const std::array<noktus::Vertex3D, 4>  side = {noktus::Vertex3D{.position = {2, -10, 5}, .normal = left, .u = 0, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {2, -10, 10}, .normal = left, .u = 1, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {2, 10, 10}, .normal = left, .u = 1, .v = 1, .color = colour},
                                                   noktus::Vertex3D{.position = {2, 10, 5}, .normal = left, .u = 0, .v = 1, .color = colour}};
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       draw;
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.albedo = white;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.lit = true;
    draw.material.fogged = false;
    draw.material.tint = {1, 1, 1, 1};
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.material.depth_write = true;
    draw.material.blend = noktus::Blend::Opaque;
    draw.material.cull = noktus::Cull::None;
    draw.ambient_tint = {1, 1, 1, 1};
    draw.vertex_colors = true;
    draw.index_count = 6;
    draw.lighting.ambient = {ambient, ambient, ambient, 1};
    draw.lighting.light_count = 1;
    draw.lighting.lights[0] = {
        .direction = {0, 0, 1},
        .color = {light, light, light, 1},
        .shadowed = sun
    };

    const auto play = [&] {
        renderer->BeginTick();
        renderer->SetPass(noktus::Pass::Ground);
        if (sun) {
            renderer->SetSun({
                .direction = {0, 0, 1},
                .distance = 100.0f,
                .world_casts = world_casts
            });
        }
        if (point_light) {
            renderer->AddPointLight({.position = {0, 0, -500}, .color = {0, 0, 0, 1}, .range = 1, .size = 0.1f});
        }
        if (fire > 0.0f) {
            renderer->AddPointLight({
                .position = {0, 0, 0},
                .color = {fire, fire, fire, 1},
                .range = 100,
                .size = 10
            });
        }
        noktus::MeshDraw back_draw = draw;
        back_draw.key = static_cast<noktus::ObjectKey>(1);
        renderer->SetPass(back_pass);
        renderer->Draw(back, indices, back_draw);
        renderer->SetPass(noktus::Pass::Ground);
        noktus::MeshDraw side_draw = draw;
        side_draw.key = static_cast<noktus::ObjectKey>(2);
        renderer->SetPass(side_pass);
        renderer->Draw(side, indices, side_draw);
        renderer->SetPass(noktus::Pass::Ground);
        renderer->EndTick();
    };
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    if (switched) {
        play();
        noktus::ReadScreen(*renderer, &width, &height);
        noktus::SetAmbientOcclusion(*renderer, occlusion);
    }
    play();
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
    std::vector<int>                row(width);
    for (std::uint32_t x = 0; x < width; x++) {
        row[x] = static_cast<int>(pixels[(static_cast<std::size_t>(height / 2) * width + x) * 4]);
    }
    renderer->DestroyTexture(white);
    return row;
}

// The light, in linear light, the ambient gives as the game's encoding has it: what a point light must give to match it.
float Decoded(float encoded) { return encoded <= 0.04045f ? encoded / 12.92f : std::pow((encoded + 0.055f) / 1.055f, 2.4f); }
float Encoded(float light) { return light <= 0.0031308f ? light * 12.92f : 1.055f * std::pow(light, 1.0f / 2.4f) - 0.055f; }

} // namespace

int main() {
    // Past the art's own brightness, on a solid mesh with the linear scene: more light is brighter, the tone map easing it, where the game clipped at white.
    const int art = Draw(true, {.light = 1.0f})[0];
    const int past = Draw(true, {.light = 1.2f})[0];
    std::printf("solid, linear: light 1 gives %d, light 1.2 gives %d\n", art, past);
    Check("light past the art's brightness isn't clipped on a solid mesh", past >= art + 4);

    // What blends keeps the game's clamp: the same two lights give the same.
    const int blended_art = Draw(true, {.light = 1.0f, .opacity = 0.99f})[0];
    const int blended_past = Draw(true, {.light = 1.2f, .opacity = 0.99f})[0];
    std::printf("see-through, linear: light 1 gives %d, light 1.2 gives %d\n", blended_art, blended_past);
    Check("what blends keeps the game's clamp", std::abs(blended_past - blended_art) <= 1);

    // With linear off, as the game drew it: clipped at white.
    const int off_art = Draw(false, {.light = 1.0f})[0];
    const int off_past = Draw(false, {.light = 1.2f})[0];
    std::printf("linear off: light 1 gives %d, light 1.2 gives %d\n", off_art, off_past);
    Check("with linear off, light past the art is clipped as the game's was", off_art >= 254 && off_past >= 254);

    // Light as modern games light (the owner's direction of 2026-11-13): a surface facing its light squarely, the ambient with it, is as bright as the game
    // made it, the light's intensity calibrated so...
    const int game_full = Draw(true, {.light = 1.0f})[0];
    const int squarely = Draw(true, {.light = 0.5f, .ambient = 0.5f})[0];
    std::printf("facing squarely: ambient and light half each %d, the game's full light %d\n", squarely, game_full);
    Check("a surface facing its light squarely is as bright as the game made it", std::abs(squarely - game_full) <= 1);
    // ...and from there light falls off with the cosine in light: at 60 degrees, half the light (188 levels once encoded), where the game halved it in the
    // encoding (128).
    const noktus::Vec3 sixty = {0.8660254f, 0, -0.5f};
    const int          linear_half = Draw(true, {.light = 1.0f, .left_normal = sixty, .right_normal = sixty})[0];
    const int          game_half = Draw(false, {.light = 1.0f, .left_normal = sixty, .right_normal = sixty})[0];
    std::printf("lit at 60 degrees: in light %d, as the game had it %d\n", linear_half, game_half);
    Check("light falls off with the angle in light", std::abs(linear_half - 188) <= 2 && std::abs(game_half - 128) <= 1);

    // Two lights add as light does: two halves give each half's light, together, short of one light at full (241).
    const int two_halves = Draw(true, {.light = 0.5f, .second_light = 0.5f})[0];
    std::printf("two lights at half each: %d, one at full %d\n", two_halves, game_full);
    Check("lights add as light does", std::abs(two_halves - 176) <= 2);

    // A see-through mesh beside a solid one, under the same light, is lit alike (a trunk and its leaves), keeping the game's clamp at white.
    const int see_through_half = Draw(true, {.light = 1.0f, .left_normal = sixty, .right_normal = sixty, .opacity = 0.99f})[0];
    std::printf("lit at 60 degrees, see-through: %d, solid %d\n", see_through_half, linear_half);
    Check("what blends is lit in light as what's solid is", std::abs(see_through_half - linear_half) <= 3);

    // The ambient comes more from above than below (SceneLight, ground half the sky): a surface facing up or sideways gets the ambient itself, as the game
    // lit it, one facing down half of it. Up is towards the camera here, the quad facing it. Ambient 0.5 alone: 128 as the game drew it.
    const int facing_up = Draw(true, {.light = 0.0f, .ambient = 0.5f, .up = {0, 0, -1}, .ground = 0.5f})[0];
    const int sideways = Draw(true, {.light = 0.0f, .ambient = 0.5f, .up = {0, 1, 0}, .ground = 0.5f})[0];
    const int facing_down = Draw(true, {.light = 0.0f, .ambient = 0.5f, .up = {0, 0, 1}, .ground = 0.5f})[0];
    std::printf("ambient from above and below: facing up %d, sideways %d, facing down %d\n", facing_up, sideways, facing_down);
    Check("the ambient is the game's facing up or sideways, less facing down", std::abs(facing_up - 128) <= 1 && std::abs(sideways - 128) <= 1 &&
                                                                                 std::abs(facing_down - 92) <= 2);

    // A light is matched on the ground it falls on: striking the ground (the quad facing up) at 60 degrees, the ground is as bright as the game made it,
    // where matched squarely it was brighter (188 above).
    const noktus::Vec3 slanting = {0.8660254f, 0, 0.5f};
    const int          ground_linear = Draw(true, {.light = 1.0f, .light_direction = slanting, .up = {0, 0, -1}})[0];
    const int          ground_game = Draw(false, {.light = 1.0f, .light_direction = slanting, .up = {0, 0, -1}})[0];
    std::printf("the ground under a light at 60 degrees: in light %d, as the game had it %d\n", ground_linear, ground_game);
    Check("a light is as bright on the ground as the game made it", std::abs(ground_linear - ground_game) <= 2 && std::abs(ground_game - 128) <= 1);

    // Corners turned apart, each 0.8 towards the light: lit at its corners alone, the face would be 0.8 throughout; lit for each pixel, it's 1 in the middle,
    // where the normal between them faces the light squarely.
    const std::array<int, 2> across = Draw(false, {.light = 1.0f, .left_normal = {-0.6f, 0, -0.8f}, .right_normal = {0.6f, 0, -0.8f}});
    std::printf("across a face: middle %d, edge %d\n", across[0], across[1]);
    Check("light is worked out across a face, not only at its corners", across[0] >= 250 && across[1] < across[0] - 20);

    // Corners turned opposite ways, so that the normal passes through nothing at the middle pixel's centre (320.5 of 640 across): there, the ambient alone
    // (a quarter: 64 levels). The light shines across, so a normal there that missed nothing by a little would face it or face away, never give 64.
    // Normalising nothing is NaN, and what max() makes of NaN is the GPU's choice: the RTX 3070 makes it 0, so there this proves the guard's answer, not that
    // without it the pixel would have been NaN.
    const float              across_light = 1.0f / std::sqrt(2.0f);
    const std::array<int, 2> opposite = Draw(false, {.light = 1.0f, .ambient = 0.25f, .left_normal = {320.5f / 640.0f, 0, 0}, .right_normal = {-319.5f / 640.0f, 0, 0},
                                                     .light_direction = {-across_light, 0, across_light}});
    std::printf("corners turned opposite ways: middle %d\n", opposite[0]);
    Check("where the normal passes through nothing, the ambient alone", std::abs(opposite[0] - 64) <= 2);

    // Point lights (slice 5): a light two units in front of the quad, giving the light an ambient of a half gives, at two units, lights the middle as that
    // ambient does; its range far off, so it's barely eased there.
    const int   half_ambient = PointLit({{}}, 0.5f);
    const float at_two = Decoded(0.5f) * 4.0f;
    const auto  light_at = [](float x, float distance_, float intensity, float range = 1000.0f, std::uint64_t key = 0) {
        return noktus::PointLight{.key = static_cast<noktus::ObjectKey>(key), .position = {x, 0, 10 - distance_}, .color = {intensity, intensity, intensity, 1}, .range = range, .size = 0.1f};
    };
    const int two_units = PointLit({{light_at(0, 2, at_two)}});
    std::printf("point light: two units off %d, the ambient it should match %d\n", two_units, half_ambient);
    Check("a point light lights what's near it", std::abs(two_units - half_ambient) <= 2);
    // Twice as far, a quarter of the light: as an ambient a quarter as bright in light.
    const int four_units = PointLit({{light_at(0, 4, at_two)}});
    const int quarter = PointLit({{}}, Encoded(Decoded(0.5f) / 4.0f));
    std::printf("point light: four units off %d, a quarter of the light %d\n", four_units, quarter);
    Check("a point light falls off with the square of the distance", std::abs(four_units - quarter) <= 2);
    // Past its range, nothing; and lights add: four at four units give what one gives at two.
    const int past_range = PointLit({{light_at(0, 4, at_two, 3.5f)}});
    std::printf("point light: past its range %d\n", past_range);
    Check("past its range, a point light gives nothing", past_range == 0);
    const int two_lights = PointLit({{light_at(0, 4, at_two), light_at(0, 4, at_two), light_at(0, 4, at_two), light_at(0, 4, at_two)}});
    std::printf("point lights: four at four units %d, one at two %d\n", two_lights, two_units);
    Check("point lights add as light does", std::abs(two_lights - two_units) <= 2);
    // Held to fewer, a frame lights those whose reach comes nearest the camera: of one two units off the quad reaching three (five short of the eye) and,
    // given after it, one four units off reaching five (one short), the latter.
    const int nearer_alone = PointLit({{light_at(0, 4, at_two, 5.0f)}});
    const int nearest = PointLitRow({{light_at(0, 2, at_two, 3.0f), light_at(0, 4, at_two, 5.0f)}}, 0.0f, 1.0f, true, 1)[320];
    const int none = PointLitRow({{light_at(0, 2, at_two)}}, 0.0f, 1.0f, true, 0)[320];
    const int nearest_live = PointLitRow({{light_at(0, 2, at_two, 3.0f), light_at(0, 4, at_two, 5.0f)}}, 0.0f, 1.0f, true, 1, true)[320];
    const int none_live = PointLitRow({{light_at(0, 2, at_two)}}, 0.0f, 1.0f, true, 0, true)[320];
    std::printf("point lights held to one: %d, the nearer alone %d; held to none %d; the same held while running %d, %d\n", nearest, nearer_alone, none,
                nearest_live, none_live);
    Check("held to fewer point lights, the nearest the camera are lit", nearer_alone > 0 && std::abs(nearest - nearer_alone) <= 2);
    Check("held to none, no point light lights", none == 0);
    Check("point lights held while running are held from the next frame", nearest_live == nearest && none_live == 0);
    // Across the cells of the view: a light reaching over many of them lights every pixel along the middle row as the falloff says, with no seam where one
    // cell gives way to the next. Two units off the quad, its range six: lit across the middle three-fifths of the row.
    {
        const std::vector<int> row = PointLitRow({{light_at(0, 2, at_two, 6.0f)}});
        int                    worst = 0;
        for (std::size_t x = 0; x < row.size(); x++) {
            const float across = ((static_cast<float>(x) + 0.5f) / static_cast<float>(row.size()) * 2.0f - 1.0f) * 10.0f; // on the quad, 10 units off
            const float down = (0.5f / 240.0f) * 10.0f;                                                                 // the row's centre, just off the middle
            const float distance2 = across * across + down * down + 4.0f;
            const float reach = distance2 / 36.0f;
            const float eased = reach < 1.0f ? (1.0f - reach * reach) * (1.0f - reach * reach) : 0.0f;
            const float light = at_two * eased / distance2 * (2.0f / std::sqrt(distance2));
            const int   expected = static_cast<int>(std::lround(Encoded(std::min(light, 1.0f)) * 255.0f));
            worst = std::max(worst, std::abs(row[x] - expected));
        }
        std::printf("point light across the cells: worst %d levels from the falloff\n", worst);
        Check("a point light reaches every cell it touches", worst <= 3);
    }
    // Past the most a frame lights (256), those whose reach comes nearest the camera are kept: 300 given first, far behind it, crowd out none of the one
    // in front.
    {
        std::vector<noktus::PointLight> crowd;
        for (int i = 0; i < 300; i++) {
            crowd.push_back(noktus::PointLight{.position = {static_cast<float>(i % 20), static_cast<float>(i / 20), -500}, .color = {1, 1, 1, 1}, .range = 5, .size = 0.1f});
        }
        crowd.push_back(light_at(0, 2, at_two));
        const int crowded = PointLit({crowd});
        std::printf("point light given after 300 far behind: %d, alone %d\n", crowded, two_units);
        Check("the lights nearest the camera are kept", std::abs(crowded - two_units) <= 2);
    }
    // A surface whose light is painted in, as an interior's map is, isn't lit by them a second time.
    {
        const std::vector<int> painted = PointLitRow({{light_at(0, 2, at_two)}}, 0.0f, 1.0f, false);
        std::printf("point light on a surface they don't reach: %d\n", painted[painted.size() / 2]);
        Check("a surface point lights don't reach stays as it is", painted[painted.size() / 2] == 0);
    }
    // Between ticks, a light moves by its key: halfway from three units to its left to three to its right, it's straight ahead.
    const int between = PointLit({{light_at(-3, 2, at_two, 1000.0f, 7)}, {light_at(3, 2, at_two, 1000.0f, 7)}}, 0.0f, 0.5f);
    std::printf("point light halfway between ticks: %d, standing there %d\n", between, two_units);
    Check("a point light moves between ticks by its key", std::abs(between - two_units) <= 2);

    // The sun's shadow (step 8): the far quad at x 5 (pixel 480) lies in the small quad's shadow, at x -5 (pixel 160) in the light; on either side of
    // the shadow's edge (x 4, pixel 448) the light fades over a few pixels, not at once.
    {
        const std::vector<int> row = SunShadowRow({});
        std::printf("sun's shadow: in it %d, in the light %d, across its edge:", row[480], row[160]);
        for (int x = 440; x <= 456; x++) {
            std::printf(" %d", row[static_cast<std::size_t>(x)]);
        }
        std::printf("\n");
        Check("what casts takes the sun's light away behind it", row[480] <= 2 && row[160] >= 100);
        const bool softened = std::any_of(row.begin() + 440, row.begin() + 457, [&](int level) { return level > 8 && level < row[160] - 8; });
        Check("a shadow's edge is soft", row[440] > row[456] && softened);
        const int unmarked = SunShadowRow({.shadowed = false})[480];
        const int not_cast = SunShadowRow({.casts = false})[480];
        const int beyond = SunShadowRow({.distance = 5.0f})[480];
        const int no_sun = SunShadowRow({.sun = false})[480];
        std::printf("sun's shadow: light not the sun's %d, nothing casting %d, past the shadow distance %d, no sun %d\n", unmarked, not_cast, beyond, no_sun);
        Check("only the sun's light is shadowed", std::abs(unmarked - row[160]) <= 2);
        Check("only what casts casts", std::abs(not_cast - row[160]) <= 2);
        // The map's size changes how sharp a shadow is, not where it falls: smallest and largest at start, and one changed while running.
        for (const Shaded &sized : {Shaded{.map_size = 512}, Shaded{.map_size = 4096}, Shaded{.resized = 1024}}) {
            const std::vector<int> at_size = SunShadowRow(sized);
            std::printf("sun's shadow, map %u then %u: in it %d, in the light %d\n", sized.map_size, sized.resized, at_size[480], at_size[160]);
            Check("a shadow map of any size casts the same shadow", at_size[480] <= 2 && std::abs(at_size[160] - row[160]) <= 2);
        }
        Check("past the shadow distance, no shadow", std::abs(beyond - row[160]) <= 2);
        Check("without a sun, no shadow", std::abs(no_sun - row[160]) <= 2);
        // A mesh posed during the tick casts its new pose: its shadow moves two units right, from 4..6 to 6..8 (pixels 448..512 to 512..576).
        const std::vector<int> posed = SunShadowRow({.posed = true});
        std::printf("sun's shadow of a posed mesh: where its pose went %d, where it was %d\n", posed[544], posed[470]);
        Check("a posed mesh casts the pose it's drawn in", posed[544] <= 2 && std::abs(posed[470] - row[160]) <= 2);
        const std::vector<int> skinned = SunShadowRow({.posed = true, .skinned = true});
        std::printf("sun's shadow of a skinned mesh: where its pose went %d, where it was %d\n", skinned[544], skinned[470]);
        Check("a skinned mesh casts the pose it's drawn in", skinned[544] <= 2 && std::abs(skinned[470] - row[160]) <= 2);
        // Drawn into the shadows alone: its shadow falls as before, and where it would stand the far quad shows, lit.
        // Seen, it shows only drawn over what's there (on_top), which no longer casts: so the two are run apart.
        const int              casting = SunShadowRow({.shadow_only = true})[480];
        const std::vector<int> seen = SunShadowRow({.on_top = true});
        const std::vector<int> unseen = SunShadowRow({.shadow_only = true, .on_top = true});
        std::printf("sun's shadow of what isn't seen: in it %d, where it would stand %d (seen %d)\n", casting, unseen[320], seen[320]);
        Check("what only casts casts its shadow", casting <= 2);
        Check("what only casts isn't seen", std::abs(unseen[320] - row[160]) <= 2 && seen[320] < row[160] - 20);
        // Cut at x 0: its half past it casts nothing (its shadow 4 to 5, pixels 448 to 480, and not 5 to 6); moved a unit left, all of it is short
        // of the cut and casts (3 to 5, pixels 416 to 480), moved a unit right, only what's still short of it (5 to 6, pixels 480 to 512, gone).
        const std::vector<int> cut = SunShadowRow({.cut = true});
        const std::vector<int> cut_left = SunShadowRow({.cut = true, .shift = -1.0f});
        const std::vector<int> cut_right = SunShadowRow({.cut = true, .shift = 1.0f});
        std::printf("sun's shadow cut at a height: short of it %d, past it %d; moved short of it %d %d; moved past it %d %d\n", cut[464], cut[496],
                    cut_left[432], cut_left[464], cut_right[496], cut_right[528]);
        Check("a caster cut at a height casts below it", cut[464] <= 2);
        Check("and nothing past it", std::abs(cut[496] - row[160]) <= 2);
        // Shadows reaching 20 units, so the far quad (ten off) lies in the last cascade: between ticks that cascade is the one the tick drew, and it
        // shadows as it did.
        const std::vector<int> far_tick = SunShadowRow({.distance = 20.0f});
        const std::vector<int> far_between = SunShadowRow({.distance = 20.0f, .between = true});
        std::printf("sun's shadow in a far cascade: the tick's %d %d, between ticks %d %d\n", far_tick[480], far_tick[160], far_between[480], far_between[160]);
        Check("a far cascade kept between ticks shadows as the tick's did", far_tick[480] <= 2 && far_between[480] <= 2 &&
                                                                               std::abs(far_between[160] - far_tick[160]) <= 2);
        Check("the cut stays put in the world as its caster moves", cut_left[432] <= 2 && cut_left[464] <= 2 && std::abs(cut_right[496] - row[160]) <= 2 &&
                                                                         std::abs(cut_right[528] - row[160]) <= 2);
    }

    // Ambient occlusion (step 9): the back quad darkens towards its corner with the side wall (pixel 384), and the wall towards it, a unit around it at
    // the default reach (24 pixels at ten units off); far from the corner, and on the open wall, nothing changes.
    {
        const std::vector<int> occluded = CornerRow(true, 0.5f, 0.0f);
        const std::vector<int> open = CornerRow(false, 0.5f, 0.0f);
        std::printf("ambient occlusion: back quad at the corner %d (without %d), 30 pixels off %d, far off %d (without %d); the wall by the corner %d (without %d)\n",
                    occluded[380], open[380], occluded[350], occluded[150], open[150], occluded[388], open[388]);
        std::printf("ambient occlusion along the row towards the corner:");
        for (int x = 340; x <= 400; x += 4) {
            std::printf(" %d", occluded[static_cast<std::size_t>(x)]);
        }
        std::printf("\n");
        // The wall, seen almost edge on, has most of what covers it behind the view, which no occlusion from the screen sees: darkened less.
        Check("a corner darkens the ambient", occluded[380] < open[380] - 12 && occluded[388] < open[388] - 1);
        Check("the darkening eases out away from the corner", occluded[380] < occluded[372] && occluded[372] < occluded[364]);
        Check("an open wall isn't darkened", std::abs(occluded[150] - open[150]) <= 1 && std::abs(occluded[60] - open[60]) <= 1);
        // Switched while running, it's as it would have been from the start.
        const std::vector<int> turned_on = CornerRow(true, 0.5f, 0.0f, true, noktus::Pass::Ground, noktus::Pass::Ground, false, 0.0f, true, true);
        const std::vector<int> turned_off = CornerRow(false, 0.5f, 0.0f, true, noktus::Pass::Ground, noktus::Pass::Ground, false, 0.0f, true, true);
        std::printf("ambient occlusion switched while running: at the corner on %d, off %d\n", turned_on[380], turned_off[380]);
        Check("ambient occlusion switched while running is as from the start",
              std::abs(turned_on[380] - occluded[380]) <= 1 && std::abs(turned_on[388] - occluded[388]) <= 1 && std::abs(turned_off[380] - open[380]) <= 1);
        // Every light that casts no real shadow is darkened alike (a light the sun's shadow map doesn't shade, a fire's); the sun's light, where its
        // shadows fall, isn't.
        const std::vector<int> lit = CornerRow(true, 0.0f, 0.5f);
        const std::vector<int> lit_open = CornerRow(false, 0.0f, 0.5f);
        const std::vector<int> sunlit = CornerRow(true, 0.0f, 0.5f, true, noktus::Pass::Ground, noktus::Pass::Ground, true);
        const std::vector<int> sunlit_open = CornerRow(false, 0.0f, 0.5f, true, noktus::Pass::Ground, noktus::Pass::Ground, true);
        const std::vector<int> firelit = CornerRow(true, 0.0f, 0.0f, true, noktus::Pass::Ground, noktus::Pass::Ground, false, 50.0f);
        const std::vector<int> firelit_open = CornerRow(false, 0.0f, 0.0f, true, noktus::Pass::Ground, noktus::Pass::Ground, false, 50.0f);
        std::printf("ambient occlusion under a light alone: at the corner %d (without %d); the sun's %d (without %d); a fire's %d (without %d)\n", lit[380],
                    lit_open[380], sunlit[380], sunlit_open[380], firelit[380], firelit_open[380]);
        Check("ambient occlusion darkens a light that casts no shadow", lit[380] < lit_open[380] - 12);
        Check("ambient occlusion darkens a fire's light", firelit_open[380] > 20 && firelit[380] < firelit_open[380] - 8);
        Check("ambient occlusion leaves the sun's light to its shadows", std::abs(sunlit[380] - sunlit_open[380]) <= 1);
        // Where only what stands and moves casts in the sun's light (a room), its light is darkened as any other's.
        const std::vector<int> roomlit = CornerRow(true, 0.0f, 0.5f, true, noktus::Pass::Ground, noktus::Pass::Ground, true, 0.0f, false);
        std::printf("ambient occlusion under the sun's light where the world doesn't cast: at the corner %d\n", roomlit[380]);
        Check("ambient occlusion takes the sun's light where the world doesn't cast", std::abs(roomlit[380] - lit[380]) <= 1);
        // A frame without lights (no fire near, in a dungeon) is darkened alike: occlusion doesn't come and go with the lights.
        const std::vector<int> unlit_scene = CornerRow(true, 0.5f, 0.0f, false);
        std::printf("ambient occlusion with no lights in the frame: at the corner %d, with them %d\n", unlit_scene[380], occluded[380]);
        Check("ambient occlusion doesn't need the frame's lights", std::abs(unlit_scene[380] - occluded[380]) <= 1);
        // A character is darkened by the world (the back quad drawn as one, the wall beside it the world's), and darkens it; never by itself or another
        // character (both drawn as characters: its hat's brim over its face).
        const std::vector<int> by_world = CornerRow(true, 0.5f, 0.0f, true, noktus::Pass::Characters);
        const std::vector<int> by_itself = CornerRow(true, 0.5f, 0.0f, true, noktus::Pass::Characters, noktus::Pass::Characters);
        std::printf("ambient occlusion on a character at the corner: by the world %d, by itself %d (without %d); the world's wall beside it %d\n", by_world[380],
                    by_itself[380], open[380], by_world[388]);
        Check("a character is darkened by the world, and darkens it", by_world[380] < open[380] - 12 && by_world[388] < open[388] - 1);
        Check("a character isn't darkened by itself or another", std::abs(by_itself[380] - open[380]) <= 1 && std::abs(by_itself[388] - open[388]) <= 1);
    }

    // Contact shadows: darkest right under, easing to nothing at their reach (three units, a sixth of the quad's twenty across 640 pixels: 96), never
    // on a character.
    {
        const std::vector<int> ground = ContactRow(noktus::Pass::Ground, 0.6f);
        const std::vector<int> character = ContactRow(noktus::Pass::Characters, 0.6f);
        const std::vector<int> none = ContactRow(noktus::Pass::Ground, 0.0f);
        const std::size_t      middle = ground.size() / 2;
        std::printf("contact shadow: middle %d, half its reach out %d, past it %d; without %d; on a character %d\n", ground[middle], ground[middle + 48],
                    ground[middle + 120], none[middle], character[middle]);
        Check("a contact shadow darkens what's under it", ground[middle] < none[middle] - 20);
        Check("it eases out towards its reach", ground[middle] < ground[middle + 48] && ground[middle + 48] < none[middle]);
        Check("past its reach it darkens nothing", std::abs(ground[middle + 120] - none[middle + 120]) <= 1);
        Check("a character isn't darkened by it", std::abs(character[middle] - none[middle]) <= 1);
        // Where the sun's shadow map reaches, what stands there casts its real shadow, so a contact shadow darkens nothing; with a light and no
        // shadow map, it takes that light as it does the ambient.
        const std::vector<int> unmarked = ContactRow(noktus::Pass::Ground, 0.6f, ContactLight::Unmarked);
        const std::vector<int> unmarked_none = ContactRow(noktus::Pass::Ground, 0.0f, ContactLight::Unmarked);
        const std::vector<int> sun = ContactRow(noktus::Pass::Ground, 0.6f, ContactLight::Sun);
        const std::vector<int> sun_none = ContactRow(noktus::Pass::Ground, 0.0f, ContactLight::Sun);
        std::printf("contact shadow with a light: unmarked %d (without %d), the sun's %d (without %d)\n", unmarked[middle], unmarked_none[middle], sun[middle],
                    sun_none[middle]);
        Check("it takes a light the sun's shadows don't shade", unmarked[middle] < unmarked_none[middle] - 20);
        Check("where the sun's shadows are drawn it darkens nothing", std::abs(sun[middle] - sun_none[middle]) <= 1 && std::abs(sun_none[middle] - unmarked_none[middle]) <= 1);
        // Past the sun's shadow distance nothing casts a real shadow, so there the contact shadow takes the sun's light as any other.
        const std::vector<int> sun_far = ContactRow(noktus::Pass::Ground, 0.6f, ContactLight::SunFar);
        std::printf("contact shadow past the sun's shadow distance: %d\n", sun_far[middle]);
        Check("past the sun's shadows it takes the sun's light", std::abs(sun_far[middle] - unmarked[middle]) <= 1);
    }

    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
