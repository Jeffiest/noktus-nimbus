#include "sound_formats.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <ranges>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "bytes.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

using Json = nlohmann::ordered_json;
using View = std::span<const unsigned char>;

namespace {

constexpr std::uint32_t kNone = 0xFFFFFFFF;

// ---- Chunks and their tables ----

// A tag is matched either way round: the files store it as a little-endian word, but a tool writing it as text would be just as readable.
bool TagAt(View bytes, std::size_t at, std::string_view tag) {
    if (at + 4 > bytes.size()) {
        return false;
    }
    const std::string_view here(reinterpret_cast<const char *>(bytes.data() + at), 4);
    return here == tag || std::ranges::equal(here, tag | std::views::reverse);
}

// The first chunk called `name`, from its "SCEI" to its stated end, or none if there isn't one or its size doesn't fit. Chunks start on word
// boundaries.
std::optional<View> FindChunk(View file, std::string_view name) {
    for (std::size_t at = 0; at + 8 <= file.size(); at += 4) {
        if (!TagAt(file, at, "SCEI") || !TagAt(file, at + 4, name)) {
            continue;
        }
        if (at + 12 > file.size()) {
            return std::nullopt;
        }
        const std::size_t size = Word(file, at + 8);
        if (size < 16 || size > file.size() - at) {
            return std::nullopt;
        }
        return file.subspan(at, size);
    }
    return std::nullopt;
}

View Chunk(View file, std::string_view name) {
    const std::optional<View> chunk = FindChunk(file, name);
    if (!chunk) {
        Fail("a sound file has no {} chunk, or one whose size doesn't fit", name);
    }
    return *chunk;
}

// A table chunk's entries, each running from where it starts to the chunk's end, since an entry's own size isn't stored. One left out, or
// one starting at the very end, comes back empty, and an empty entry is read as left out.
std::vector<View> Entries(View chunk) {
    const std::uint32_t last = Word(chunk, 12);
    if (last == kNone) {
        return {};
    }
    const std::size_t count = std::size_t{last} + 1;
    if (count > (chunk.size() - 16) / 4) {
        Fail("a sound table of {} entries is longer than its chunk", count);
    }
    std::vector<View> entries;
    entries.reserve(count);
    for (std::size_t i = 0; i < count; i++) {
        const std::uint32_t start = Word(chunk, 16 + i * 4);
        if (start == kNone) {
            entries.emplace_back();
            continue;
        }
        if (start > chunk.size()) {
            Fail("a sound table's entry starts past its chunk");
        }
        entries.push_back(chunk.subspan(start));
    }
    return entries;
}

std::uint8_t Byte(View bytes, std::size_t at) {
    if (at >= bytes.size()) {
        Fail("a byte read past the end of {} bytes", bytes.size());
    }
    return bytes[at];
}

std::int8_t Signed(View bytes, std::size_t at) {
    return static_cast<std::int8_t>(Byte(bytes, at));
}

// ---- Where things are published ----

struct Place {
    std::string folder; // "<pack>.sound"
    std::string stem;   // the member's name without its extension, for a "<pack>.snd/<member>" key
};

Place PlaceFor(std::string_view key) {
    std::string safe;
    for (const char c : key) {
        const auto byte = static_cast<unsigned char>(c);
        const bool kept = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '/';
        safe += kept ? std::string(1, c) : std::format("%{:02x}", byte);
    }
    const auto without_extension = [](std::string_view name) { return name.substr(0, std::min(name.rfind('.'), name.size())); };
    Place             place;
    const std::size_t pack_end = safe.find(".snd/");
    if (pack_end != std::string::npos) {
        place.folder = safe.substr(0, pack_end) + ".sound";
        place.stem = std::string(without_extension(std::string_view(safe).substr(pack_end + 5)));
    } else {
        place.folder = std::string(without_extension(safe)) + ".sound";
    }
    return place;
}

void PublishJson(const fs::path &data, const std::string &path, const Json &document) {
    const std::string text = document.dump();
    PublishFile(data / path, View(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
}

// ---- Samples ----

struct Decoded {
    std::vector<std::int16_t> pcm;
    std::size_t               loop_start = 0; // in sample frames
    bool                      loops = false;
};

// The SPU2's ADPCM: 16-byte blocks, each a header byte (its shift in the low nibble, its prediction filter in the high), a flags byte (bit 0
// the sample's last block, bit 1 that it repeats from its loop start, bit 2 that the loop starts here), then 28 four-bit samples, the low
// nibble first. A shift past 12 acts as 9, as the hardware's does. A sample with no last block runs to the end of the bank.
Decoded DecodeAdpcm(View bytes) {
    static constexpr std::array<std::array<int, 2>, 5> kFilters = {{{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}}};
    Decoded decoded;
    int     previous = 0;
    int     before_that = 0;
    for (std::size_t block = 0; block + 16 <= bytes.size(); block += 16) {
        const unsigned header = bytes[block];
        const unsigned flags = bytes[block + 1];
        const int      shift = (header & 15) > 12 ? 9 : static_cast<int>(header & 15);
        const auto    &filter = kFilters[std::min(header >> 4, 4u)];
        if (flags & 4) {
            decoded.loop_start = decoded.pcm.size();
        }
        for (int i = 0; i < 28; i++) {
            const unsigned nibble = (bytes[block + 2 + i / 2] >> ((i & 1) * 4)) & 15;
            // The nibble sits in the top of a 16-bit word, so its sign comes with it, before the shift scales it down.
            const int scaled = static_cast<std::int16_t>(nibble << 12) >> shift;
            const int sample = scaled + ((previous * filter[0] + before_that * filter[1] + 32) >> 6);
            before_that = previous;
            previous = std::clamp(sample, -32768, 32767);
            decoded.pcm.push_back(static_cast<std::int16_t>(previous));
        }
        if (flags & 1) {
            decoded.loops = (flags & 2) != 0;
            break;
        }
    }
    if (decoded.pcm.empty()) {
        Fail("a bank's sample is empty or cut short");
    }
    return decoded;
}

Bytes Wav(const std::vector<std::int16_t> &pcm, std::uint32_t rate) {
    if (rate == 0) {
        Fail("a bank's sample has no sample rate");
    }
    if (pcm.size() * 2 > 0xFFFFFFFFull - 36) {
        Fail("a bank's sample is too long for a WAV");
    }
    const auto data_size = static_cast<std::uint32_t>(pcm.size() * 2);
    Bytes      wav(44 + data_size);
    const auto put_text = [&](std::size_t at, std::string_view text) { std::ranges::copy(text, wav.begin() + static_cast<std::ptrdiff_t>(at)); };
    const auto put_half = [&](std::size_t at, std::uint16_t value) {
        wav[at] = static_cast<unsigned char>(value);
        wav[at + 1] = static_cast<unsigned char>(value >> 8);
    };
    put_text(0, "RIFF");
    PutWord(wav, 4, 36 + data_size);
    put_text(8, "WAVEfmt ");
    PutWord(wav, 16, 16);       // the format block's size
    put_half(20, 1);            // integer PCM
    put_half(22, 1);            // mono
    PutWord(wav, 24, rate);
    PutWord(wav, 28, rate * 2); // bytes a second
    put_half(32, 2);            // bytes a frame
    put_half(34, 16);           // bits a sample
    put_text(36, "data");
    PutWord(wav, 40, data_size);
    for (std::size_t i = 0; i < pcm.size(); i++) {
        put_half(44 + i * 2, static_cast<std::uint16_t>(pcm[i]));
    }
    return wav;
}

// ---- Banks ----

// A program: what a MIDI program number plays. 36 bytes or more: where its splits start (from the program) at 0, how many at 4, each one's
// size at 5 (20 at the least), then its volume, pan, transpose and detune.
Json ReadProgram(View program) {
    if (program.empty()) {
        return Json{{"present", false}};
    }
    if (program.size() < 36) {
        Fail("a bank's program is cut short");
    }
    const std::size_t splits_start = Word(program, 0);
    const std::size_t split_size = std::max<std::size_t>(program[5], 20);
    Json              splits = Json::array();
    for (std::size_t i = 0; i < program[4]; i++) {
        // A split: the sample set a range of keys plays.
        const std::size_t at = splits_start + i * split_size;
        if (at > program.size() || program.size() - at < 20) {
            Fail("a bank's program split is cut short");
        }
        const View split = program.subspan(at, 20);
        splits.push_back(Json{
            {"sample_set", Half(split, 0)  },
            {"key_low",    split[2]        },
            {"key_high",   split[4]        },
            {"bend_low",   Half(split, 6)  },
            {"bend_high",  Half(split, 8)  },
            {"volume",     split[16]       },
            {"pan",        split[17]       },
            {"transpose",  Signed(split, 18)},
            {"detune",     Signed(split, 19)},
        });
    }
    return Json{
        {"present",   true               },
        {"volume",    program[6]         },
        {"pan",       program[7]         },
        {"transpose", Signed(program, 8) },
        {"detune",    Signed(program, 9) },
        {"splits",    std::move(splits)  },
    };
}

// A sample set: the samples a split chooses between by velocity. Its curve and velocity range, how many samples at 3, then their numbers.
Json ReadSampleSet(View set) {
    if (set.empty()) {
        return Json{
            {"vel_curve", 0          },
            {"vel_low",   0          },
            {"vel_high",  0          },
            {"samples",   Json::array()},
        };
    }
    if (set.size() < 4) {
        Fail("a bank's sample set is cut short");
    }
    Json samples = Json::array();
    for (std::size_t i = 0; i < set[3]; i++) {
        samples.push_back(Half(set, 4 + i * 2));
    }
    return Json{
        {"vel_curve", set[0]            },
        {"vel_low",   set[1]            },
        {"vel_high",  set[2]            },
        {"samples",   std::move(samples)},
    };
}

// A sample: one recording (a VAG) with how it's played, its note, envelope and the SPU2 voice's attributes.
Json ReadSample(View sample) {
    if (sample.empty()) {
        return Json{{"vag", -1}};
    }
    if (sample.size() < 42) {
        Fail("a bank's sample is cut short");
    }
    return Json{
        {"vag",       Half(sample, 0)   },
        {"vel_low",   sample[2]         },
        {"vel_high",  sample[4]         },
        {"base_note", sample[11]        },
        {"detune",    Signed(sample, 12)},
        {"pan",       sample[13]        },
        {"volume",    sample[16]        },
        {"adsr1",     Half(sample, 18)  },
        {"adsr2",     Half(sample, 20)  },
        {"spu_attr",  sample[41]        },
    };
}

// ---- Sequences ----

// A MIDI variable-length number: seven bits a byte, the top bit saying another follows, four bytes at most.
std::uint32_t VariableLength(View bytes, std::size_t &at) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; i++) {
        if (at >= bytes.size()) {
            Fail("a sequence's number is cut short");
        }
        const unsigned char byte = bytes[at++];
        value = value << 7 | (byte & 127);
        if ((byte & 128) == 0) {
            break;
        }
    }
    return value;
}

Json PayloadOf(View bytes) {
    Json payload = Json::array();
    for (const unsigned char byte : bytes) {
        payload.push_back(byte);
    }
    return payload;
}

// A song's events, in Sony's MIDI: as a standard MIDI track, with running status, but a channel event's last data byte with its top bit set
// means the next event comes with no delta time. Program change, channel pressure and (unlike standard MIDI) note off carry one data byte.
// A data byte with no running status to give it meaning is skipped.
Json ReadEvents(View bytes) {
    Json          events = Json::array();
    std::size_t   at = 0;
    unsigned char running = 0;
    bool          no_delta = false;
    while (at < bytes.size()) {
        const std::uint32_t delta = no_delta ? 0 : VariableLength(bytes, at);
        no_delta = false;
        if (at >= bytes.size()) {
            Fail("a sequence's event is cut short");
        }
        unsigned char status = bytes[at];
        if (status & 128) {
            at++;
        } else if (running != 0) {
            status = running;
        } else {
            at++;
            continue;
        }
        if (status == 0xFF || status == 0xF0 || status == 0xF7) {
            unsigned char meta = 0;
            if (status == 0xFF) {
                meta = Byte(bytes, at++);
            }
            const std::size_t size = VariableLength(bytes, at);
            if (size > bytes.size() - at) {
                Fail("a sequence's {} event is cut short", status == 0xFF ? "meta" : "system exclusive");
            }
            const bool end = status == 0xFF && meta == 0x2F;
            events.push_back(Json{
                {"delta",   delta                                         },
                {"kind",    end ? "end" : status == 0xFF ? "meta" : "sysex"},
                {"meta",    meta                                          },
                {"payload", PayloadOf(bytes.subspan(at, size))            },
            });
            at += size;
            if (end) {
                break;
            }
            continue;
        }
        if (status >= 0xF0) {
            // The other system messages: their data is stepped over and not kept.
            const std::size_t size = status == 0xF2 ? 2 : status == 0xF1 || status == 0xF3 ? 1 : 0;
            if (size > bytes.size() - at) {
                Fail("a sequence's system event is cut short");
            }
            at += size;
            events.push_back(Json{
                {"delta",   delta        },
                {"kind",    "sysex"      },
                {"payload", Json::array()},
            });
            continue;
        }
        running = status;
        const unsigned    type = status & 0xF0;
        const std::size_t size = type == 0x80 || type == 0xC0 || type == 0xD0 ? 1 : 2;
        if (size > bytes.size() - at) {
            Fail("a sequence's channel event is cut short");
        }
        const View data = bytes.subspan(at, size);
        no_delta = (data[size - 1] & 128) != 0;
        at += size;
        events.push_back(Json{
            {"delta",  delta                                                    },
            {"kind",   "channel"                                                },
            {"status", status                                                   },
            {"data",   Json::array({data[0] & 127, size == 2 ? data[1] & 127 : 0})},
        });
    }
    return events;
}

// A song in the Midi chunk: where its events start (from the song, 6 at the least) at 0, then its ticks a beat at 4. A song runs to where the
// next one starts, in whatever order they're stored.
Json ReadSong(View midi, View song) {
    if (song.empty()) {
        return Json{
            {"division", 480          },
            {"events",   Json::array()},
        };
    }
    const std::size_t start = midi.size() - song.size();
    std::size_t       end = midi.size();
    for (std::size_t i = 0; i <= Word(midi, 12); i++) {
        const std::size_t other = Word(midi, 16 + i * 4);
        if (other > start) {
            end = std::min(end, other);
        }
    }
    song = midi.subspan(start, end - start);
    const std::size_t   events_start = std::max<std::size_t>(Word(song, 0), 6);
    const std::uint16_t division = Half(song, 4);
    if (events_start > song.size()) {
        Fail("a sequence's song starts its events past its end");
    }
    return Json{
        {"division", division == 0 || division >= 0x8000 ? 480 : division},
        {"events",   ReadEvents(song.subspan(events_start))               },
    };
}

} // namespace

