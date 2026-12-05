#include "model_records.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <set>

#include "model_handles.hpp"
#include "model_scripts.hpp"

namespace noktus::convert {

namespace {

bool Starts(View bytes, std::string_view magic) {
    return bytes.size() >= magic.size() && std::memcmp(bytes.data(), magic.data(), magic.size()) == 0;
}

constexpr std::string_view kScene("MDS\0", 4);
constexpr std::string_view kMesh("MDT\0", 4);

// `count` bytes at `at`, or a Failure if they aren't all there.
void Need(View bytes, std::size_t at, std::size_t count) {
    if (at > bytes.size() || count > bytes.size() - at) {
        Fail("a model record reaches past its {} bytes", bytes.size());
    }
}

std::optional<std::uint32_t> TryWord(View bytes, std::size_t at) {
    if (at > bytes.size() || bytes.size() - at < 4) {
        return std::nullopt;
    }
    return Word(bytes, at);
}

bool CharacterExtension(std::string_view extension) {
    while (extension.ends_with('_')) {
        extension.remove_suffix(1);
    }
    return extension.size() == 3 && LowerAscii(extension) == "chr";
}

// Whether every strip's corners index inside the streams, as every drawn mesh's do; read by the strip's own flags.
bool StripsFit(View b) {
    const auto c0 = TryWord(b, 12), c1 = TryWord(b, 20), c2 = TryWord(b, 44), c3 = TryWord(b, 28), face = TryWord(b, 40);
    if (!c0 || !c1 || !c2 || !c3 || !face) {
        return false;
    }
    const std::array<std::uint32_t, 4> counts = {*c0, *c1, *c2, *c3};
    const auto                         first = TryWord(b, std::size_t{*face} + 4);
    const auto                         strips = TryWord(b, std::size_t{*face} + 8);
    if (!first || !strips) {
        return false;
    }
    std::size_t at = std::size_t{*face} + *first;
    for (std::uint32_t s = 0; s < *strips; s++) {
        const auto kind = TryWord(b, at);
        const auto corners = TryWord(b, at + 4);
        if (!kind || !corners) {
            return false;
        }
        at += 12;
        if ((*kind & 7) > 5) {
            return false;
        }
        const std::array<bool, 4> enabled = {true, (*kind & 0x200) == 0, (*kind & 0x10) == 0, (*kind & 0x100) != 0};
        for (std::uint32_t c = 0; c < *corners; c++) {
            for (int stream = 0; stream < 4; stream++) {
                if (!enabled[stream]) {
                    continue;
                }
                const auto index = TryWord(b, at);
                if (!index || *index >= counts[stream]) {
                    return false;
                }
                at += 4;
            }
        }
    }
    const auto size = TryWord(b, 8);
    return size && at <= *size;
}

} // namespace

std::string LowerAscii(std::string_view text) {
    std::string out(text);
    for (char &c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::string RecordName(View bytes) {
    std::string out;
    for (const unsigned char byte : bytes) {
        if (byte == 0) {
            break;
        }
        if (byte >= 32 && byte < 127) {
            out += static_cast<char>(byte);
        } else {
            out += std::format("%{:02X}", byte);
        }
    }
    return out;
}

std::optional<std::vector<PackEntry>> ModelPack(View b) {
    // A compiled script's header can pass for a pack's first entry.
    if (IsCompiledScript(b)) {
        return std::nullopt;
    }
    std::vector<PackEntry> out;
    std::set<std::size_t>  seen;
    std::size_t            at = 0;
    while (seen.insert(at).second && out.size() < 16384) {
        if (at > b.size() || b.size() - at < 76) {
            return std::nullopt;
        }
        const View  header = b.subspan(at, 76);
        const void *zero = std::memchr(header.data(), 0, 64);
        if (zero == nullptr) {
            return std::nullopt;
        }
        const std::size_t end = static_cast<const unsigned char *>(zero) - header.data();
        if (end == 0) {
            if (out.empty()) {
                return std::nullopt;
            }
            return out;
        }
        for (std::size_t i = 0; i < end; i++) {
            if (header[i] < 32 || header[i] == '/' || header[i] == '\\') {
                return std::nullopt;
            }
        }
        const std::size_t offset = Word(header, 64);
        const std::size_t size = Word(header, 68);
        const std::size_t advance = Word(header, 72);
        if (offset < 76 || advance < 76 || at + offset + size > b.size()) {
            return std::nullopt;
        }
        out.push_back({RecordName(header.first(end)), at + offset, size});
        at += advance;
    }
    return std::nullopt;
}

std::optional<std::vector<std::array<std::uint32_t, 5>>> CollisionPolygons(View b) {
    const auto uvs = TryWord(b, 44);
    if (!uvs || *uvs != 0 || StripsFit(b)) {
        return std::nullopt;
    }
    const auto polygons = CollisionSet(b);
    const auto vertices = TryWord(b, 12);
    if (!polygons || std::ranges::any_of(*polygons, [&](const auto &p) { return p[0] >= *vertices || p[1] >= *vertices || p[2] >= *vertices; })) {
        return std::nullopt;
    }
    return polygons;
}

std::optional<std::vector<std::array<std::uint32_t, 5>>> CollisionSet(View b) {
    const auto vertices = TryWord(b, 12);
    const auto face = TryWord(b, 40);
    if (!vertices || !face) {
        return std::nullopt;
    }
    const std::size_t set = std::size_t{*face} + 16;
    const auto        count = TryWord(b, set + 4);
    const auto        size = TryWord(b, 8);
    if (!count || !size || set + 8 + std::size_t{*count} * 20 > *size) {
        return std::nullopt;
    }
    std::vector<std::array<std::uint32_t, 5>> polygons;
    // The count is the file's word; only what the bytes can hold is reserved.
    polygons.reserve(std::min<std::size_t>(*count, (b.size() > set + 8 ? b.size() - set - 8 : 0) / 20 + 1));
    for (std::size_t i = 0; i < *count; i++) {
        const std::size_t             at = set + 8 + i * 20;
        std::array<std::uint32_t, 5> polygon{};
        for (std::size_t k = 0; k < 5; k++) {
            polygon[k] = TryWord(b, at + k * 4).value_or(std::numeric_limits<std::uint32_t>::max());
        }

        polygons.push_back(polygon);
    }
    return polygons;
}

std::size_t MeshExtent(View b) {
    if (!Starts(b, kMesh)) {
        Fail("not an MDT");
    }
    Need(b, 0, 64);
    std::size_t end = 64;
    // A collision mesh's last header words say where its triangles' attributes are, not its materials; it spans what its header says.
    const bool collision = CollisionPolygons(b).has_value();
    if (collision) {
        end = Word(b, 8);
        Need(b, 0, end);
    }
    constexpr std::array<std::array<std::size_t, 3>, 6> kStreams = {{{12, 16, 16}, {20, 24, 16}, {28, 32, 16}, {36, 40, 1}, {44, 48, 16}, {52, 56, 96}}};
    for (const auto &[count_at, offset_at, stride] : kStreams) {
        if (collision && count_at == 52) {
            continue;
        }
        const std::size_t count = Word(b, count_at);
        const std::size_t at = Word(b, offset_at);
        if (count > 0) {
            Need(b, at, count * stride);
            end = std::max(end, at + count * stride);
        }
    }
    return end;
}

std::size_t SceneExtent(View b) {
    if (!Starts(b, kScene)) {
        Fail("not an MDS");
    }
    const std::size_t count = Word(b, 8);
    std::size_t       at = Word(b, 12);
    std::size_t       end = 16;
    if (count > 16384 || at < 16) {
        Fail("an MDS's frames are wrong");
    }
    std::set<std::size_t> measured; // frames may share a mesh, which is measured once
    for (std::size_t i = 0; i < count; i++) {
        Need(b, at, 112);
        const std::size_t size = Word(b, at + 4);
        if (size < 112) {
            Fail("an MDS frame is too short");
        }
        const std::size_t mesh = Word(b, at + 40);
        if (mesh > 0 && measured.insert(mesh).second) {
            if (mesh > b.size()) {
                Fail("an MDS's mesh is past its end");
            }
            end = std::max(end, mesh + MeshExtent(b.subspan(mesh)));
        }
        at += size;
        end = std::max(end, at);
    }
    Need(b, 0, end);
    return end;
}

namespace {

// Packs whose members overlap can name the same bytes many times over, nested. On the PAL disc a file has at most 165 resources and
// copies out at most 7.4 MB, 3 times its size (2026-11-28).
constexpr std::size_t kMostVisits = 65536;     // pack members and files looked into, in one file
constexpr std::size_t kMostCopied = 256u << 20; // bytes of resources copied out of one file

struct Budget {
    std::size_t visits = 0;
    std::size_t copied = 0;
};

void Keep(std::vector<Resource> &out, Budget &budget, std::string alias, View bytes) {
    budget.copied += bytes.size();
    if (budget.copied > kMostCopied) {
        Fail("{} holds more than {} bytes of models", alias, kMostCopied);
    }
    out.push_back({std::move(alias), Bytes(bytes.begin(), bytes.end())});
}

void Discover(View b, const std::string &alias, std::vector<Resource> &out, int depth, Budget &budget) {
    if (++budget.visits > kMostVisits) {
        Fail("{} nests more than {} members", alias, kMostVisits);
    }
    if (b.size() >= sizeof(kModelHandleMagic) && std::memcmp(b.data(), kModelHandleMagic, sizeof(kModelHandleMagic)) == 0) {
        Fail("{} is a finished setup's handle, not the disc's model: remove the data folder and set up again from the disc", alias);
    }
    if (depth > 16) {
        Fail("packs nested deeper than 16 at {}", alias);
    }
    if (const auto members = ModelPack(b)) {
        if (IsCharacter(alias)) {
            Keep(out, budget, alias, b);
        }
        // An empty member claims no name: the next of that name takes it.
        std::set<std::string> named;
        for (std::size_t i = 0; i < members->size(); i++) {
            const PackEntry &member = (*members)[i];
            if (member.size == 0) {
                continue;
            }
            const std::string child =
                named.insert(member.name).second ? alias + "/" + member.name : std::format("{}/{}#entry:{}", alias, member.name, i);
            Discover(b.subspan(member.start, member.size), child, out, depth + 1, budget);
        }
        return;
    }
    const std::string extension = LowerAscii(AliasExtension(alias));
    if (IsCharacter(alias) && !b.empty()) {
        Fail("a character isn't a pack: {}", alias);
    }
    static const std::set<std::string_view> kModelFiles = {"mds", "mdt", "mot", "wgt", "bbp", "cfg", "clo", "chr", "chr_", "img", "tm2", "stb", "ico"};
    if (kModelFiles.contains(extension)) {
        Keep(out, budget, alias, b);
        // A configuration may hold a model after its text.
        if (extension != "cfg" && extension != "clo") {
            return;
        }
    }
    for (std::size_t at = 0; at + 4 <= b.size();) {
        if (b[at] != 'M') {
            const void *next = std::memchr(b.data() + at + 1, 'M', b.size() - at - 1);
            at = next == nullptr ? b.size() : static_cast<const unsigned char *>(next) - b.data();
            continue;
        }
        const View                 candidate = b.subspan(at);
        std::optional<std::size_t> size;
        try {
            if (Starts(candidate, kScene)) {
                size = SceneExtent(candidate);
            } else if (Starts(candidate, kMesh)) {
                size = MeshExtent(candidate);
            }
        } catch (const Failure &) {
            size.reset();
        }
        if (size) {
            // Kept as far as its meshes' own size words reach (within the file), which the game reads to, past the extent its records
            // reach; the next model is still searched for after the extent.
            std::size_t declared = *size;
            const auto  word = [&](std::size_t offset) { return TryWord(candidate, offset); };
            if (Starts(candidate, kScene)) {
                const auto count = word(8);
                const auto first = word(12);
                for (std::size_t i = 0; count && first && i < *count && i < 4096; i++) {
                    const auto mdt = word(*first + i * 112 + 40);
                    const auto mdt_size = mdt && *mdt != 0 ? word(*mdt + 8) : std::nullopt;
                    if (mdt_size) {
                        declared = std::max<std::size_t>(declared, std::size_t{*mdt} + *mdt_size);
                    }
                }
            } else if (const auto mdt_size = word(8)) {
                declared = std::max<std::size_t>(declared, *mdt_size);
            }
            Keep(out, budget, std::format("{}#offset:{}", alias, at), candidate.first(std::min(declared, candidate.size())));
            at += *size;
        } else {
            at++;
        }
    }
}

} // namespace

void Discover(View bytes, const std::string &alias, std::vector<Resource> &out, int depth) {
    Budget budget;
    Discover(bytes, alias, out, depth, budget);
}

std::vector<float> Floats(View b, std::size_t at, std::size_t count) {
    Need(b, at, count * 4);
    std::vector<float> out(count);
    for (std::size_t i = 0; i < count; i++) {
        out[i] = std::bit_cast<float>(Word(b, at + i * 4));
        if (!std::isfinite(out[i])) {
            Fail("a model value isn't a number");
        }
    }
    return out;
}

std::vector<MotionChannel> ReadChannels(const Resource &resource) {
    const View                 b = resource.data;
    std::vector<MotionChannel> out;
    if (b.empty()) {
        return out;
    }
    std::size_t at = 0;
    for (;;) {
        Need(b, at, 32);
        const std::size_t   count = Word(b, at + 16);
        const std::uint32_t more = Word(b, at + 20);
        if (count > 10'000'000) {
            Fail("a motion with too many keys: {}", resource.alias);
        }
        Need(b, at + 32, count * 32);
        MotionChannel channel;
        channel.alias = resource.alias;
        channel.frame = static_cast<std::int32_t>(Word(b, at));
        channel.target = static_cast<std::int32_t>(Word(b, at + 4));
        channel.type = static_cast<std::int32_t>(Word(b, at + 8));
        channel.reserved = {Word(b, at + 12), Word(b, at + 24), Word(b, at + 28)};
        channel.keys.resize(count);
        for (std::size_t i = 0; i < count; i++) {
            const std::size_t p = at + 32 + i * 32;
            MotionKey        &key = channel.keys[i];
            key.frame = Word(b, p);
            key.reserved = {Word(b, p + 4), Word(b, p + 8), Word(b, p + 12)};
            std::array<std::uint32_t, 4> words{};
            bool                          numbers = true;
            for (int lane = 0; lane < 4; lane++) {
                words[lane] = Word(b, p + 16 + lane * 4);
                const float value = std::bit_cast<float>(words[lane]);
                numbers = numbers && std::isfinite(value);
                // Lanes a channel doesn't read can hold leftover bits that aren't numbers: the key keeps its words and reads 0 there.
                key.value[lane] = std::isfinite(value) ? value : 0.0f;
            }
            if (!numbers) {
                key.words = words;
            }
        }
        out.push_back(std::move(channel));
        at += 32 + count * 32;
        if (more == 0) {
            break;
        }
        if (out.size() > 100000) {
            Fail("a motion with too many channels: {}", resource.alias);
        }
    }
    for (std::size_t i = at; i < b.size(); i++) {
        if (b[i] != 0) {
            Fail("a motion with bytes after its last channel: {}", resource.alias);
        }
    }
    return out;
}

std::vector<Matrix> ReadBindPose(const Resource &resource) {
    if (resource.data.size() % 64 != 0) {
        Fail("not a bind pose: {}", resource.alias);
    }
    std::vector<Matrix> out(resource.data.size() / 64);
    for (std::size_t i = 0; i < out.size(); i++) {
        const std::vector<float> values = Floats(resource.data, i * 64, 16);
        std::copy(values.begin(), values.end(), out[i].begin());
    }
    return out;
}

std::vector<std::array<std::uint32_t, 2>> PaddingWords(View b, std::size_t size, const std::vector<std::pair<std::size_t, std::size_t>> &covered) {
    std::vector<std::array<std::uint32_t, 2>> words;
    const std::size_t                         end = std::min(size, b.size()) / 4 * 4;
    for (std::size_t at = 0; at < end; at += 4) {
        bool inside = false;
        for (const auto &[start, stop] : covered) {
            if (at + 4 > start && at < stop) {
                inside = true;
                break;
            }
        }
        if (inside) {
            continue;
        }
        if (const std::uint32_t word = Word(b, at); word != 0) {
            words.push_back({static_cast<std::uint32_t>(at), word});
        }
    }
    return words;
}

std::vector<std::uint32_t> HeaderWords(View b, std::size_t face) {
    std::vector<std::uint32_t> words;
    for (std::size_t k = 0; k < 16; k++) {
        words.push_back(Word(b, k * 4));
    }
    for (std::size_t k = 0; k < 4; k++) {
        words.push_back(Word(b, face + k * 4));
    }
    return words;
}

std::optional<std::string> ModelKey(View mds) {
    std::size_t extent = 0;
    try {
        extent = SceneExtent(mds);
    } catch (const Failure &) {
        return std::nullopt;
    }
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const unsigned char byte : mds.first(extent)) {
        hash = (hash ^ byte) * 0x100000001b3ull;
    }
    return std::format("{:016x}-{}", hash, extent);
}

std::optional<std::string> MeshKey(View mdt) {
    if (mdt.size() < 12) {
        return std::nullopt;
    }
    // Within its size word, the bytes its header reaches: a scene's last MDT may say it runs past the scene's own bytes, where the game,
    // holding the whole file, would read further than the converter can.
    std::size_t extent = 0;
    try {
        extent = MeshExtent(mdt.first(std::min<std::size_t>(Word(mdt, 8), mdt.size())));
    } catch (const Failure &) {
        return std::nullopt;
    }
    // FNV-1a, 64 bits: across the disc's tens of thousands of meshes a collision of both hash and length is out of reach.
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const unsigned char byte : mdt.first(extent)) {
        hash = (hash ^ byte) * 0x100000001b3ull;
    }
    return std::format("{:016x}-{}", hash, extent);
}

FrameCodes ReadFrameCodes(std::string_view name) {
    FrameCodes codes;
    const auto at = [&](std::size_t i) { return i < name.size() ? name[i] : '\0'; };
    // As SetFrameAttr (port/src/game/dataset.cpp): the codes start at the second '_' of the first "__" after the first letter.
    std::size_t pos = 1;
    for (;;) {
        if (name.empty() || at(pos) == '\0') {
            return codes;
        }
        if (at(pos) == '_' && at(pos - 1) == '_') {
            break;
        }
        pos++;
    }
    codes.codes = std::string(name.substr(pos + 1));
    const auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0; };
    const auto upper = [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; };
    bool       cut_short = false;
    for (; at(pos) != '\0'; pos++) {
        switch (upper(at(pos))) {
            case 'C': codes.self_lit = true; break;
            case 'T': codes.boosted = true; break;
            case 'F': codes.unfogged = true; break;
            case 'S': codes.one_sided = true; break;
            case 'Z': codes.depth_write = false; break;
            case 'O': codes.ignore_depth = true; break;
            case 'A': {
                // Two characters follow: PP or NN a blend, otherwise the test's reference in hexadecimal (a letter past F counting 0).
                // Cut short, the game reads what's there as the reference (htoi of nothing is 0, so a last "A" clears an earlier one),
                // then reads on past the name's end: the codes stop here.
                const char first = upper(at(pos + 1));
                const char second = first == '\0' ? '\0' : upper(at(pos + 2));
                if (second == '\0') {
                    codes.alpha_ref = first == '\0' ? 0 : hex(first);
                    cut_short = true;
                    pos = name.size() - 1;
                    break;
                }
                pos += 2;
                if (first == 'P' && second == 'P') {
                    codes.blend = 1;
                } else if (first == 'N' && second == 'N') {
                    codes.blend = -1;
                } else {
                    codes.alpha_ref = hex(first) * 16 + hex(second);
                }
                break;
            }
            case 'B':
                // A billboard, with the axis after it.
                if (at(pos + 1) != '\0') {
                    pos++;
                }
                break;
            default: break;
        }
    }
    // FrameNameIsLight and the light scope in CFrame::Draw (port/src/game/frame.cpp): every sky's name begins sky or tenkyu.
    const std::string lower = LowerAscii(name.substr(0, 6));
    const bool        sky = lower.starts_with("sky") || lower.starts_with("tenkyu");
    // FrameNameIsLight gives up on a name whose A is cut short.
    codes.light = codes.self_lit && codes.unfogged && !codes.boosted && codes.blend == 0 && !sky && !cut_short;
    return codes;
}

