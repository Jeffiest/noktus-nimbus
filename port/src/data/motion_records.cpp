#include "data/motion_records.hpp"

#include <cstring>
#include <mutex>
#include <format>

#include "data/data_read.hpp"
#include "data/model_index.hpp"

namespace dc::data::motion_records {

namespace {

std::uint32_t WordAt(const void *bytes, std::size_t at) {
    std::uint32_t value = 0;
    std::memcpy(&value, static_cast<const std::uint8_t *>(bytes) + at, 4);
    return value;
}

constexpr std::uint64_t kHeader = 16;

// The store's words after its header, if it's one this game reads ("MREC", version 1); none otherwise. Read once a data generation.
std::uint64_t StoreWords() {
    static std::mutex    lock;
    static std::uint64_t generation = ~0ull;
    static std::uint64_t words = 0;
    std::lock_guard      guard(lock);
    if (const std::uint64_t now = DataReadGeneration(); generation != now) {
        generation = now;
        words = 0;
        std::array<std::uint8_t, kHeader> header{};
        if (DataReadReadRange("motion_records.bin", 0, header) && std::memcmp(header.data(), "MREC", 4) == 0 && WordAt(header.data(), 4) == 1) {
            words = WordAt(header.data(), 8);
        }
    }
    return words;
}

} // namespace

std::shared_ptr<const Records> Find(const void *bytes) {
    const std::optional<std::string> alias = model_index::AliasOf(bytes);
    if (!alias) {
        return nullptr;
    }
    const std::optional<model_index::Entry> entry = model_index::Find(*alias);
    // Only for the very bytes converted: a datapack's own file is the game's to read.
    if (!entry || !entry->records || !model_index::Converted(bytes, *entry)) {
        return nullptr;
    }
    const model_index::MotionPlace &place = *entry->records;
    // Within the store, as its header says it runs, so an entry's words can't make the game reserve past it.
    const std::uint64_t held = StoreWords();
    if (place.channels > held || place.keys > held || place.matrices > held) {
        return nullptr;
    }
    const std::uint64_t        words = place.bind ? place.matrices * 16 : place.channels * 4 + place.keys * 8;
    if (place.offset < kHeader || (place.offset - kHeader) / 4 + words > held || place.offset % 4 != 0) {
        return nullptr;
    }
    std::vector<std::uint8_t>  range(words * 4);
    if (!range.empty() && !DataReadReadRange("motion_records.bin", place.offset, range)) {
        return nullptr;
    }
    auto records = std::make_shared<Records>();
    records->alias = entry->alias;
    records->bind = place.bind;
    if (place.bind) {
        records->matrices.resize(words);
        std::memcpy(records->matrices.data(), range.data(), range.size());
        return records;
    }
    records->channels.resize(place.channels);
    records->keys.resize(place.keys);
    std::memcpy(records->channels.data(), range.data(), place.channels * 16);
    if (place.keys > 0) {
        std::memcpy(records->keys.data(), range.data() + place.channels * 16, place.keys * 32);
    }
    std::uint64_t counted = 0;
    for (const std::array<std::uint32_t, 4> &channel : records->channels) {
        counted += channel[3];
    }
    if (counted != place.keys || records->channels.empty()) {
        return nullptr;
    }
    return records;
}

std::string Differ(const Records &records, const void *bytes, std::size_t size) {
    if (records.bind) {
        if (records.matrices.size() * 4 != size || std::memcmp(records.matrices.data(), bytes, size) != 0) {
            return "bind matrices";
        }
        return {};
    }
    // As CreateAnimeDataEX walks the file: a 32-byte header (frame, target, type, a spare, key count, more), then the keys.
    std::size_t at = 0;
    std::size_t key = 0;
    for (std::size_t c = 0; c < records.channels.size(); c++) {
        if (at + 32 > size) {
            return std::format("channel {} past the file", c);
        }
        const std::array<std::uint32_t, 4> &channel = records.channels[c];
        if (WordAt(bytes, at) != channel[0] || WordAt(bytes, at + 4) != channel[1] || WordAt(bytes, at + 8) != channel[2] || WordAt(bytes, at + 16) != channel[3]) {
            return std::format("channel {}'s header", c);
        }
        const std::size_t count = channel[3];
        if (at + 32 + count * 32 > size || key + count > records.keys.size() ||
            (count > 0 && std::memcmp(static_cast<const std::uint8_t *>(bytes) + at + 32, records.keys[key].data(), count * 32) != 0)) {
            return std::format("channel {}'s keys", c);
        }
        const bool more = WordAt(bytes, at + 20) != 0;
        at += 32 + count * 32;
        key += count;
        if (more != (c + 1 < records.channels.size())) {
            return std::format("the file's channels end otherwise than at {}", c + 1);
        }
    }
    return {};
}

} // namespace dc::data::motion_records