void PublishFile(const fs::path &path, std::span<const unsigned char> bytes) {
    fs::path partial = path;
    partial += ".part";
    WriteWhole(partial, bytes);
    std::error_code moved;
    fs::rename(partial, path, moved);
    if (moved) {
        Fail("can't put {} in place: {}", Text(path), moved.message());
    }
}

std::string PublishBank(const fs::path &data, std::string_view key, View hd, View bd) {
    const Place place = PlaceFor(key);

    Json programs = Json::array();
    for (const View program : Entries(Chunk(hd, "Prog"))) {
        programs.push_back(ReadProgram(program));
    }
    // A bank may go without sample sets, and one whose Sset chunk doesn't fit is read as having none.
    Json sample_sets = Json::array();
    if (const std::optional<View> sets = FindChunk(hd, "Sset")) {
        for (const View set : Entries(*sets)) {
            sample_sets.push_back(ReadSampleSet(set));
        }
    }
    Json samples = Json::array();
    for (const View sample : Entries(Chunk(hd, "Smpl"))) {
        samples.push_back(ReadSample(sample));
    }

    // A VAG: where its ADPCM starts in the BD at 0, its sample rate at 4, its attributes at 6.
    Json              vags = Json::array();
    const std::vector vag_entries = Entries(Chunk(hd, "Vagi"));
    for (std::size_t i = 0; i < vag_entries.size(); i++) {
        const View vag = vag_entries[i];
        if (vag.empty()) {
            vags.push_back(nullptr);
            continue;
        }
        if (vag.size() < 7) {
            Fail("a bank's VAG entry is cut short");
        }
        const std::size_t offset = Word(vag, 0);
        if (offset > bd.size()) {
            Fail("a bank's sample starts past the end of its BD");
        }
        const Decoded     decoded = DecodeAdpcm(bd.subspan(offset));
        const std::string wav = std::format("{}/samples/{}.wav", place.folder, i);
        PublishFile(data / wav, Wav(decoded.pcm, Half(vag, 4)));
        vags.push_back(Json{
            {"wav",        wav               },
            {"attr",       vag[6]            },
            {"loop_start", decoded.loop_start},
            {"loop_end",   decoded.pcm.size()},
            {"loops",      decoded.loops     },
        });
    }

    const std::string document = place.folder + "/bank.json";
    PublishJson(data, document,
                Json{
                    {"schema_version", 1                     },
                    {"kind",           "bank"                },
                    {"programs",       std::move(programs)   },
                    {"sample_sets",    std::move(sample_sets)},
                    {"samples",        std::move(samples)    },
                    {"vags",           std::move(vags)       },
    });
    return document;
}

std::string PublishSequence(const fs::path &data, std::string_view key, View sq) {
    const Place place = PlaceFor(key);
    const View  midi = Chunk(sq, "Midi");
    Json        songs = Json::array();
    for (const View song : Entries(midi)) {
        songs.push_back(ReadSong(midi, song));
    }
    // Kazarov's converter put a ".mid" member's documents under effects/; the game's packs only ever list .sq sequences.
    const std::string document = std::format("{}/sequences/{}.json", place.folder, place.stem);
    PublishJson(data, document,
                Json{
                    {"schema_version", 1               },
                    {"kind",           "sequence"      },
                    {"songs",          std::move(songs)},
    });
    return document;
}

} // namespace noktus::convert
