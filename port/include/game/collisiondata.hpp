#pragma once

#include "common.h"

#include <libvu0.h>

#include "mathutil.hpp"

namespace dc::ui::node {
class ScreenValues;
}

namespace dc::game {

/**
 * Actions of the dungeon debug overlay, as DebugInfoCode and DebugInfomationIF give them.
 */
// clang-format off
enum DebugInfoCodeId {
    DEBUG_INFO_NONE           = 0,   /**< Nothing. */
    DEBUG_INFO_CLOSE          = 1,   /**< Close the overlay. */
    DEBUG_INFO_MINIMAP_VIEW   = 10,  /**< View the minimap. */
    DEBUG_INFO_COLLISION      = 20,  /**< Show collision. */
    DEBUG_INFO_ITEM_PUT_ZONE  = 30,  /**< Show item placement zones. */
    DEBUG_INFO_UNK_28         = 40,  /**< Handled but never offered. */
    DEBUG_INFO_BGM_PLAY       = 41,  /**< Play background music. */
    DEBUG_INFO_VIEW_INFO      = 50,  /**< Show view information. */
    DEBUG_INFO_UNK_3C         = 60,  /**< Handled but never offered. */
    DEBUG_INFO_PARAMETER      = 70,  /**< Edit parameters. */
    DEBUG_INFO_FLOOR_ATRA_GET = 80,  /**< Take the floor's Atla. */
    DEBUG_INFO_EVENT_TEST     = 90,  /**< Test an event. */
    DEBUG_INFO_RELOAD_ENEMY   = 100, /**< Reload the monsters. */
    DEBUG_INFO_LIGHT_MODE     = 110, /**< Change the lighting. */
    DEBUG_INFO_SET_STATUS     = 120, /**< Set a status ailment. */
    DEBUG_INFO_SE_PLAY        = 130, /**< Play a sound effect. */
    DEBUG_INFO_SET_CHR_KEY    = 140, /**< Place a character door. */
    DEBUG_INFO_ULTRA_MAN      = 150, /**< Make the player invincible. */
};

// clang-format on

/**
 * Element bits of a hit, in WEAPON_ELEMENT_KIND order.
 */
// clang-format off
enum HitElementFlag {
    HIT_ELEMENT_FIRE    = 0x01, /**< Fire. */
    HIT_ELEMENT_COLD    = 0x02, /**< Cold. */
    HIT_ELEMENT_THUNDER = 0x04, /**< Thunder. */
    HIT_ELEMENT_WIND    = 0x08, /**< Wind. */
    HIT_ELEMENT_HOLY    = 0x10, /**< Holy. */
};

// clang-format on

class CTexture;

/**
 * Builds a resource path by putting one of the fixed prefixes before a name.
 */
char *NameExchg(char *name, int language);

/**
 * Records one hit that the collision test found.
 */
struct COLLISION_HIT {
    sceVu0FVECTOR pos;        /**< Where the hit landed. */
    sceVu0FVECTOR base_point; /**< Homogeneous point reset to the origin when the hit is recorded. */
    sceVu0FVECTOR velocity;   /**< The way the hit throws what it hit. */
    u8            unk_30[4];
    s32           damage;     /**< What the hit takes off. */
    float         scale_rate; /**< Scale factor the hit was recorded with. */
    float         radius;     /**< How far from its position the hit reaches. */
    float         unk_40;
    s32           life;         /**< Steps the hit still tests for. */
    s32           target_mask;  /**< Sides the hit can strike: 1 the player, 2 monsters. */
    s32           kind;         /**< 2 for a small hit, 3 for a blow, 4 for a heavy blow. */
    s32           flags;        /**< What the hit does besides damage. */
    s32           attribute;    /**< Attribute value the hit was recorded with. */
    s32           owner;        /**< Identifies what dealt the hit, or -1. */
    s32           monster_no;   /**< Monster that dealt the hit, or -1. */
    s32           attack_no;    /**< Which of its owner's attacks dealt the hit, or -1. */
    char         *vs_monster;   /**< The attacker's monster-effectiveness table. */
    s32           target_kind;  /**< Attachment family the hit only harms, or -1. */
    s32           weapon_flags; /**< Flags of the weapon that dealt the hit. */
    s32           phase;        /**< The hit tests only while this equals ready_phase. */
    s32           ready_phase;  /**< Value phase has to reach before the hit tests. */
    u8            unk_78[8];
    sceVu0FVECTOR knockback_origin; /**< Point the hit pushes what it hit away from. */
    float         knockback_speed;  /**< Distance the push moves each step at first. */
    float         knockback_decay;  /**< Amount the push slows by each step. */
    s32           knockback_mode;   /**< 2 for a hit that pushes what it hit. */
    u8            unk_9C[4];
    // Port additions: a capsule (docs/COMBAT_ACTIONS.md, "Capsules").
    sceVu0FVECTOR end;     /**< A capsule's other end, pos being its first; pos itself for a sphere. */
    s32           capsule; /**< Nonzero where the hit is a capsule from pos to end. */
    u8            pad_B4[0xC];
};

// Retail's record was 0xA0; the port's capsule end follows it.
STATIC_ASSERT(sizeof(COLLISION_HIT) == 0xC0);

/**
 * Holds the hits the collision test found this frame.
 */
class CCollisionData {
public:
    COLLISION_HIT hit[96];    /**< Every hit the test found this frame. */
    s32           active[96]; /**< Nonzero while each hit is still in use. */
    s32           now_hit;    /**< Indexes the hit record being filled in. */
    u8            unk_3D84[0xC];

