#include "shot_freefuncs.hpp"

#include <libvu0.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <print>
#include <string>

#include "btactstatus.hpp"
#include "btmisc.hpp"
#include "character.hpp"
#include "charaheight.hpp"
#include "cloth.hpp"
#include "clothread.hpp"
#include "clsmes.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "dranmapfield.hpp"
#include "dun/gameloop.hpp"
#include "dungeoneventman.hpp"
#include "dungeonmap.hpp"
#include "frame.hpp"
#include "healeffect.hpp"
#include "hitvalue.hpp"
#include "itemdata.hpp"
#include "mainselect.hpp"
#include "mathutil.hpp"
#include "menu_dungeon.hpp"
#include "menu_inventory.hpp"
#include "menu_tree.hpp"
#include "mglib.hpp"
#include "monstorunit.hpp"
#include "motionmodel.hpp"
#include "nowload.hpp"
#include "qol/features.hpp"
#include "rect.hpp"
#include "render/passes.hpp"
#include "snd.hpp"
#include "texture.hpp"
#include "userstatus.hpp"

namespace dc::game {

s32   DebugStatus[21];
float StatusColor[3];
int   statusAlarmRate;

namespace {

/**
 * Number of floors in each dungeon.
 */
constexpr std::array<int, 7> maxFloorTbl = {15, 17, 18, 18, 15, 25, 100};

/**
 * Number of ripple slots on the water.
 */
constexpr int WATER_WAVE_LING_COUNT = 6;

/**
 * The water the party is standing in and the nearest water surface.
 */
CHECK_WATER_INFO CheckWaterInfo;

/**
 * Rings spreading across the water.
 */
std::array<WATER_WAVE_LING, WATER_WAVE_LING_COUNT> WaterWaveLing;

/**
 * Name of the map held in the jump cache.
 */
std::string BtCfgCash;

/**
 * Frames remaining before the next ring appears.
 */
int WaterWaveLingWait;

/**
 * Frames remaining before healing water restores the party again.
 */
int healingSpeed;

/**
 * Whether the healing effect still owes the scene its ambient colour back.
 */
int healingSpeed_flg;

/**
 * Phase of the low-life warning pulse.
 */
float statusAlarmCounter;

/**
 * Steps since poison last took its toll.
 */
int poison_counter;

/**
 * Whether the jump cache holds a map.
 */
int BtCfgFlag;

/**
 * Message file number loaded for the cached map jump.
 */
int BtSteebMsgNo;

/**
 * Reports whether the party stands in the water of the nearest map part, records the surface
 * point in CheckWaterInfo and starts the splash as they enter it.
 */
int CheckHealingWater() {
    float        position[4];
    float        water_position[4];
    PARTS_WATER *nearest_water = nullptr;
    float        nearest_distance = 160.0f;
    float        water_x = 0.0f;
    float        water_y = 0.0f;
    float        water_z = 0.0f;

    sceVu0CopyVector(position, CharaMain.pos);

    for (int row = 0; row < 16; row++) {
        for (int column = 0; column < 16; column++) {
            const int parts_no = NowDngMap->cells[(row * 20) + column].parts_no;

            if (parts_no != -1) {
                CDungeonParts *part = &NowDngMap->parts[parts_no];
                PARTS_WATER   *water = &part->water;

                if (part->water.used != 0) {
                    water_position[0] = 160.0f * static_cast<float>(column);
                    water_position[1] = water->vertex[0][1];
                    water_position[2] = 160.0f * static_cast<float>(row);

                    const float distance = DistVector(position, water_position);

                    if (distance < nearest_distance) {
                        nearest_water = water;
                        nearest_distance = distance;
                        water_x = water_position[0];
                        water_y = water_position[1];
                        water_z = water_position[2];
                    }
                }
            }
        }
    }

    if (nearest_distance < 160.0f && position[0] >= water_x + nearest_water->vertex[0][0] && position[0] < water_x + nearest_water->vertex[3][0] && position[2] >= water_z + nearest_water->vertex[0][2] && position[2] < water_z + nearest_water->vertex[3][2] && position[1] < water_y) {
        position[1] = water_y;
        sceVu0CopyVector(CheckWaterInfo.surface_position, position);
        BtActStatus.in_water = true;

        if (Water_Splash_actFlag == 0 && CheckWaterInfo.in_water == 0 && CheckWaterInfo.dry_position[1] - CheckWaterInfo.surface_position[1] > 0.5f) {
            Water_Splash.SetPosition(CheckWaterInfo.surface_position);
            Water_Splash.SetMotion(0, 6);
            SndSePlay(SE_WATER_SPLASH, -1, 0);
            Water_Splash_actFlag = 1;
        }

        CheckWaterInfo.in_water = true;
        return 1;
    }

    sceVu0CopyVector(CheckWaterInfo.dry_position, position);
    CheckWaterInfo.in_water = false;
    return 0;
}

/**
 * Reports whether the party stands in the healing zone of the map part under them.
 */
int CheckHealZone() {
    float position[4];
    float center[4];
    float low[4];
    float high[4];

    sceVu0CopyVector(position, CharaMain.pos);
    BtActStatus.in_water = false;

    const int column = static_cast<int>((80.0f + position[0]) / 160.0f);
    const int row = static_cast<int>((80.0f + position[2]) / 160.0f);
    const int parts_no = NowDngMap->cells[(row * 20) + column].parts_no;

    if (parts_no == MAP_PARTS_NONE) {
        return 0;
    }

    CDungeonParts *part = &NowDngMap->parts[parts_no];

    if (part->heal_on == 0) {
        return 0;
    }

    sceVu0CopyVector(center, part->heal_pos);
    center[0] += 160.0f * static_cast<float>(column);
    center[2] += 160.0f * static_cast<float>(row);
    sceVu0CopyVector(low, center);
    sceVu0CopyVector(high, center);
    low[0] -= part->heal_width / 2.0f;
    low[2] -= part->heal_depth / 2.0f;
    high[0] += part->heal_width / 2.0f;
    high[2] += part->heal_depth / 2.0f;

    if (position[0] >= low[0] && position[0] <= high[0] && position[2] >= low[2] && position[2] < high[2] && position[1] < center[1]) {
        BtActStatus.in_water = true;
        return 1;
    }

    return 0;
}

} // namespace

void WaterSplash_Init() {
    Water_Splash_actFlag = 0;
    CheckWaterInfo.in_water = false;

    for (WATER_WAVE_LING &ling : WaterWaveLing) {
        ling.life = 0;
    }

    WaterWaveLingWait = 0;
}

void HealingWater() {
    if (CheckHealZone() || CheckHealingWater()) {
        if (healingSpeed <= 0) {
            const int chara = UserStatus->cur_chara;
            UserStatus->AddDrink(chara, 0xFF, 255.0f);
            UserStatus->AddNowLife(chara, 0xFF, 255.0f);

            // QoL (docs/QOL.md): the rest of the party drinks and heals too, though not one who has fallen.
            if (qol::Get().party_pool_restoration) {
                for (int member = 0; member < UserStatus->party_size; member++) {
                    if (member != chara && UserStatus->hp[member] > 0) {
                        UserStatus->AddDrink(member, 0xFF, 255.0f);
                        UserStatus->AddNowLife(member, 0xFF, 255.0f);
                    }
                }
            }

            healingSpeed = 10;
        } else {
            healingSpeed--;
        }

        if (HealEffect.active == 0) {
            const int max_hp = UserStatus->max_hp[UserStatus->cur_chara];
            const int now_hp = UserStatus->hp[UserStatus->cur_chara];

            if (now_hp != max_hp) {
                float position[4];
                sceVu0CopyVector(position, CharaMain.pos);
                HealEffect.Set(position);
                SndSePlay(SE_CHARA_RECOVER, -1, 0);
                healingSpeed_flg = 1;
            }
        } else if (healingSpeed_flg) {
            setUnitAmbientAnime(60.0f, 1.0f, 0.0f, 122.0f, 208.0f);
            healingSpeed_flg = 0;
        }
    }
}

void DrawWaterLing() {
    float      corner[4][4];
    int        screen[4][4];
    sceGsAlpha alpha;
    sceGsZbuf  zbuf;

    CTexture *ripple = TexManager.GetTexture("d00e01", -1);

    alpha = mgAlpha;
    alpha.bits.a = 0;
    alpha.bits.b = 2;
    alpha.bits.c = 0;
    alpha.bits.d = 1;
    MGSetGsALPHA(&alpha);

    zbuf = mgZBuffer;
    zbuf.bits.zmsk = 1;
    MGSetGsZBUF(&zbuf);

    for (const WATER_WAVE_LING &ling : WaterWaveLing) {
        if (ling.life > 0) {
            const float radius = ling.radius;
            const float x = ling.center[0];
            const float left = x - radius;
            corner[0][0] = left;
            const float y = ling.center[1];
            corner[0][1] = y;
            const float z = ling.center[2];
            const float near = z - radius;
            corner[0][2] = near;
            const float right = radius + x;
            corner[1][0] = right;
            corner[1][1] = y;
            corner[1][2] = near;
            corner[2][0] = left;
            corner[2][1] = y;
            const float far = radius + z;
            corner[2][2] = far;
            corner[3][0] = right;
            corner[3][1] = y;
            corner[3][2] = far;

            bool visible = true;

            for (int corner_no = 0; corner_no < 4; corner_no++) {
                corner[corner_no][3] = 1.0f;

                if (MGRotTransPers(screen[corner_no], corner[corner_no], 0) == 0) {
                    visible = false;
                }
            }

            if (visible) {
                const float fade = 2.8444445f * static_cast<float>(ling.life);
                set3DSprite(Vif1Packet, ripple, CRect_i_(0, 64, 64, 64), screen[0], screen[1], screen[2], screen[3], static_cast<unsigned char>(fade));
            }
        }
    }

    MGSetGsALPHA(nullptr);
    MGSetGsZBUF(nullptr);
}

void StepWaterLing() {
    if (CheckWaterInfo.in_water != 0) {
        WaterWaveLingWait++;

        if (WaterWaveLingWait >= 20) {
            WaterWaveLingWait = 0;

            for (WATER_WAVE_LING &ling : WaterWaveLing) {
                if (ling.life == 0) {
                    sceVu0CopyVector(ling.center, CheckWaterInfo.surface_position);
                    ling.radius = 2.0f;
                    ling.life = 45;
                    break;
                }
            }
        }
    }

    for (WATER_WAVE_LING &ling : WaterWaveLing) {
        if (ling.life > 0) {
            ling.radius += 0.2f;
            ling.life--;
        }
    }
}

float SetBattleStyle(int map_no, int preserve_bgm) {
    float         nearest = 10000.0f;
    sceVu0FVECTOR position;
    sceVu0FVECTOR player;
    float         bgm_volume = 0.0f;
    float         ambient_volume = 0.0f;

    sceVu0CopyVector(player, CharaMain.pos);

    for (int monster_no = 0; monster_no < 16; monster_no++) {
        if (NowMonstorUnit->monster[monster_no].state == -1) {
            continue;
        }

        if (NowMonstorUnit->monster[monster_no].revealed == 0) {
            continue;
        }

        NowMonstorUnit->chara[monster_no][0].GetPosition(position);
        nearest = std::min(nearest, DistVector(player, position));
    }

    if (map_no != 5) {
        const int floors = maxFloorTbl[map_no];

        if (UserStatus->cur_floor < floors - 1) {
            BtBattleMusic_Excg(nearest, &bgm_volume, &ambient_volume);

            if (ambient_volume > 0.0f) {
                SndAmbientPlay(0);
            }

            if (preserve_bgm == 0) {
                SndSetBgmVolf(bgm_volume);
            }

            SndAmbientSetVolf(ambient_volume);
        }
    }

    return nearest;
}

void BtStatusAlarmInit() {
    statusAlarmRate = 128;
    statusAlarmCounter = 0.0f;
}

void BtStatusAlarmAnime() {
    statusAlarmCounter += 0.10471976f;

    if (!(statusAlarmCounter < std::numbers::pi_v<float>) ) {
        statusAlarmCounter -= std::numbers::pi_v<float>;
    }

    statusAlarmRate = 192 - static_cast<int>(2.0f * (64.0f * std::sin(statusAlarmCounter)));
}

namespace {

// The values of a number of the HUD's (game:hud_number): its tens and ones always, its hundreds where it has any. Gives how many digits it shows.
int SetHudNumber(ui::node::ScreenValues &values, const std::string &under, int value) {
    const int hundreds = value / 100;
    const int rest = hundreds > 0 ? value - hundreds * 100 : value;
    values.Set(under + "has_hundreds", hundreds > 0);
    values.Set(under + "hundreds", static_cast<double>(hundreds));
    values.Set(under + "rest", ui::node::Vec2{hundreds > 0 ? 12.0f : 0.0f, 0.0f});
    values.Set(under + "tens", static_cast<double>(rest / 10));
    values.Set(under + "ones", static_cast<double>(rest % 10));
    return hundreds > 0 ? 3 : 2;
}

// Which of a gauge's colours shows, by how full it is.
const char *HudGaugeColour(const HudGauge &gauge) {
    if (!(gauge.now <= 0.2f * gauge.most)) {
        return gauge.life ? "well" : "whole";
    }

    return gauge.now <= 0.3f * gauge.most && !(gauge.now <= 0.15f * gauge.most) ? "low" : "critical";
}

} // namespace

void SetHudGauge(ui::node::ScreenValues &values, const std::string &under, const HudGauge &gauge) {
    values.Set(under + "alpha", static_cast<double>(MenuAlpha(gauge.alpha)));
    values.Set(under + "columns", static_cast<double>(std::max(gauge.columns - 2, 0) * 4));
    values.Set(under + "end", ui::node::Vec2{static_cast<float>((gauge.columns - 1) * 4), 0.0f});

    // The trough runs from the left cap's fourth column to the right cap's second on the frame's rows 4 to 10.
    const int trough = gauge.columns * 4 - 5;
    values.Set(under + "fill", static_cast<double>(gauge.now > 0.0f ? std::clamp(static_cast<int>(static_cast<float>(trough) * gauge.now / gauge.most), 0, trough) : 0));
    const std::string_view colour = HudGaugeColour(gauge);
    for (const char *name : {"well", "whole", "low", "critical"}) {
        values.Set(under + name, gauge.now > 0.0f && colour == name);
    }
    values.Set(under + "blink", ui::node::Color{1.0f, 0.0f, 0.0f, MenuAlpha(gauge.blink)});

    // A box of nothing is drawn a column back from its edge, as the game's fill box draws one of less than nothing.
    const auto box = [&](int width) {
        return ui::node::Rect2{width < 0 ? static_cast<float>(width) : 0.0f, static_cast<float>(gauge.experience_y), static_cast<float>(std::abs(width)), 2.0f};
    };
    values.Set(under + "has_experience", !gauge.life);
    values.Set(under + "track", box(gauge.track));
    values.Set(under + "has_gained", gauge.has_gained);
    values.Set(under + "gained", box(gauge.gained));

    values.Set(under + "numbers", ui::node::Vec2{static_cast<float>((gauge.columns - 1) * 4 + 8), 7.0f});
    const int digits = SetHudNumber(values, under + "now.", gauge.shown);
    values.Set(under + "after", ui::node::Vec2{static_cast<float>(digits * 10), 0.0f});
    SetHudNumber(values, under + "most.", static_cast<int>(gauge.most));
}

void topStatusInfo(int y, int selected_item, int floor) {
    // The bars touch the frame's top only as the HUD slides in from above it, which isn't a reach for the window's edge.
    render::Layer2DScope layer(render::Layer2D::Ui, render::Layer2DScope::kDiffersFromRule);
    const int chara = UserStatus->cur_chara;
    if (chara < 0 || chara >= 6) {
        return;
    }

    const int weapon_slot = UserStatus->equipped_weapon_slot[chara];
    if (weapon_slot < 0 || weapon_slot >= 11) {
        return;
    }

    const int georama = UserStatus->cur_georama;
    if (georama < 0 || georama >= 7) {
        return;
    }

    static ui::node::GameScreen screen("game:dungeon_hud");
    ui::node::ScreenValues     &values = screen.Values();
    const auto                  alarm = [](bool low) { return low ? static_cast<int>(static_cast<u8>(statusAlarmRate)) : 0x80; };

    y -= 10;
    values.Set("top", ui::node::Vec2{0.0f, static_cast<float>(y + BtActStatus.hud_shake_y)});

    const float life = UserStatus->hp[chara];
    const float life_max = UserStatus->max_hp[chara];
    SetHudGauge(values, "hp.",
                {.life = true, .now = life, .most = life_max, .shown = static_cast<int>(life), .columns = std::max((std::max(static_cast<int>(0.74f * life_max), 2) >> 2) + 1, 2),
                 .alpha = alarm(life <= 0.2f * life_max), .blink = statusAlarmRate});

    WEAPON_HAVE *weapon = &UserStatus->chara_weapons[chara][weapon_slot];
    const float  durability_max = weapon->durability;
    const float  durability = weapon->durability_f;
    const int    width = static_cast<int>(1.4949495f * durability_max);
    const int    exp_max = GetWeaponMaxExp(weapon);
    const int    top = y + BtActStatus.hud_shake_y;
    SetHudGauge(values, "weapon.",
                {.now = durability, .most = durability_max, .shown = GetDispVolumeForFloat(durability), .columns = std::max((std::max(width, 2) >> 2) + 2, 2),
                 .alpha = alarm(durability <= 0.2f * durability_max), .blink = statusAlarmRate, .track = width - 1,
                 .gained = static_cast<int>(static_cast<float>(weapon->experience) * (static_cast<float>(width) / static_cast<float>(exp_max))) - 1,
                 .experience_y = ((top + 0x1F) >> 1) * 2 - (top + 0x11), .has_gained = weapon->experience > 0});

    const float water_max = UserStatus->water_max[chara];
    const int   water = static_cast<int>(UserStatus->water_now[chara]);
    const int   places = static_cast<int>(water_max) / 10;
    values.Set("thirst", static_cast<double>(MenuAlpha(alarm(UserStatus->water_now[chara] < 0.15f * water_max))));
    values.Set("drops", static_cast<double>(places));
    values.Set("has_part", static_cast<int>(water_max) % 10 != 0);
    values.Set("part", ui::node::Vec2{static_cast<float>(places * 18 + 18), 0.0f});
    values.Set("held", static_cast<double>(water / 10 + (water % 10 != 0 ? 1 : 0)));
    for (int i = 0; i < std::min(water / 10 + 1, 32); i++) {
        values.Set(std::format("held.{}.gone", i), i < water / 10 ? 0.0 : static_cast<double>(3 - static_cast<int>(static_cast<float>(water % 10) / 2.5f)));
    }

    static float popupRGBRate = -PI;
    popupRGBRate += SIXTEENTH_PI;

    if (!(popupRGBRate < 0.0f)) {
        popupRGBRate -= PI;
    }

    const ITEM_PACK *pack = &UserStatus->item_pack;
    values.Set("items", 3.0);
    for (int i = 0; i < 3; i++) {
        const std::string item = std::format("items.{}.", i);
        const int         held = pack->quick_item_qty[i];
        const bool        has_item = pack->quick_item_slot[i] != -1;
        const int         glow = BtBySpeedFlag != 0 && pack->quick_item_slot[i] == ITEM_UNUSED_156 ? static_cast<int>(64.0f * std::sin(popupRGBRate)) + 0x3F : 0;
        values.Set(item + "glow", static_cast<double>(MenuAlpha(static_cast<u8>(glow + 0x80))));
        values.Set(item + "slot", static_cast<double>(i));
        values.Set(item + "has_item", has_item);
        values.Set(item + "has_count", has_item && held > 1);
        values.Set(item + "has_tens", has_item && held > 1 && held / 10 > 0);
        values.Set(item + "tens", static_cast<double>(held / 10));
        values.Set(item + "ones", static_cast<double>(held % 10));
    }

    values.Set("is_other_side", BtUraDongeon != 0);
    values.Set("has_crystal", BtEquipMasuisyou != 0);
    values.Set("has_map", BtEquipMap != 0);
    const bool last_floor = floor + 1 == maxFloorTbl__3[georama];
    values.Set("is_last_floor", last_floor);
    values.Set("has_floor", !last_floor);
    values.Set("has_floor_tens", floor + 1 >= 10);
    values.Set("floor_tens", static_cast<double>((floor + 1) / 10));
    values.Set("floor_ones", static_cast<double>((floor + 1) % 10));
    values.Set("floor_ones_place", ui::node::Vec2{floor + 1 >= 10 ? 18.0f : 12.0f, 0.0f});
    values.Set("chosen", ui::node::Vec2{static_cast<float>(252 + selected_item * 40), 0.0f});

    // The weapon at the bottom left, which shows as the top comes down.
    const int item = weapon->item_no;
    values.Set("armed", static_cast<double>(MenuAlpha(static_cast<u8>(y + 0x6A))));
    values.Set("armed_cell", ui::node::Rect2{item == defWeapon__2[chara] ? 32.0f : 0.0f, item == defWeapon__2[chara] || item == defWeapon__2[chara] + 1 ? 32.0f : 0.0f, 32.0f, 32.0f});

    DrawGameScreen(screen);
}

int StatusErrCheck(int status) {
    return (UserStatus->ailments[UserStatus->cur_chara] & status) ? 1 : 0;
}

int BtStatusErrColorSet() {
    int       ailing = 0;
    const int status = UserStatus->ailments[UserStatus->cur_chara];

    if (status & AILMENT_FREEZE) {
        StatusColor[0] = 127.5f;
        StatusColor[1] = 127.5f;
        StatusColor[2] = 127.5f;
        ailing = 1;
    }

    if (status & AILMENT_GOO) {
        StatusColor[0] = 50.0f;
        StatusColor[1] = 75.0f;
        StatusColor[2] = 127.5f;
        ailing = 1;
    }

    if (status & AILMENT_POISON) {
        StatusColor[0] = 47.0f;
        StatusColor[1] = 0.5f;
        StatusColor[2] = 63.75f;
        ailing = 1;
    }

    if (status & AILMENT_STAMINA) {
        StatusColor[0] = 127.5f;
        StatusColor[1] = 80.0f;
        StatusColor[2] = 15.0f;
        ailing = 1;
    }

    return ailing;
}

void BtStatusErrStep() {
    CUserStatus *status = UserStatus;
    const int    flags = status->ailments[status->cur_chara];

    poison_counter++;

    // Poison takes 4% of the character's max HP every 180 steps and shows the loss over them.
    if ((flags & AILMENT_POISON) && poison_counter >= 180) {
        const int chara = status->cur_chara;
        const int max_hp = status->max_hp[chara];
        const int damage = static_cast<int>(0.04 * max_hp);
        status->AddNowLife(chara, static_cast<s16>(-damage), 10.0f);

        float position[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        position[1] = CharaHeight(UserStatus);
        HitValueEntry(NowHitValue, position, damage, HIT_VALUE_PLAYER, CharaMain.frame);
    }

    if (poison_counter >= 180) {
        poison_counter = 0;
    }

    BtStatusErrColorSet();
}

void BtSetStatusErr(int status) {
    const int chara = UserStatus->cur_chara;

    switch (status) {
        case AILMENT_FREEZE:
            UserStatus->ailments[chara] |= status;
            UserStatus->ailments[chara] &= ~(AILMENT_STAMINA | AILMENT_POISON | AILMENT_GOO);
            UserStatus->ailment_frames[chara] = 300;
            SndSePlay(SE_STATUS_AILMENT, -1, 0);
            break;

        case AILMENT_STAMINA:
            if (!(UserStatus->ailments[chara] & AILMENT_FREEZE)) {
                UserStatus->ailments[chara] |= status;
                UserStatus->ailment_frames[chara] = 1800;
            }

            break;

        case AILMENT_POISON:
            if (!(UserStatus->ailments[chara] & (AILMENT_FREEZE | AILMENT_STAMINA))) {
                UserStatus->ailments[chara] |= status;
                UserStatus->ailments[chara] &= ~AILMENT_GOO;
                SndSePlay(SE_STATUS_AILMENT, -1, 0);
            }

            break;

        case AILMENT_CURSE:
            UserStatus->ailments[chara] |= status;
            SndSePlay(SE_STATUS_AILMENT, -1, 0);
            break;

        case AILMENT_GOO:
            if (!(UserStatus->ailments[chara] & (AILMENT_FREEZE | AILMENT_STAMINA | AILMENT_POISON))) {
                UserStatus->ailments[chara] |= status;
                SndSePlay(SE_STATUS_AILMENT, -1, 0);
            }

            break;

        default:
            break;
    }
}

void BtStatusErrDraw(int y) {
    static ui::node::GameScreen screen("game:hud_ailments");
    const int                   status = UserStatus->ailments[UserStatus->cur_chara];

    screen.Values().Set("position", ui::node::Vec2{0.0f, static_cast<float>(y - 10)});
    for (const auto &[name, flag] : {std::pair{"freeze", AILMENT_FREEZE}, std::pair{"stamina", AILMENT_STAMINA}, std::pair{"poison", AILMENT_POISON},
                                     std::pair{"curse", AILMENT_CURSE}, std::pair{"goo", AILMENT_GOO}}) {
        screen.Values().Set(name, (status & flag) != 0);
    }
    DrawGameScreen(screen);
}

void setItemToReserved(char *page_name, int x, int y, char *item_name, int dsax, int dsay) {
    CTexture *page = TexManager.GetTexture(page_name, -1);
    CTexture *item = TexManager.GetTexture(item_name, -1);

    int sbp = page->tex0 & 0x3FFF;
    int dbp = item->tex0 & 0x3FFF;
    int sbw = (page->tex0 >> 14) & 0x3F;
    int dbw = (item->tex0 >> 14) & 0x3F;

    MoveImageTest(Vif1Packet, sbp, sbw, 0x13, CRect_i_(x, y, 0x20, 0x20), dbp, dbw, 0x13, dsax, dsay, 0);
}

void BtMapJumpCashClear() {
    BtCfgCash.clear();
    BtCfgFlag = 0;
    BtSteebMsgNo = -1;
}

int BtMapJumpLoad(char *map_name) {
    int mes_size = 0;

    CUserStatus *status = UserStatus;
    int          msg_no = status->cur_georama;
    const int    floor = status->cur_floor;

    // From dungeon 6 on, the message file also changes every twenty floors.
    if (msg_no >= 6) {
        if (floor >= 20) {
            msg_no++;
        }

        if (floor >= 40) {
            msg_no++;
        }

        if (floor >= 60) {
            msg_no++;
        }

        if (floor >= 80) {
            msg_no++;
        }
    }

    if (msg_no != BtSteebMsgNo) {
        BtSteebMesBuffer.used = 0;
        u_char *mes = &BtSteebMesBuffer.base[static_cast<std::ptrdiff_t>(BtSteebMesBuffer.used) * 16];

        std::string mes_path = status->cur_georama == 6 ? std::format("dun/message/ww_mes/steve07_{}_{}.mes", msg_no - 5, LanguageCode)
                                                        : std::format("dun/message/ww_mes/steve0{}_{}.mes", msg_no + 1, LanguageCode);

        LoadFile(mes_path.data(), mes, &mes_size);
        wait_now_loading_vsync();
        DngMesStb.SetBuff(reinterpret_cast<short *>(mes));
        BtSteebMesBuffer.Alloc((((mes_size >> 6) + 1) << 6) >> 4);
        BtSteebMesBuffer.Align64();
        BtSteebMsgNo = msg_no;
    }

    TexManager.DeleteTextureBlock(42);
    MainMonstorUnit.CleanViewMonstor(0);
    NowDngMap = &MainDungeonMap;
    NowEventMan = &DngEventMan;

    if (BtCfgCash == map_name && BtCfgFlag != 0) {
        return 0;
    }

    BtCfgCash = map_name;

    MapModelBuffer.used = 0;
    u_int *pack = read_buffer;
    read_buffer = old_read_buffer;

    // NowDranMapField points at DranMapField.field, the start of the whole set.
    auto *field_set = reinterpret_cast<DRAN_MAP_FIELD_SET *>(NowDranMapField);

    for (int field_no = 0; field_no < 12; field_no++) {
        field_set->field[field_no].Initialize();
        field_set->collision[field_no] = nullptr;
        field_set->state[field_no] = 3;
    }

    field_set->field_count = 0;
    field_set->collision_count = 0;

    MainDungeonMap.initSubmap(&MapModelBuffer);

    for (CDungeonEvent &event : DngEventMan.slot) {
        event.name[0] = '\0';
        event.script_no = -1;
        event.parts_id = -1;
        event.switch_on = false;
        event.enabled = false;
    }

    for (CDungeonEventData &data : DngEventMan.event) {
        data.event = nullptr;
        data.switch_on = false;
        data.enabled = false;
        data.hold = 0;
        data.chara_done = -1;
    }

    std::string mpd_path = std::format("dun/mpd_pack/{}.mpd", map_name);
    std::string cfg_path = std::format("dun/{}.cfg", map_name);
    TEIGIAnalyz(cfg_path.data());

    int size = 0;
    LoadFile(mpd_path.data(), read_buffer, &size);
    wait_now_loading_vsync();

    if (size >= 6400000) {
        std::println("MAPDATA BUFFER OVER!! {}", size);
        exit__2(1);
    }

    TEIGIImgLoad(read_buffer, &MapModelBuffer);
    TEIGIMdsLoad(read_buffer, 0);

    CFrameAttr attr;
    attr.fog_enable = true;
    attr.clip_depth = 100.0f;
    attr.clip_enable = false;
    attr.program_option = 0;
    NowDngMap->box_body_model = LoadMDSFilePack(read_buffer, "ibox_0.mds", &MapModelBuffer);
    NowDngMap->box_lid_model = LoadMDSFilePack(read_buffer, "ibox_t.mds", &MapModelBuffer);
    NowDngMap->box_collision_model = LoadCollisionFilePack(read_buffer, "ibox_a.mds", &MapModelBuffer);
    NowDngMap->box_body_model->SetAttr(attr, 1, 0);
    NowDngMap->box_lid_model->SetAttr(attr, 1, 0);
    NowDngMap->chest_body_model = LoadMDSFilePack(read_buffer, "iboxs_0.mds", &MapModelBuffer);
    NowDngMap->chest_lid_model = LoadMDSFilePack(read_buffer, "iboxs_t.mds", &MapModelBuffer);
    NowDngMap->chest_collision_model = LoadCollisionFilePack(read_buffer, "iboxs_a.mds", &MapModelBuffer);
    NowDngMap->chest_body_model->SetAttr(attr, 1, 0);
    NowDngMap->chest_lid_model->SetAttr(attr, 1, 0);

    itemOpenSmall.LoadPack(read_buffer, "dun/etc/itemget_s/d01i02m", &MapModelBuffer, &MapModelBuffer, &itemOpenSmall_info, 0);
    itemOpenBig.LoadPack(read_buffer, "dun/etc/itemget_b/d01i01m", &MapModelBuffer, &MapModelBuffer, &itemOpenBig_info, 0);

    // The monsters get whatever the map left of its buffer.
    const int map_used = MapModelBuffer.used;
    MonstorModelBuffer.base = &MapModelBuffer.base[static_cast<std::ptrdiff_t>(map_used) * 16];
    MonstorModelBuffer.limit = 0xA7F80 - map_used;
    MonstorModelBuffer.used = 0;
    read_buffer = pack;

    // Only the low 32 bits of each arena address are shown.
    const auto low_address = [](CDataAlloc2<1> &arena) { return static_cast<u32>(reinterpret_cast<std::uintptr_t>(&arena.base[static_cast<std::ptrdiff_t>(arena.used) * 16])); };
    std::println("TotalMem = {}", 0xA7F80);
    std::println("MapVisualData   [{:x}]  {}/{}", low_address(MapModelBuffer), MapModelBuffer.used, MapModelBuffer.limit);
    std::println("MonstorData     [{:x}]  {}/{}", low_address(MonstorModelBuffer), MonstorModelBuffer.used, MonstorModelBuffer.limit);
    BtCfgFlag = 1;
    return 1;
}

void BtSet3DCellModel(float *world, CTexture *texture, float size, int x, int y, int width, int height, int alpha) {
    int top_left[4];
    int top_right[4];
    int bottom_left[4];
    int bottom_right[4];

    world[3] = 1.0f;

    if (MGRotTransPers3DSprite(top_left, bottom_right, world, size, size / 2.0f, 0) == 1) {
        top_right[0] = bottom_right[0];
        top_right[1] = top_left[1];
        top_right[2] = top_left[2];
        bottom_left[0] = top_left[0];
        bottom_left[1] = bottom_right[1];
        bottom_left[2] = bottom_right[2];

        set3DSprite(Vif1Packet, texture, CRect_i_(x, y, width, height), top_left, top_right, bottom_left, bottom_right, static_cast<unsigned char>(alpha));
    }
}

} // namespace dc::game
