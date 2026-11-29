#include "journal/bestiary.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <print>
#include <type_traits>

#include "dun/gameloop.hpp"
#include "monstorunit.hpp"

namespace dc::journal::bestiary {

namespace {

constexpr std::uint32_t kVersion = 1;
constexpr int           kEntries = static_cast<int>(std::size(game::MonstorTable));
constexpr int           kSlots = static_cast<int>(std::extent_v<decltype(game::CMonstorUnit::model)>);
constexpr int           kDungeons = 7;
// Each entry's record in the chunk: seen, the dungeons, then the defeated count, little-endian.
constexpr std::size_t kRecordBytes = 4;

std::array<Record, kEntries> g_records{};
// The table entry each of the floor's kinds was set up from, -1 for none yet.
std::array<int, kSlots> g_floor_kinds = [] {
    std::array<int, kSlots> kinds{};
    kinds.fill(-1);
    return kinds;
}();

Record *RecordOfSlot(int slot) {
    if (slot < 0 || slot >= kSlots || g_floor_kinds[slot] < 0) {
        return nullptr;
    }
    return &g_records[g_floor_kinds[slot]];
}

void See(Record &record) {
    record.seen = true;
    if (game::selectMapNo >= 0 && game::selectMapNo < kDungeons) {
        record.dungeons |= static_cast<std::uint8_t>(1U << game::selectMapNo);
    }
}

} // namespace

void NoteFloorKind(int slot, int entry) {
    if (slot >= 0 && slot < kSlots) {
        g_floor_kinds[slot] = entry >= 0 && entry < kEntries ? entry : -1;
    }
}

void NoteSeen(int slot) {
    if (Record *record = RecordOfSlot(slot); record != nullptr) {
        See(*record);
    }
}

void NoteDefeated(int slot) {
    if (Record *record = RecordOfSlot(slot); record != nullptr) {
        See(*record);
        record->defeated = std::min(record->defeated + 1, static_cast<int>(std::numeric_limits<std::uint16_t>::max()));
    }
}

Record Of(int entry) {
    return entry >= 0 && entry < kEntries ? g_records[entry] : Record{};
}

std::optional<save::ExtensionChunk> SaveChunk() {
    if (std::ranges::none_of(g_records, [](const Record &record) { return record.seen; })) {
        return std::nullopt;
    }
    save::ExtensionChunk chunk{
        .tag = {'B', 'S', 'T', 'Y'},
          .version = kVersion
    };
    for (const Record &record : g_records) {
        const auto defeated = static_cast<std::uint16_t>(record.defeated);
        chunk.payload.push_back(record.seen ? 1 : 0);
        chunk.payload.push_back(record.dungeons);
        chunk.payload.push_back(static_cast<std::uint8_t>(defeated & 0xFF));
        chunk.payload.push_back(static_cast<std::uint8_t>(defeated >> 8));
    }
    return chunk;
}

void LoadChunk(const save::ExtensionChunk *chunk) {
    g_records = {};
    if (chunk == nullptr) {
        return;
    }
    if (chunk->version != kVersion || chunk->payload.size() % kRecordBytes != 0) {
        std::println(stderr, "bestiary: the save's monsters met cannot be read (version {}); none are met", chunk->version);
        return;
    }
    // A table that grew leaves its new entries unmet; one that shrank drops what it no longer has.
    const std::size_t count = std::min(chunk->payload.size() / kRecordBytes, g_records.size());
    for (std::size_t entry = 0; entry < count; entry++) {
        const std::uint8_t *bytes = &chunk->payload[entry * kRecordBytes];
        g_records[entry] = {.seen = bytes[0] != 0,
                            .defeated = bytes[2] | (bytes[3] << 8),
                            .dungeons = static_cast<std::uint8_t>(bytes[1] & ((1U << kDungeons) - 1))};
    }
}

void RegisterSaveChunk() {
    save::ExtensionRegister("BSTY", [](game::CSaveData &) { return SaveChunk(); }, LoadChunk);
}

} // namespace dc::journal::bestiary
