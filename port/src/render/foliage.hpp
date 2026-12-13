#pragma once

/**
 * @file
 * Leaves drawn as foliage (a prototype, roadmap CUTOUT_GEOMETRY): a pack model's material marked `"extras": {"foliage": true}`, such as the
 * plants converted from the game's cutouts, is lit as a plant's leaves (Noktus's MeshDraw::foliage): light wraps round and passes through
 * them, and the occlusion that closes them in counts a part. A draw says whether it's foliage (Scope).
 */

namespace dc::render::foliage {

/** Whether foliage is lit as such: never with DC_FOLIAGE=0, for comparing. */
bool On();

/** Around a surface's draw: whether it's a plant's leaves. Restored after. */
class Scope {
public:
    explicit Scope(bool foliage);
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

private:
    bool previous;
};

/** Whether the surface being drawn is lit as foliage (Scope), with it on. */
bool Wanted();

/** Around a generated plant's leaves: a volume of cards, not a sheet (Noktus's MeshDraw::volume). Restored after. */
class Volume {
public:
    Volume();
    ~Volume();
    Volume(const Volume &) = delete;
    Volume &operator=(const Volume &) = delete;

private:
    bool previous;
};

/** Whether the surface being drawn is a volume of leaves (Volume). */
bool InVolume();

/** Around a strand's draws (a vine, moss, ivy): thin as they are, so never in ambient occlusion's depth (Noktus's MeshDraw::thin). Restored after. */
class Thin {
public:
    Thin();
    ~Thin();
    Thin(const Thin &) = delete;
    Thin &operator=(const Thin &) = delete;

private:
    bool previous;
};

/** Whether the surface being drawn is thin (Thin). */
bool InThin();

/** Around a strand's draws that lie on a surface (ivy on a trunk): drawn this much nearer the eye (Noktus's MeshDraw::lift). Restored after. */
class Lift {
public:
    explicit Lift(float by);
    ~Lift();
    Lift(const Lift &) = delete;
    Lift &operator=(const Lift &) = delete;

private:
    float previous;
};

/** How much nearer the surface being drawn is drawn (Lift), in the world's units; 0 outside one. */
float Lifted();

} // namespace dc::render::foliage
