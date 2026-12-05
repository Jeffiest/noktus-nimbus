#include "raw.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <exception>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_set>

#include <nlohmann/json.hpp>

#include "containers.hpp"
#include "index.hpp"
#include "model_handles.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

// ---- Whole files ----

Bytes ReadWhole(const fs::path &path) {
    std::error_code error;
    const auto      size = fs::file_size(path, error);
    if (error) {
        Fail("can't read {}: {}", Text(path), error.message());
    }
    Reader reader(path);
    Bytes  bytes(size);
    reader.Read(0, bytes.data(), bytes.size());
    return bytes;
}

// Tried a few times: on Windows an antivirus or the search indexer may hold a file just written for a moment, and a setup writes tens of
// thousands of them.
void WriteWhole(const fs::path &path, std::span<const unsigned char> bytes) {
    constexpr int kTries = 4;
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    for (int attempt = 1;; attempt++) {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        stream.close();
        if (stream) {
            return;
        }
        if (attempt == kTries) {
            Fail("can't write {}", Text(path));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25 << attempt));
    }
}

bool SameSize(const fs::path &path, std::uint64_t size) {
    std::error_code error;
    return fs::is_regular_file(path, error) && fs::file_size(path, error) == size && !error;
}

namespace {

// ---- Copying the files ----

constexpr std::size_t   kChunk = 4 << 20;
constexpr auto          kReportEvery = std::chrono::milliseconds(100);

struct Copying {
    const Disc                     &disc;
    const fs::path                 &data;
    std::vector<const Entry *>      order; // largest first, so the big ones don't finish last on one thread
    std::atomic<std::size_t>        next = 0;
    std::atomic<std::uint64_t>      bytes = 0;
    std::atomic<std::size_t>        files = 0;
    std::atomic<std::size_t>        written = 0;
    std::atomic<std::size_t>        kept = 0;
    std::atomic<bool>               stop = false;
    std::mutex                      failure_lock;
    std::exception_ptr              failure;

