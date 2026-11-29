#include <cmath>
#include <cstdio>
#include <numbers>

#include "motion.hpp"

// Which draw continues which between two ticks, and the maths of moving between them.
namespace {

using noktus::Mat4;
using noktus::Tick;

constexpr Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

int g_failures = 0;

void Check(const char *what, bool passed) {
    if (!passed) {
        std::printf("FAILED: %s\n", what);
        g_failures++;
    }
}

bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

Mat4 At(float x, float y = 0, float z = 0) {
    Mat4 m = kIdentity;
    m[12] = x;
    m[13] = y;
    m[14] = z;
    return m;
}

Mat4 TurnedAboutZ(float radians) {
    Mat4 m = kIdentity;
    m[0] = m[5] = std::cos(radians);
    m[1] = std::sin(radians);
    m[4] = -m[1];
    return m;
}

Tick::MeshRecord Record(std::uint64_t key, const Mat4 &transform) {
    Tick::MeshRecord record;
    record.draw.mesh = static_cast<noktus::MeshId>(1);
    record.draw.key = static_cast<noktus::ObjectKey>(key);
    record.draw.transform = transform;
    record.draw.index_count = 6;
    return record;
}

void Add(Tick &tick, Tick::MeshRecord record) {
    tick.meshes.push_back(std::move(record));
    tick.Record(Tick::Mesh{static_cast<std::uint32_t>(tick.meshes.size() - 1)}, noktus::Pass::Ground);
}

void AddImmediate(Tick &tick, Tick::MeshRecord record, float x) {
    record.draw.mesh = noktus::MeshId::None;
    record.immediate = true;
    record.first_vertex = static_cast<std::uint32_t>(tick.vertices.size());
    record.vertex_count = 1;
    record.first_index = static_cast<std::uint32_t>(tick.indices.size());
    record.index_count = 1;
    tick.vertices.push_back({.position = {x, 0, 0}, .normal = {0, 0, 1}});
    tick.indices.push_back(0);
    Add(tick, std::move(record));
}

void Update(Tick &tick, std::uint32_t mesh, std::uint32_t first, float x) {
    tick.mesh_updates.push_back({static_cast<noktus::MeshId>(mesh), first, static_cast<std::uint32_t>(tick.vertices.size()), 1});
    tick.vertices.push_back({.position = {x, 0, 0}});
    tick.Record(Tick::UpdateMesh{static_cast<std::uint32_t>(tick.mesh_updates.size() - 1)}, noktus::Pass::Ground);
}

noktus::TickLink Link(const Tick &before, const Tick &now) {
    noktus::MotionTracker tracker;
    return tracker.Link(before, now);
}

void Maths() {
    Mat4 out;
    Check("moves halfway", noktus::Interpolate(At(0), At(10, 20, 30), 0.5f, &out) && Near(out[12], 5) && Near(out[13], 10) && Near(out[14], 15));

    const float quarter = std::numbers::pi_v<float> / 2;
    Check("turns rather than shrinks", noktus::Interpolate(kIdentity, TurnedAboutZ(quarter), 0.5f, &out) && Near(out[0], std::cos(quarter / 2)) && Near(out[1], std::sin(quarter / 2)));

    Mat4 larger = kIdentity;
    larger[0] = larger[5] = larger[10] = 3;
    Check("scales", noktus::Interpolate(kIdentity, larger, 0.5f, &out) && Near(out[0], 2) && Near(out[5], 2));

    Mat4 mirrored = kIdentity;
    mirrored[0] = -1;
    Check("a mirrored matrix can't be reached", !noktus::Interpolate(kIdentity, mirrored, 0.5f, &out) && out == mirrored);

    Mat4 flat = kIdentity;
    flat[5] = 0;
    Check("nor a flattened one", !noktus::Interpolate(kIdentity, flat, 0.5f, &out) && out == flat);

    // A camera turning on the spot stays on the spot: blending the views themselves would swing it.
    const Mat4 eye = At(-5);
    const Mat4 turned = noktus::Multiply(TurnedAboutZ(quarter), At(-5));
    Mat4       inverse;
    Check("a camera stays put as it turns", noktus::InterpolateView(eye, turned, 0.5f, &out) && noktus::Invert(out, &inverse) && Near(inverse[12], 5) && Near(inverse[13], 0));

    const Mat4 some = noktus::Multiply(At(1, 2, 3), TurnedAboutZ(0.7f));
    Check("inverts", noktus::Invert(some, &inverse));
    const Mat4 product = noktus::Multiply(some, inverse);
    bool       identity = true;
    for (std::size_t i = 0; i < 16; i++) {
        identity = identity && Near(product[i], kIdentity[i]);
    }
    Check("an inverse undoes", identity);
    Check("a flat matrix has no inverse", !noktus::Invert(flat, &inverse));

    const std::array<noktus::Vertex3D, 1> from = {noktus::Vertex3D{.position = {0, 0, 0}, .normal = {1, 0, 0}, .u = 1}};
    const std::array<noktus::Vertex3D, 1> to = {noktus::Vertex3D{.position = {2, 0, 0}, .normal = {0, 1, 0}, .u = 9}};
    std::vector<noktus::Vertex3D>         blended;
    noktus::BlendVertices(from, to, 0.5f, &blended);
    Check("vertices move, and the rest is the newest's", Near(blended[0].position.x, 1) && Near(blended[0].normal.x, std::sqrt(0.5f)) && Near(blended[0].u, 9));

    std::array<noktus::Vertex2D, 1> sprite = {noktus::Vertex2D{.x = 320, .y = 240, .depth = 0.5f}};
    const noktus::ClipMapping       mapping = {2.0f / 640, 2.0f / 480, -1, -1};
    Check("a sprite carried by nothing stays", noktus::CarrySprite(sprite, mapping, kIdentity) && Near(sprite[0].x, 320) && Near(sprite[0].y, 240));
    Check("carried, it moves", noktus::CarrySprite(sprite, mapping, At(1)) && Near(sprite[0].x, 640));
    Mat4 behind = kIdentity;
    behind[15] = -1;
    Check("behind the camera, it's left as it was", !noktus::CarrySprite(sprite, mapping, behind) && Near(sprite[0].x, 640));
}

void Places() {
    const Mat4 turned = [] { Mat4 m = TurnedAboutZ(1.0f); m[12] = 4; return m; }();
    const Mat4 between = noktus::InterpolatePlace(At(0, 2), turned, 0.25f);
    Check("a place moves a part of the way", Near(between[12], 1) && Near(between[13], 1.5f));
    bool kept = true;
    for (std::size_t i = 0; i < 12; i++) {
        kept = kept && between[i] == turned[i];
    }
    Check("and keeps the later turn", kept);
}

void Links() {
    {
        Tick before, now;
        Add(before, Record(1, At(0)));
        Add(now, Record(1, At(5)));
        Add(now, Record(2, At(5)));
        Add(now, Record(0, At(5)));
        const auto link = Link(before, now);
        Check("an object continues itself", link.meshes[0] == 0);
        Check("a new object has no past", link.meshes[1] == -1);
        Check("an untracked draw has no past", link.meshes[2] == -1);
    }
    {
        Tick before, now;
        Add(before, Record(1, At(0)));
        auto still = Record(1, At(5));
        still.draw.still = true;
        Add(now, still);
        Check("a still draw stays where it's put", Link(before, now).meshes[0] == -1);
    }
    {
        Tick before, now;
        Add(before, Record(1, At(0)));
        auto far = Record(1, At(300));
        far.draw.jump_distance = 200;
        Add(now, far);
        Check("too far is a jump", Link(before, now).meshes[0] == -1);
    }
    {
        Tick before, now;
        Add(before, Record(1, At(0)));
        auto other = Record(1, At(5));
        other.draw.material.albedo = static_cast<noktus::TextureId>(7);
        Add(now, other);
        Check("another surface isn't the same draw", Link(before, now).meshes[0] == -1);
    }
    {
        // Parts of one object keep their own surface, though one before them has gone.
        Tick before, now;
        auto first = Record(1, At(0));
        auto second = Record(1, At(0));
        second.draw.first_index = 6;
        Add(before, first);
        Add(before, second);
        auto moved = second;
        moved.draw.transform = At(5);
        Add(now, moved);
        Check("a part follows its own predecessor", Link(before, now).meshes[0] == 1);
    }
    {
        // One model in many places: which of them is drawn changes, so each goes by where it stood.
        Tick before, now;
        Add(before, Record(1, At(0)));
        Add(before, Record(1, At(100)));
        Add(before, Record(1, At(200)));
        Add(now, Record(1, At(200)));
        Add(now, Record(1, At(103)));
        const auto link = Link(before, now);
        Check("a place stays with what stood there", link.meshes[0] == 2);
        Check("or the nearest within a step", link.meshes[1] == 1);
    }
    {
        Tick before, now;
        Add(before, Record(1, At(0)));
        Add(before, Record(1, At(100)));
        Add(now, Record(1, At(50)));
        Add(now, Record(1, At(150)));
        const auto link = Link(before, now);
        Check("further than a step, a place is new", link.meshes[0] == -1 && link.meshes[1] == -1);
    }
    {
        // A copy coming into view as another goes out of it: the one that left was heading elsewhere, so the newcomer is drawn where it stands,
        // not flown from there (the opening's worshippers' claws). Its motion becomes known with the second tick.
        noktus::MotionTracker tracker;
        Tick                  first, second, third;
        first.serial = 1;
        second.serial = 2;
        third.serial = 3;
        Add(first, Record(1, At(0)));
        Add(first, Record(1, At(10)));
        Add(second, Record(1, At(0.5f)));
        Add(second, Record(1, At(10)));
        Add(third, Record(1, At(1)));
        Add(third, Record(1, At(30)));
        tracker.Link(first, second);
        const auto link = tracker.Link(second, third);
        Check("a copy follows its own place", link.meshes[0] == 0);
        Check("one coming into view isn't flown from where another left", link.meshes[1] == -1);
        Check("linking the same two again gives the same", tracker.Link(second, third).meshes[1] == -1);
    }
    {
        // A copy whose own predecessor isn't clearly it, beside one new to the tick before: turned down, it takes neither.
        noktus::MotionTracker tracker;
        Tick                  first, second, third;
        first.serial = 1;
        second.serial = 2;
        third.serial = 3;
        Add(first, Record(1, At(0)));
        Add(first, Record(1, At(100)));
        Add(second, Record(1, At(0)));
        Add(second, Record(1, At(100)));
        Add(second, Record(1, At(1.2f)));
        Add(third, Record(1, At(0.5f)));
        Add(third, Record(1, At(100)));
        tracker.Link(first, second);
        const auto link = tracker.Link(second, third);
        Check("an unclear copy doesn't fall back on a newcomer", link.meshes[0] == -1);
        Check("while a clear one keeps its place", link.meshes[1] == 1);
    }
    {
        // A crowd that stood, then sets off quicker than a place may stray from its heading: drawn where it stands that once, then linked again.
        noktus::MotionTracker tracker;
        Tick                  ticks[5];
        for (int t = 0; t < 5; t++) {
            ticks[t].serial = static_cast<std::uint64_t>(t + 1);
            const float gone = 10.0f * static_cast<float>(std::max(0, t - 1));
            for (const float x : {0.0f, 40.0f, 80.0f}) {
                Add(ticks[t], Record(1, At(x + gone)));
            }
        }
        tracker.Link(ticks[0], ticks[1]);
        const auto set_off = tracker.Link(ticks[1], ticks[2]);
        Check("a crowd setting off is drawn where it stands once", set_off.meshes[0] == -1 && set_off.meshes[1] == -1 && set_off.meshes[2] == -1);
        const auto going = tracker.Link(ticks[2], ticks[3]);
        Check("and is linked again the next tick", going.meshes[0] == 0 && going.meshes[1] == 1 && going.meshes[2] == 2);
        const auto still_going = tracker.Link(ticks[3], ticks[4]);
        Check("and after", still_going.meshes[0] == 0 && still_going.meshes[1] == 1 && still_going.meshes[2] == 2);
    }
    {
        // A crowd moving together faster than a third of its spacing: known, its heading keeps each copy its own.
        noktus::MotionTracker tracker;
        Tick                  ticks[3];
        for (int t = 0; t < 3; t++) {
            ticks[t].serial = static_cast<std::uint64_t>(t + 1);
            for (const float x : {0.0f, 10.0f, 20.0f}) {
                Add(ticks[t], Record(1, At(x + 4.0f * static_cast<float>(t))));
            }
        }
        const auto started = tracker.Link(ticks[0], ticks[1]);
        Check("a crowd starting to move keeps its places", started.meshes[0] == 0 && started.meshes[1] == 1 && started.meshes[2] == 2);
        const auto going = tracker.Link(ticks[1], ticks[2]);
        Check("and still does once its heading is known", going.meshes[0] == 0 && going.meshes[1] == 1 && going.meshes[2] == 2);
    }
    {
        // Two copies swapping order in the list still each find their own.
        Tick before, now;
        Add(before, Record(1, At(0)));
        Add(before, Record(1, At(12)));
        Add(now, Record(1, At(11)));
        Add(now, Record(1, At(1)));
        const auto link = Link(before, now);
        Check("order doesn't decide", link.meshes[0] == 1 && link.meshes[1] == 0);
    }
    {
        // Having once been seen in several places, an object still counts as that when it's only drawn in one.
        noktus::MotionTracker tracker;
        Tick                  many, one, later;
        Add(many, Record(1, At(0)));
        Add(many, Record(1, At(100)));
        Add(one, Record(1, At(100)));
        Add(later, Record(1, At(50)));
        tracker.Link(many, one);
        Check("it's remembered between ticks", tracker.Link(one, later).meshes[0] == -1);
        tracker.Cut();
        Check("until a cut", tracker.Link(one, later).meshes[0] == 0);
    }
    {
        Tick before, now;
        auto cloth = Record(1, At(0));
        cloth.draw.vertices_move = true;
        AddImmediate(before, cloth, 0);
        AddImmediate(now, cloth, 2);
        const auto link = Link(before, now);
        Check("vertices that say so move", link.meshes[0] == 0 && link.blend[0] != 0);
    }
    {
        Tick before, now;
        auto plain = Record(1, At(0));
        AddImmediate(before, plain, 0);
        AddImmediate(now, plain, 2);
        Check("vertices that don't aren't the same points", Link(before, now).meshes[0] == -1);
    }
    {
        // A shadow volume: this tick's vertices and triangles have nothing to do with the last's, but it goes where its object goes.
        Tick before, now;
        auto volume = Record(1, At(0));
        volume.draw.rebuilt = true;
        volume.draw.vertices_move = true;
        volume.draw.index_count = 30;
        AddImmediate(before, volume, 0);
        AddImmediate(before, volume, 1);
        volume.draw.transform = At(2);
        volume.draw.index_count = 24;
        AddImmediate(now, volume, 7);
        now.vertices.push_back({.position = {9, 0, 0}});
        now.meshes.back().vertex_count = 2;
        AddImmediate(now, volume, 8);
        const auto link = Link(before, now);
        Check("a rebuilt draw follows its object, whatever its vertices", link.meshes[0] == 0 && link.meshes[1] == 1);
        Check("but they're not blended, not being the same points", link.blend[0] == 0 && link.blend[1] == 0);
    }
    {
        Tick before, now;
        auto volume = Record(1, At(0));
        volume.draw.rebuilt = true;
        AddImmediate(before, volume, 0);
        volume.draw.jump_distance = 1.0f;
        volume.draw.transform = At(5);
        AddImmediate(now, volume, 0);
        Check("a rebuilt draw can still jump", Link(before, now).meshes[0] == -1);
    }
    {
        Tick before, now;
        auto volume = Record(1, At(0));
        AddImmediate(before, volume, 0);
        volume.draw.rebuilt = true;
        AddImmediate(now, volume, 7);
        Check("it takes both ticks to say so", Link(before, now).meshes[0] == -1);
    }
    {
        // Only part of a volume moving would leave it open.
        Tick before, now;
        auto volume = Record(1, At(0));
        volume.draw.rebuilt = true;
        AddImmediate(before, volume, 0);
        volume.draw.transform = At(2);
        AddImmediate(now, volume, 0);
        AddImmediate(now, volume, 0);
        const auto link = Link(before, now);
        Check("rebuilt draws move together or not at all", link.meshes[0] == -1 && link.meshes[1] == -1);
    }
    {
        Tick before, now;
        auto volume = Record(1, At(0));
        volume.draw.rebuilt = true;
        volume.draw.material.shadow_volume = noktus::ShadowVolume::Enter;
        AddImmediate(before, volume, 0);
        volume.draw.material.shadow_volume = noktus::ShadowVolume::Leave;
        AddImmediate(now, volume, 0);
        Check("marking a volume and unmarking it aren't the same draw", Link(before, now).meshes[0] == -1);
    }
    {
        Tick before, now;
        auto cloth = Record(1, At(0));
        cloth.draw.vertices_move = true;
        cloth.draw.jump_distance = 1;
        AddImmediate(before, cloth, 0);
        AddImmediate(now, cloth, 2);
        Check("a vertex jumping stops the blend", Link(before, now).blend[0] == 0);
    }
    {
        Tick before, now;
        Update(before, 1, 0, 0);
        Add(before, Record(1, At(0)));
        Update(now, 1, 0, 3);
        Add(now, Record(1, At(0)));
        Check("a pose moves on from the one its draw's match saw", Link(before, now).poses[0] == 0);
    }
    {
        Tick before, now;
        Update(before, 1, 0, 3);
        Add(before, Record(1, At(0)));
        Update(now, 1, 0, 3);
        Add(now, Record(1, At(0)));
        Check("an unchanged pose needs nothing", Link(before, now).poses[0] == -1);
    }
    {
        Tick before, now;
        Update(before, 1, 0, 0);
        Add(before, Record(1, At(0)));
        Update(now, 1, 0, 300);
        auto draw = Record(1, At(0));
        draw.draw.jump_distance = 200;
        Add(now, draw);
        Check("a pose that jumps isn't blended", Link(before, now).poses[0] == -1);
    }
    {
        Tick before;
        Tick now;
        Update(now, 1, 0, 1);
        Update(now, 2, 0, 1);
        Update(now, 1, 0, 2);
        Update(now, 1, 8, 2);
        const auto rewrites = noktus::FindRewrites(now);
        Check("a range written twice is repeated", rewrites.repeated[0] != 0 && rewrites.repeated[2] != 0 && rewrites.repeated[1] == 0 && rewrites.repeated[3] == 0);
        Check("and only the last write is last", rewrites.last[0] == 0 && rewrites.last[2] != 0 && rewrites.last[1] != 0 && rewrites.last[3] != 0);
    }
    {
        Tick before, now;
        before.views = {At(0), At(1)};
        now.views = {At(2), At(3), At(4)};
        auto link = Link(before, now);
        Check("views pair in order", link.views[0] == 0 && link.views[1] == 1 && link.views[2] == -1);
        Add(before, Record(1, At(0)));
        Add(now, Record(1, At(5)));
        now.camera_cut = true;
        link = Link(before, now);
        Check("not across a camera cut", link.views[0] == -1);
        Check("though objects still continue", link.meshes[0] == 0);
    }
}

} // namespace