    /**
     * Monster that dealt a hit, or -1.
     */
    int GetMonsterOwner(int index) { return hit[index].monster_no; }

    /**
     * What a hit does besides damage.
     */
    int GetFlags(int index) { return hit[index].flags; }

    /**
     * What dealt a hit, or -1.
     */
    int GetUserID(int index) { return hit[index].owner; }

    /**
     * Names what deals the hit being filled in.
     */
    void SetUserID(int id, int attack) {
        hit[now_hit].owner = id;
        hit[now_hit].attack_no = attack;
    }

    /**
     * The record of one hit.
     */
    COLLISION_HIT *Get(int index) { return &hit[index]; }

    /**
     * Sets the way a hit throws what it hit.
     */
    void SetVelocity(int index, float *direction, float scale) {
        sceVu0FVECTOR normalized;
        sceVu0Normalize(normalized, direction);
        sceVu0ScaleVectorXYZ(hit[index].velocity, normalized, scale);
    }

    /**
     * Finds an active hit that reaches a sphere, or with `end` the capsule from `position` to `end`, or -1. A capsule meets a capsule
     * where their nearest points are within both radii; spheres test as retail's.
     */
    int FindMonsterHit(float *position, float radius, const float *end = nullptr);

    /**
     * Makes the hit just set (Set) a capsule from its position to `end`.
     */
    void SetEnd(int index, const float *end);

    /**
     * The point of a hit nearest `point`, into `out`: its position for a sphere, the nearest point along a capsule.
     */
    void NearestPoint(int index, const float *point, float *out) const;

    /**
     * Records a hit, and returns the index of its record.
     */
    int Set(float *position, int damage, int life, float radius, float scale_rate, int target_mask, int kind, int flags, int attribute);

    /**
     * Reports which recorded hit reaches the player.
     */
    int CheckHitUser(float *position, int mask, float height, float radius = 0.0f);

    /**
     * Records the push a hit gives whatever it struck.
     */
    void SetKickBack(float *origin, float speed, float decay, int mode);
};

STATIC_ASSERT(sizeof(CCollisionData) == 96 * sizeof(COLLISION_HIT) + 0x190);

/**
 * Tells whether a key item may be dropped on the floor.
 */
int SetGateKeyStack(int item);

/**
 * Empties the list of key items waiting to be dropped.
 */
void ClearGateKeyStack();

/**
 * Clears the debug overlay's state.
 */
void DebugInfomationInit();

/**
 * Moves through the debug overlay's pages with the pad.
 */
int DebugInfomationIF();

/**
 * The values of the card naming the dungeon and floor just entered (game:floor_card), of the dungeon's own picture, its number about the middle its
 * language's has; and whether it says the floor's other side, or else that it's limited.
 */
void SetFloorCard(ui::node::ScreenValues &values, const CTexture *texture, int dungeon, int floor, bool other_side, bool limited, int alpha);

/**
 * Draws the caption naming the dungeon and floor the party has just entered.
 */
void StartMessageDraw(CTexture *texture, int dungeon, int floor, int ura, int alpha);

} // namespace dc::game