    void Work() {
        try {
            Reader reader(disc.data.file);
            Bytes  chunk(kChunk);
            for (std::size_t i; !stop && (i = next.fetch_add(1)) < order.size();) {
                const Entry   &entry = *order[i];
                const fs::path target = data / fs::path(entry.path);
                if (SameSize(target, entry.size)) {
                    kept++;
                    bytes += entry.size;
                    files++;
                    continue;
                }
                std::error_code made;
                fs::create_directories(target.parent_path(), made);
                std::ofstream stream(target, std::ios::binary | std::ios::trunc);
                if (!stream) {
                    Fail("can't write {}", Text(target));
                }
                std::uint64_t at = disc.data.offset + std::uint64_t(entry.sector) * kSector;
                for (std::uint64_t left = entry.size; left > 0 && !stop;) {
                    const std::size_t step = static_cast<std::size_t>(std::min<std::uint64_t>(left, chunk.size()));
                    reader.Read(at, chunk.data(), step);
                    stream.write(reinterpret_cast<const char *>(chunk.data()), static_cast<std::streamsize>(step));
                    if (!stream) { // a full disc, say: no use reading the rest
                        Fail("can't write {}", Text(target));
                    }
                    at += step;
                    left -= step;
                    bytes += step;
                }
                stream.close();
                if (!stream) {
                    Fail("can't write {}", Text(target));
                }
                if (stop) {
                    // Cut short: removed, so the next run doesn't keep it for a whole file of the wrong bytes.
                    std::error_code ignored;
                    fs::remove(target, ignored);
                    break;
                }
                written++;
                files++;
            }
        } catch (...) {
            std::lock_guard lock(failure_lock);
            if (!failure) {
                failure = std::current_exception();
            }
            stop = true;
        }
    }
};

// ---- Fixes ----

// The HUD copies weapon icons by palette position from whichever weapon-icon sheet is loaded last: one in a dungeon-entry pack, or a menu's.
// Every sheet of a language therefore has to share the HUD sheet's (itempack's) palette, as the American ones do. On the PAL disc only some
// do, and the HUD's icon comes out in the wrong colours after a menu has loaded its sheet. A sheet in another palette is replaced by the
// dungeon-entry sheet: the same icons, in itempack's palette.
void FixIconSheets(const fs::path &data, const std::vector<Entry> &entries) {
    constexpr int              kSamePalette = 250; // of 256 colours: a sheet in another palette shares only a handful
    constexpr std::string_view kMenus = "commenu/";
    constexpr std::string_view kHud = "/itempack.img";
    const auto                 shared = [](const std::vector<std::uint32_t> &a, const std::vector<std::uint32_t> &b) {
        int same = 0;
        for (std::size_t i = 0; i < a.size() && i < b.size(); i++) {
            same += a[i] == b[i];
        }
        return same;
    };
    for (const Entry &hud_entry : entries) {
        if (!hud_entry.path.starts_with(kMenus) || !hud_entry.path.ends_with(kHud)) {
            continue;
        }
        const std::string language = hud_entry.path.substr(kMenus.size(), hud_entry.path.size() - kMenus.size() - kHud.size());
        if (language.empty() || language.find('/') != std::string::npos) {
            continue;
        }
        const Bytes   hud_bank = ReadWhole(data / hud_entry.path);
        const Picture hud = FindPicture(hud_bank, "itempack");
        if (hud.size == 0) {
            continue;
        }
        const auto hud_palette = PaletteColours(std::span(hud_bank).subspan(hud.offset, hud.size));

        // The language's first dungeon-entry sheet in the HUD's palette.
        Bytes             good;
        const std::string entry_packs = std::format("commenu/{}/dunenter/", language);
        for (const Entry &pack : entries) {
            if (!good.empty()) {
                break;
            }
            if (!pack.path.starts_with(entry_packs) || !pack.path.ends_with(".pak")) {
                continue;
            }
            for (const Member &member : ReadPack(ReadWhole(data / pack.path))) {
                const Picture icons = FindPicture(member.bytes, "wepicon");
                if (icons.size != 0 && shared(PaletteColours(std::span(member.bytes).subspan(icons.offset, icons.size)), hud_palette) >= kSamePalette) {
                    good.assign(member.bytes.begin() + static_cast<std::ptrdiff_t>(icons.offset),
                                member.bytes.begin() + static_cast<std::ptrdiff_t>(icons.offset + icons.size));
                    break;
                }
            }
        }
        if (good.empty()) {
            continue;
        }
        const auto mend = [&](Bytes &bank) {
            const Picture icons = FindPicture(bank, "wepicon");
            if (icons.size != good.size() || shared(PaletteColours(std::span(bank).subspan(icons.offset, icons.size)), hud_palette) >= kSamePalette) {
                return false;
            }
            std::ranges::copy(good, bank.begin() + static_cast<std::ptrdiff_t>(icons.offset));
            return true;
        };
        // Every bank and pack of the language's menus, but the leftovers the game never names (those starting "_").
        const std::string folder = std::format("commenu/{}/", language);
        for (const Entry &file : entries) {
            const std::string_view path = file.path;
            const std::string_view name = path.substr(path.rfind('/') + 1);
            const bool             bank = path.ends_with(".img");
            if (!path.starts_with(folder) || name.starts_with('_') || !(bank || path.ends_with(".pak") || path.ends_with(".pac"))) {
                continue;
            }
            Bytes bytes = ReadWhole(data / file.path);
            if (bank) {
                if (mend(bytes)) {
                    WriteWhole(data / "normalized" / file.path, bytes);
                }
                continue;
            }
            std::vector<Member> members;
            try {
                members = ReadPack(bytes);
            } catch (const Failure &) {
                continue; // a .pac that isn't a pack
            }
            bool changed = false;
            for (Member &member : members) {
                changed |= mend(member.bytes);
            }
            if (changed) {
                WriteWhole(data / "normalized" / file.path, WritePack(members));
            }
        }
    }
}

constexpr std::string_view kNtscSystemPack = "gedit/system/esys.pak";
constexpr std::string_view kPalSharedSystemPack = "gedit/system/esys_cmn.pak";

// PAL split the town's system pack. esys_cmn.pak holds what every language shares, with sys_cmn.img the three of NTSC's system.img pictures
// PAL kept; sys_N.img holds a language's pause and day pictures, which NTSC keeps in esys_N.pak as pause.img and whatsday.img. NTSC's gaiji,
// fuki256 and syst04 are the message window's, and PAL dropped them here. From NTSC 1.02 these come out as PAL's exactly.
void SplitSystemPacks(const fs::path &data, const std::unordered_set<std::string> &on_disc) {
    const auto picture = [](const std::vector<Member> &members, std::string_view bank, std::string_view name, std::string_view pack) {
        for (const Member &member : members) {
            if (SameFolded(member.name, bank)) {
                if (const Picture found = FindPicture(member.bytes, name); found.size != 0) {
                    return Bytes(member.bytes.begin() + static_cast<std::ptrdiff_t>(found.offset),
                                 member.bytes.begin() + static_cast<std::ptrdiff_t>(found.offset + found.size));
                }
                break;
            }
        }
        Fail("{} has no {} picture in {}", pack, name, bank);
    };
    const auto write = [&](const std::string &path, const Bytes &bytes) {
        const fs::path target = data / path;
        std::error_code error;
        if (on_disc.contains(path) || (fs::is_regular_file(target, error) && ReadWhole(target) == bytes)) {
            return;
        }
        WriteWhole(target, bytes);
    };
    for (int language = 0; language <= 6; language++) {
        const std::string pack = language == 0 ? std::string(kNtscSystemPack) : std::format("gedit/system/esys_{}.pak", language);
        std::error_code   error;
        if (!fs::is_regular_file(data / pack, error)) {
            continue;
        }
        const std::vector<Member> members = ReadPack(ReadWhole(data / pack));
        write(language == 0 ? std::string("gedit/system/sys.img") : std::format("gedit/system/sys_{}.img", language),
              WriteBank({{"pause", picture(members, "pause.img", "pause", pack)}, {"whatsday", picture(members, "whatsday.img", "whatsday", pack)}}));
        if (language != 0) {
            continue;
        }
        std::vector<Member> shared;
        for (const Member &member : members) {
            const bool moved = std::ranges::any_of(std::array<std::string_view, 6>{"gaiji.img", "syst04.img", "fuki256.img", "system.img", "pause.img", "whatsday.img"},
                                                   [&](std::string_view name) { return SameFolded(member.name, name); });
            if (!moved) {
                shared.push_back(member);
            }
        }
        shared.push_back({"sys_cmn.img", WriteBank({{"syst08", picture(members, "system.img", "syst08", pack)},
                                                    {"pnplate", picture(members, "system.img", "pnplate", pack)},
                                                    {"dayclock", picture(members, "system.img", "dayclock", pack)}})});
        write(std::string(kPalSharedSystemPack), WritePack(shared));
    }
}

// PAL moved the weapon status sheet out of the battle menu's btlmenu.img into a btlmenu2.img of its own, and its menu loads both: so on NTSC
// the sheet leaves btlmenu.img as it goes into btlmenu2.img, or, entered twice, it runs the menu's textures past their room in VRAM.
bool SplitBattleMenu(std::vector<Member> &members, const std::string &path) {
    const auto named = [&](std::string_view name) {
        return std::ranges::find_if(members, [&](const Member &member) { return SameFolded(member.name, name); });
    };
    if (named("btlmenu2.img") != members.end() || named("btlmenu.img") == members.end()) {
        return false;
    }
    const Bytes bank = named("btlmenu.img")->bytes;
    if (bank.size() < 16 || std::memcmp(bank.data(), "IM2", 3) != 0 || 16 + std::uint64_t(Word(bank, 4)) * 48 > bank.size()) {
        Fail("{}'s battle menu bank isn't one", path);
    }
    const std::uint32_t count = Word(bank, 4);
    // Each picture runs from its start to the next one's, the last to the bank's end.
    const auto pick = [&](bool status) {
        std::vector<std::uint32_t> chosen;
        for (std::uint32_t i = 0; i < count; i++) {
            if ((std::memcmp(bank.data() + 16 + i * 48, "wepstatus", 10) == 0) == status) {
                chosen.push_back(i);
            }
        }
        Bytes made(16 + chosen.size() * 48);
        std::memcpy(made.data(), bank.data(), 16);
        PutWord(made, 4, static_cast<std::uint32_t>(chosen.size()));
        for (std::size_t n = 0; n < chosen.size(); n++) {
            const std::size_t entry = 16 + chosen[n] * 48;
            const std::size_t start = Word(bank, entry + 32);
            const std::size_t end = chosen[n] + 1 < count ? Word(bank, entry + 48 + 32) : bank.size();
            if (start < 16 + count * 48 || end > bank.size() || end <= start) {
                Fail("{}'s battle menu bank has a picture outside it", path);
            }
            std::memcpy(made.data() + 16 + n * 48, bank.data() + entry, 48);
            PutWord(made, 16 + n * 48 + 32, static_cast<std::uint32_t>(made.size()));
            made.insert(made.end(), bank.begin() + static_cast<std::ptrdiff_t>(start), bank.begin() + static_cast<std::ptrdiff_t>(end));
        }
        return std::pair(chosen.size(), std::move(made));
    };
    auto [statuses, sheet] = pick(true);
    if (statuses != 1) {
        return false;
    }
    named("btlmenu.img")->bytes = pick(false).second;
    members.push_back({"btlmenu2.img", std::move(sheet)});
    return true;
}

// NTSC discs lack files PAL's code names per language: copies under those names, packs given members under PAL's names, the system packs
// split as PAL's are, and the dungeon's messages taken out of its event scripts.
void FixNtsc(const fs::path &data, const std::vector<Entry> &entries, const std::unordered_set<std::string> &on_disc) {
    const auto copy = [&](const std::string &name, const std::string &source) {
        const fs::path target = data / name;
        const fs::path original = data / source;
        std::error_code error;
        if (on_disc.contains(name) || !fs::is_regular_file(original, error) || SameSize(target, fs::file_size(original, error))) {
            return;
        }
        fs::create_directories(target.parent_path(), error);
        fs::copy_file(original, target, fs::copy_options::overwrite_existing, error);
        if (error) {
            Fail("can't copy {} to {}: {}", source, name, error.message());
        }
    };
    for (int language = 1; language <= 6; language++) {
        copy(std::format("meswin/mes_tex_{}.pak", language), "meswin/mes_tex.pak");
        copy(std::format("dun/pack/teximg2_{}.pac", language), "dun/pack/teximg2.pac");
    }
    for (const char *language : {"jp", "us_e", "fr", "gr", "it", "sp"}) {
        for (int map = 0; map <= 6; map++) {
            copy(std::format("dun/img/{}/dname0{}.img", language, map), std::format("dun/img/us/dname0{}.img", map));
        }
    }
    copy("gedit/system/editsys_2.mes", "gedit/system/editsys.bin");
    copy("meswin/system_2.mes", "meswin/systeme.bin");
    copy("meswin/system14_2.mes", "meswin/system14_1.mes");
    copy("opdat/optext_2.mes", "opdat/usa/fconv.bin");
    copy("opdat/optext_6.mes", "opdat/usa/fconv.bin");
    copy("titledat/title_eu.pak", "titledat/title.pak");
    for (const char language : {'e', 'f', 'g', 'i', 's'}) {
        copy(std::format("titledat/title_{}.pak", language), "titledat/title.pak");
    }
    SplitSystemPacks(data, on_disc);

    // The dungeons' messages are the tail of each event script, from where its header's sixth word says.
    for (int map = 1; map <= 7; map++) {
        const fs::path  script = data / std::format("dun/script/d{:02}/event.stb", map);
        std::error_code error;
        if (!fs::is_regular_file(script, error)) {
            continue;
        }
        const Bytes bytes = ReadWhole(script);
        if (bytes.size() < 24 || Word(bytes, 20) >= bytes.size()) {
            Fail("{} isn't an event script", Text(script));
        }
        for (int language = 1; language <= 6; language++) {
            const std::string name = std::format("dun/script/d{:02}/d{:02}_{}.mes", map, map, language);
            if (!on_disc.contains(name)) {
                WriteWhole(data / name, std::span(bytes).subspan(Word(bytes, 20)));
            }
        }
    }

    for (const Entry &entry : entries) {
        const bool rooms = entry.path.starts_with("rmdat/rmdat") && entry.path.ends_with(".pak");
        const bool pause = entry.path == "opdat/dungeon/dungeon.pim" || entry.path == "opdat/norn/norn.pak" || entry.path == "opdat/norn2/norn2.pim" ||
                           entry.path == "opdat/toan/toan.pim";
        const bool battle = entry.path.find("/dungeon/dunmenu5.pak") != std::string::npos;
        if (!rooms && !pause && !battle) {
            continue;
        }
        std::vector<Member> members = ReadPack(ReadWhole(data / entry.path));
        bool                changed = false;
        for (const char language : {'f', 'g', 'i', 's'}) {
            changed |= AddCopy(members, std::format("{}{}.img", rooms ? "start_" : "pause_", language), rooms ? "start.img" : "pause_e.img");
        }
        if (battle) {
            changed |= SplitBattleMenu(members, entry.path);
        }
        if (changed) {
            WriteWhole(data / "normalized" / entry.path, WritePack(members));
        }
    }
}

// ---- Releases ----

struct Release {
    std::string        name;
    bool               pal = true;
    std::vector<int>   languages; // the game's language numbers
    bool               blank_floor_plates = false;
};

// Only the PAL release is supported (the owner, 2026-11-29): NTSC lacks assets PAL has, its other languages' and maybe more, and
// FixNtsc's copies are untested on a disc. An NTSC disc is refused before anything is copied; FixNtsc stays for when it's supported.
constexpr bool kNtscSupported = false;

// NTSC shipped American English alone: its other languages are unfinished drafts. PAL offers its five.
const std::vector<int> kNtscLanguages = {1};
const std::vector<int> kPalLanguages = {2, 3, 4, 5, 6};

// A release known by its index, which differs from release to release; else its family, by which system pack it has.
Release ReleaseOf(std::span<const unsigned char> index, const std::unordered_set<std::string> &on_disc) {
    struct Known {
        const char   *name;
        std::uint64_t size;
        std::uint64_t hash;
        bool          pal;
        bool          blank_floor_plates;
    };
    static constexpr std::array kKnown = {
        Known{"NTSC 1.02", 294080, 0x806bb1d43be8a8dcull, false, false},
        // The July 12, 2001 prototype left its own languages' floor plates blank.
        Known{"PAL prototype (July 12, 2001)", 312864, 0x5942a32563c2a8b1ull, true, true},
    };
    const std::uint64_t hash = Fnv1a(index);
    for (const Known &known : kKnown) {
        if (known.size == index.size() && known.hash == hash) {
            return {known.name, known.pal, known.pal ? kPalLanguages : kNtscLanguages, known.blank_floor_plates};
        }
    }
    const bool ntsc = on_disc.contains(std::string(kNtscSystemPack)) && !on_disc.contains(std::string(kPalSharedSystemPack));
    return ntsc ? Release{"unknown release, NTSC layout", false, kNtscLanguages}
                : Release{"unknown release, PAL layout", true, kPalLanguages};
}

// The dungeon HUD's floor plates (in itempack.img's itempack picture) carry the word for floor, the number drawn below it. The PAL
// prototype left its own languages' blank, so they take American English's, each texel the nearest colour in the sheet's own palette.
void FillFloorPlates(const fs::path &data) {
    struct Area {
        int x, y, width, height;
    };
    constexpr std::array kPlates = {Area{0x9A, 0x01, 0x66, 0x29}, Area{0xDA, 0x2B, 0x26, 0x29}};
    struct Sheet {
        Bytes       bank;
        std::size_t texels = 0;
        std::size_t palette = 0;
        int         width = 0;
    };
    // An 8-bit, 256-colour, 256 by 192 itempack picture, or none.
    const auto open = [&](const std::string &path, bool fixed_first) -> std::optional<Sheet> {
        std::error_code error;
        fs::path        file = data / "normalized" / path;
        if (!fixed_first || !fs::is_regular_file(file, error)) {
            file = data / path;
        }
        if (!fs::is_regular_file(file, error)) {
            return std::nullopt;
        }
        Sheet         sheet{ReadWhole(file)};
        const Picture picture = FindPicture(sheet.bank, "itempack");
        if (picture.size == 0) {
            return std::nullopt;
        }
        const std::size_t header = picture.offset + 16;
        if (sheet.bank[header + 0x13] != 5 || Half(sheet.bank, header + 0x14) != 256 || Half(sheet.bank, header + 0x16) != 192 ||
            Half(sheet.bank, header + 0x0E) != 256) {
            return std::nullopt;
        }
        sheet.width = 256;
        sheet.texels = header + Half(sheet.bank, header + 0x0C);
        sheet.palette = sheet.texels + Word(sheet.bank, header + 8);
        return sheet;
    };
    const std::optional<Sheet> american = open("commenu/a_usa/itempack.img", false);
    if (!american) {
        return;
    }
    for (const char *language : {"a_eng", "a_fre", "a_ger", "a_ita", "a_spa"}) {
        const std::string    path = std::format("commenu/{}/itempack.img", language);
        std::optional<Sheet> sheet = open(path, true);
        if (!sheet) {
            continue;
        }
        const unsigned char *palette = sheet->bank.data() + sheet->palette;
        for (const Area &plate : kPlates) {
            for (int y = plate.y; y < plate.y + plate.height; y++) {
                for (int x = plate.x; x < plate.x + plate.width; x++) {
                    const int            value = american->bank[american->texels + TexelAt(x, y, american->width)];
                    const unsigned char *colour = american->bank.data() + american->palette + PaletteSlot(value) * 4;
                    int                  best = -1;
                    int                  best_distance = 0;
                    for (int slot = 0; slot < 256; slot++) {
                        const unsigned char *candidate = palette + slot * 4;
                        if ((colour[3] == 0) != (candidate[3] == 0)) { // clear stays clear, and solid solid
                            continue;
                        }
                        const int distance = colour[3] == 0 ? 0
                                                            : std::abs(candidate[0] - colour[0]) + std::abs(candidate[1] - colour[1]) +
                                                                  std::abs(candidate[2] - colour[2]) + 2 * std::abs(candidate[3] - colour[3]);
                        if (best < 0 || distance < best_distance) {
                            best = slot;
                            best_distance = distance;
                        }
                    }
                    if (best >= 0) {
                        sheet->bank[sheet->texels + TexelAt(x, y, sheet->width)] = static_cast<unsigned char>(PaletteSlot(best));
                    }
                }
            }
        }
        const fs::path  target = data / "normalized" / path;
        std::error_code error;
        if (!fs::is_regular_file(target, error) || ReadWhole(target) != sheet->bank) {
            WriteWhole(target, sheet->bank);
        }
    }
}

void WriteLanguages(const fs::path &data, const Release &release) {
    std::string text = std::format("{{\"release\": \"{}\", \"languages\": [", release.name);
    for (std::size_t i = 0; i < release.languages.size(); i++) {
        text += std::format("{}{}", i == 0 ? "" : ", ", release.languages[i]);
    }
    text += "]}\n";
    WriteWhole(data / "languages.json", std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
}

std::unordered_set<std::string> PathsOf(const std::vector<Entry> &entries) {
    std::unordered_set<std::string> paths;
    for (const Entry &entry : entries) {
        paths.insert(entry.path);
    }
    return paths;
}

void RefuseUnsupported(const Release &release) {
    if (!release.pal && !kNtscSupported) {
        Fail("this disc is Dark Cloud's NTSC release ({}). Noktus Nimbus supports only the PAL release: NTSC lacks some of the assets the "
             "game needs, so it isn't set up",
             release.name);
    }
}

} // namespace

void CheckSupported(const Disc &disc) {
    const Bytes index = ReadExtent(disc.index);
    RefuseUnsupported(ReleaseOf(index, PathsOf(ReadIndex(index))));
}

RawSummary ExtractRaw(const Disc &disc, const fs::path &data, const Report &report, unsigned threads) {
    const Bytes                           index = ReadExtent(disc.index);
    const std::vector<Entry>              entries = ReadIndex(index);
    const std::unordered_set<std::string> on_disc = PathsOf(entries);
    const Release                         release = ReleaseOf(index, on_disc);
    RefuseUnsupported(release);
    for (const Entry &entry : entries) {
        const std::uint64_t end = std::uint64_t(entry.sector) * kSector + entry.size;
        if (end > disc.data.size) {
            Fail("DATA.DAT is cut short: {} reaches byte {}, and it holds {}", entry.name, end, disc.data.size);
        }
        if (entry.sectors < SectorsFor(entry.size)) {
            report.say(std::format("warning: {} is {} bytes, but the index gives it {} sectors", entry.name, entry.size, entry.sectors));
        }
    }
    std::vector<const Entry *> unreached;
    Copying                    copying{.disc = disc, .data = data, .order = Reachable(entries, &unreached)};
    for (const Entry *entry : unreached) {
        report.say(std::format("warning: {} is listed again at sector {}; the game only ever finds the first", entry->name, entry->sector));
    }
    RawSummary summary;
    summary.files = copying.order.size();
    for (const Entry *entry : copying.order) {
        summary.bytes += entry->size;
    }
    std::ranges::stable_sort(copying.order, [](const Entry *a, const Entry *b) { return a->size > b->size; });

    std::error_code made;
    fs::create_directories(data, made);
    if (made) {
        Fail("can't make {}: {}", Text(data), made.message());
    }
    // A finished setup's model files are handles (model_handles.hpp): taken away, the files its list names are copied again below, the
    // models there to convert once more. A handle may be the size of what it replaced, so the copy's size check alone wouldn't catch it.
    if (fs::exists(data / kModelHandlesName, made)) {
        const Bytes listed_bytes = ReadWhole(data / kModelHandlesName);
        const auto  listed = nlohmann::json::parse(listed_bytes.begin(), listed_bytes.end(), nullptr, false);
        if (listed.is_object() && listed.contains("files") && listed["files"].is_object()) {
            for (const auto &[name, file] : listed["files"].items()) {
                const fs::path place = fs::path(name).lexically_normal();
                if (!place.empty() && place.is_relative() && *place.begin() != "..") {
                    fs::remove(data / place, made);
                }
            }
        }
        fs::remove(data / kModelHandlesName, made);
    }
    const unsigned count = threads != 0 ? threads : std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    {
        std::vector<std::jthread> workers;
        try {
            for (unsigned i = 0; i < count; i++) {
                workers.emplace_back([&copying] { copying.Work(); });
            }
            // Progress from this thread, so the caller's callback never runs on a worker.
            while (copying.files < copying.order.size() && !copying.stop) {
                std::this_thread::sleep_for(kReportEvery);
                const RawProgress now{copying.bytes, summary.bytes, copying.files, copying.order.size()};
                if (!report.progress(now)) {
                    copying.stop = true;
                }
            }
        } catch (...) {
            copying.stop = true; // the workers are joined as this leaves: stopped first, rather than once the whole disc is copied
            throw;
        }
    }
    if (copying.failure) {
        std::rethrow_exception(copying.failure);
    }
    if (copying.files < copying.order.size()) {
        Fail("stopped while copying the disc's files");
    }
    // Every file there at its size, checked from the folder rather than trusted: on Windows an antivirus may take a fresh file away, and two
    // names the file system takes for one would leave one of them short.
    std::size_t missing = 0;
    for (const Entry *entry : copying.order) {
        if (!SameSize(data / fs::path(entry->path), entry->size)) {
            if (missing++ < 5) {
                report.say(std::format("missing or the wrong size: {}", entry->path));
            }
        }
    }
    if (missing != 0) {
        Fail("{} of the disc's files aren't in {} as they should be", missing, Text(data));
    }
    report.progress({summary.bytes, summary.bytes, summary.files, summary.files});
    summary.written = copying.written;
    summary.kept = copying.kept;

    WriteWhole(data / "data.hd2", index);
    FixIconSheets(data, entries);
    if (!release.pal) {
        FixNtsc(data, entries, on_disc);
    }
    summary.release = release.name;
    if (release.blank_floor_plates) {
        FillFloorPlates(data);
    }
    WriteLanguages(data, release);
    return summary;
}

} // namespace noktus::convert