std::uint32_t Crc32(View bytes) {
    static const std::array<std::uint32_t, 256> kTable = [] {
        std::array<std::uint32_t, 256> table{};
        for (std::uint32_t i = 0; i < 256; i++) {
            std::uint32_t value = i;
            for (int bit = 0; bit < 8; bit++) {
                value = (value & 1) != 0 ? 0xEDB88320u ^ (value >> 1) : value >> 1;
            }
            table[i] = value;
        }
        return table;
    }();
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const unsigned char byte : bytes) {
        crc = kTable[(crc ^ byte) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

std::string_view AliasExtension(std::string_view alias) {
    const std::string_view before = alias.substr(0, alias.find("#entry:"));
    const std::size_t      dot = before.rfind('.');
    return dot == std::string_view::npos ? before : before.substr(dot + 1);
}

std::string_view AliasStem(std::string_view alias) {
    const std::size_t dot = alias.rfind('.');
    return dot == std::string_view::npos ? alias : alias.substr(0, dot);
}

std::string_view AliasParent(std::string_view alias) {
    const std::size_t slash = alias.rfind('/');
    return slash == std::string_view::npos ? std::string_view() : alias.substr(0, slash);
}

std::string LeafStem(std::string_view alias) {
    const std::size_t slash = alias.rfind('/');
    return std::string(AliasStem(slash == std::string_view::npos ? alias : alias.substr(slash + 1)));
}

bool IsCharacter(std::string_view alias) {
    return CharacterExtension(AliasExtension(alias));
}

std::optional<std::string_view> CharacterParent(std::string_view alias) {
    for (std::size_t slash = alias.rfind('/'); slash != std::string_view::npos; slash = slash == 0 ? std::string_view::npos : alias.rfind('/', slash - 1)) {
        if (IsCharacter(alias.substr(0, slash))) {
            return alias.substr(0, slash);
        }
    }
    return std::nullopt;
}

std::string NativePath(std::string_view alias, std::string_view extension) {
    std::vector<std::string_view> parts;
    for (std::size_t at = 0;;) {
        const std::size_t slash = alias.find('/', at);
        parts.push_back(alias.substr(at, slash == std::string_view::npos ? std::string_view::npos : slash - at));
        if (slash == std::string_view::npos) {
            break;
        }
        at = slash + 1;
    }
    std::string out;
    for (std::size_t i = 0; i < parts.size(); i++) {
        const std::string_view     part = parts[i];
        const std::size_t          hash = part.find('#');
        const std::string_view     base = part.substr(0, hash);
        std::optional<std::string> marker;
        if (hash != std::string_view::npos) {
            marker = std::string(part.substr(hash + 1));
            for (char &c : *marker) {
                c = c == ':' ? '_' : c;
            }
        }
        if (i > 0) {
            out += '/';
        }
        const std::string lower = LowerAscii(base);
        if (i + 1 == parts.size()) {
            // A record found at an offset keeps its file's extension in its name.
            std::string_view stem = base;
            if (!(marker && marker->starts_with("offset_"))) {
                stem = AliasStem(base);
            }
            out += std::format("{}{}{}.{}", stem, lower.ends_with(".chr_") ? "_" : "", marker ? "." + *marker : "", extension);
            continue;
        }
        std::string_view trimmed = lower;
        while (trimmed.ends_with('_')) {
            trimmed.remove_suffix(1);
        }
        if (trimmed.ends_with(".chr")) {
            std::string_view character = base;
            while (character.ends_with('_')) {
                character.remove_suffix(1);
            }
            out += std::format("{}{}{}.assets", character.substr(0, character.size() - 4), base.ends_with('_') ? "_" : "", marker ? "." + *marker : "");
        } else if (marker) {
            out += std::format("{}.{}", base, *marker);
        } else {
            out += base;
        }
    }
    return out;
}

} // namespace noktus::convert