// A tick's draws and blits run together by pass, in order, and nothing else counts.
void Passes() {
    Tick tick;
    tick.Record(Tick::Blit{}, std::nullopt); // given between ticks
    tick.Record(Tick::Clear{}, noktus::Pass::Sky);
    tick.Record(Tick::Blit{}, noktus::Pass::TextureAnimation);
    tick.Record(Tick::Mesh{}, noktus::Pass::Ground);
    tick.Record(Tick::Flat{}, noktus::Pass::Ground);
    tick.Record(Tick::UpdateTexture{}, noktus::Pass::Water);
    tick.Record(Tick::Mesh{}, noktus::Pass::Characters);
    tick.Record(Tick::Blit{}, noktus::Pass::Characters);
    tick.Record(Tick::Flat{}, noktus::Pass::Ground);
    std::vector<noktus::PassStretch> stretches = {{.pass = noktus::Pass::Fade, .draws = 9}};
    noktus::PassStretches(tick, stretches);
    const auto is = [&](std::size_t i, noktus::Pass pass, std::uint32_t draws, std::uint32_t copies) {
        return i < stretches.size() && stretches[i].pass == pass && stretches[i].draws == draws && stretches[i].copies == copies;
    };
    Check("a tick's passes run in order, with draws and blits counted", stretches.size() == 4 && is(0, noktus::Pass::TextureAnimation, 0, 1) &&
                                                                            is(1, noktus::Pass::Ground, 2, 0) && is(2, noktus::Pass::Characters, 1, 1) && is(3, noktus::Pass::Ground, 1, 0));
    Check("each command keeps its pass beside it, and one given between ticks has none", tick.passes.size() == tick.commands.size() && !tick.passes[0]);
}

int main() {
    Places();
    Maths();
    Links();
    Passes();
    std::puts(g_failures == 0 ? "motion: passed" : "motion: FAILED");
    return g_failures == 0 ? 0 : 1;
}
