#include "unzip.hpp"

#include <algorithm>
#include <array>
#include <cctype>

#include "model_records.hpp"

namespace noktus::launcher {

using convert::Bytes;
using convert::Fail;

namespace {

// --- Deflate ---

// Bits come least significant first; a Huffman code's bits come most significant first within that, so tables are indexed by the code read
// backwards. Reading may look past the end by up to two bytes of zeros, so that a short code near the end can be looked up whole; using any of
// them is a truncated stream.
class Bits {
public:
    explicit Bits(std::span<const unsigned char> in) : in_(in) {}

    std::uint32_t Peek(int count) {
        while (held_ < count) {
            std::uint64_t byte = 0;
            if (at_ < in_.size()) {
                byte = in_[at_++];
            } else {
                padding_ += 8;
            }
            buffer_ |= byte << held_;
            held_ += 8;
        }
        return static_cast<std::uint32_t>(buffer_ & ((std::uint64_t{1} << count) - 1));
    }

    void Skip(int count) {
        buffer_ >>= count;
        held_ -= count;
        if (held_ < padding_) {
            Fail("the deflated data ends early");
        }
    }

    std::uint32_t Take(int count) {
        const std::uint32_t value = Peek(count);
        Skip(count);
        return value;
    }

    // A stored block starts on a byte: what's left of this one is dropped, and the whole bytes held are given back to be read as bytes.
    std::span<const unsigned char> Raw(std::size_t count) {
        at_ -= static_cast<std::size_t>((held_ - padding_) / 8);
        buffer_ = 0;
        held_ = 0;
        padding_ = 0;
        if (in_.size() - at_ < count) {
            Fail("the deflated data ends early");
        }
        const auto bytes = in_.subspan(at_, count);
        at_ += count;
        return bytes;
    }

private:
    std::span<const unsigned char> in_;
    std::size_t                    at_ = 0;
    std::uint64_t                  buffer_ = 0;
    int                            held_ = 0;
    int                            padding_ = 0; // of the bits held, how many past the end
};

constexpr int kMaxBits = 15;
constexpr int kFastBits = 10; // codes this long or shorter are found in one look; longer ones, rare, bit by bit

struct Huffman {
    std::array<std::uint16_t, kMaxBits + 1>   count{};  // codes of each length
    std::array<std::uint16_t, 288>            symbol{}; // by code, shortest first
    std::array<std::uint16_t, 1 << kFastBits> fast{};   // length << 9 | symbol, by the next bits; 0 if longer
};

std::uint32_t Reversed(std::uint32_t code, int length) {
    std::uint32_t reversed = 0;
    for (int i = 0; i < length; i++) {
        reversed = reversed << 1 | (code >> i & 1);
    }
    return reversed;
}

// A canonical code from each symbol's length (RFC 1951, 3.2.2). One with codes left over is allowed (a single distance code is), as decoding
// simply never finds them; one with too many isn't a code.
void Build(Huffman &code, std::span<const std::uint8_t> lengths) {
    code.count.fill(0);
    code.fast.fill(0);
    for (const std::uint8_t length : lengths) {
        code.count[length]++;
    }
    code.count[0] = 0;
    int left = 1;
    for (int length = 1; length <= kMaxBits; length++) {
        left = left * 2 - code.count[length];
        if (left < 0) {
            Fail("the deflated data has a malformed code");
        }
    }
    std::array<std::uint16_t, kMaxBits + 2> start{};
    for (int length = 1; length <= kMaxBits; length++) {
        start[length + 1] = static_cast<std::uint16_t>(start[length] + code.count[length]);
    }
    for (std::size_t symbol = 0; symbol < lengths.size(); symbol++) {
        if (lengths[symbol] != 0) {
            code.symbol[start[lengths[symbol]]++] = static_cast<std::uint16_t>(symbol);
        }
    }
    std::uint32_t next = 0;
    std::size_t   index = 0;
    for (int length = 1; length <= kMaxBits; length++, next <<= 1) {
        for (int i = 0; i < code.count[length]; i++, next++, index++) {
            if (length <= kFastBits) {
                const auto entry = static_cast<std::uint16_t>(length << 9 | code.symbol[index]);
                for (std::uint32_t at = Reversed(next, length); at < code.fast.size(); at += 1u << length) {
                    code.fast[at] = entry;
                }
            }
        }
    }
}

int Decode(Bits &bits, const Huffman &code) {
    const std::uint32_t ahead = bits.Peek(kMaxBits);
    if (const std::uint16_t entry = code.fast[ahead & ((1u << kFastBits) - 1)]; entry != 0) {
        bits.Skip(entry >> 9);
        return entry & 511;
    }
    // Canonical codes of each length follow on from the last length's: walk them a bit at a time.
    int first = 0;
    int index = 0;
    int value = 0;
    for (int length = 1; length <= kMaxBits; length++) {
        value |= static_cast<int>(ahead >> (length - 1) & 1);
        const int count = code.count[length];
        if (value - first < count) {
            bits.Skip(length);
            return code.symbol[index + value - first];
        }
        index += count;
        first = (first + count) << 1;
        value <<= 1;
    }
    Fail("the deflated data has a code that isn't in its table");
}

constexpr std::array<std::uint16_t, 29> kLengthBase = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                                       31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<std::uint8_t, 29>  kLengthExtra = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<std::uint16_t, 30> kDistanceBase = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,    65,    97,    129,
                                                         193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<std::uint8_t, 30>  kDistanceExtra = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

void Codes(Bits &bits, Bytes &out, std::size_t size, const Huffman &literals, const Huffman &distances) {
    for (;;) {
        const int symbol = Decode(bits, literals);
        if (symbol < 256) {
            if (out.size() == size) {
                Fail("the deflated data makes more than its {} bytes", size);
            }
            out.push_back(static_cast<unsigned char>(symbol));
            continue;
        }
        if (symbol == 256) {
            return;
        }
        if (symbol > 285) {
            Fail("the deflated data has a length code that isn't one");
        }
        const std::size_t length = kLengthBase[symbol - 257] + bits.Take(kLengthExtra[symbol - 257]);
        const int         which = Decode(bits, distances);
        if (which > 29) {
            Fail("the deflated data has a distance code that isn't one");
        }
        const std::size_t distance = kDistanceBase[which] + bits.Take(kDistanceExtra[which]);
        if (distance > out.size()) {
            Fail("the deflated data refers back before its start");
        }
        if (length > size - out.size()) {
            Fail("the deflated data makes more than its {} bytes", size);
        }
        // Byte by byte: a copy may overlap what it makes.
        for (std::size_t i = 0; i < length; i++) {
            out.push_back(out[out.size() - distance]);
        }
    }
}

const std::pair<Huffman, Huffman> &FixedCodes() {
    static const std::pair<Huffman, Huffman> fixed = [] {
        std::pair<Huffman, Huffman>   codes;
        std::array<std::uint8_t, 288> literals{};
        std::fill(literals.begin(), literals.begin() + 144, 8);
        std::fill(literals.begin() + 144, literals.begin() + 256, 9);
        std::fill(literals.begin() + 256, literals.begin() + 280, 7);
        std::fill(literals.begin() + 280, literals.end(), 8);
        std::array<std::uint8_t, 30> distances{};
        distances.fill(5);
        Build(codes.first, literals);
        Build(codes.second, distances);
        return codes;
    }();
    return fixed;
}

void Dynamic(Bits &bits, Huffman &literals, Huffman &distances) {
    const int literal_count = static_cast<int>(bits.Take(5)) + 257;
    const int distance_count = static_cast<int>(bits.Take(5)) + 1;
    const int length_count = static_cast<int>(bits.Take(4)) + 4;
    if (literal_count > 286 || distance_count > 30) {
        Fail("the deflated data has too many codes");
    }
    constexpr std::array<std::uint8_t, 19> kOrder = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    std::array<std::uint8_t, 19>           length_lengths{};
    for (int i = 0; i < length_count; i++) {
        length_lengths[kOrder[i]] = static_cast<std::uint8_t>(bits.Take(3));
    }
    Huffman lengths_code;
    Build(lengths_code, length_lengths);
    std::array<std::uint8_t, 286 + 30> lengths{};
    const int                          total = literal_count + distance_count;
    for (int at = 0; at < total;) {
        const int symbol = Decode(bits, lengths_code);
        if (symbol < 16) {
            lengths[at++] = static_cast<std::uint8_t>(symbol);
            continue;
        }
        std::uint8_t repeated = 0;
        int          times = 0;
        if (symbol == 16) {
            if (at == 0) {
                Fail("the deflated data repeats a length before any");
            }
            repeated = lengths[at - 1];
            times = 3 + static_cast<int>(bits.Take(2));
        } else if (symbol == 17) {
            times = 3 + static_cast<int>(bits.Take(3));
        } else {
            times = 11 + static_cast<int>(bits.Take(7));
        }
        if (at + times > total) {
            Fail("the deflated data has more lengths than codes");
        }
        std::fill_n(lengths.begin() + at, times, repeated);
        at += times;
    }
    if (lengths[256] == 0) {
        Fail("the deflated data has no end in its code");
    }
    Build(literals, std::span(lengths).first(static_cast<std::size_t>(literal_count)));
    Build(distances, std::span(lengths).subspan(static_cast<std::size_t>(literal_count), static_cast<std::size_t>(distance_count)));
}

// --- ZIP ---

std::uint64_t Long(std::span<const unsigned char> bytes, std::size_t at) {
    return convert::Word(bytes, at) | std::uint64_t{convert::Word(bytes, at + 4)} << 32;
}

Bytes ReadAt(std::ifstream &zip, std::uint64_t at, std::uint64_t count) {
    Bytes bytes(static_cast<std::size_t>(count));
    zip.clear();
    zip.seekg(static_cast<std::streamoff>(at));
    zip.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(count));
    if (!zip || static_cast<std::uint64_t>(zip.gcount()) != count) {
        Fail("the archive ends early");
    }
    return bytes;
}

constexpr std::uint32_t kCentral = 0x02014b50;
constexpr std::uint32_t kLocal = 0x04034b50;
constexpr std::uint32_t kEnd = 0x06054b50;
constexpr std::uint32_t kEnd64 = 0x06064b50;
constexpr std::uint32_t kLocator64 = 0x07064b50;

// Larger than any file of a release, and small enough to hold whole.
constexpr std::uint64_t kMostEntry = std::uint64_t{1} << 30;

} // namespace

Bytes Inflate(std::span<const unsigned char> deflated, std::size_t size) {
    Bytes out;
    out.reserve(size);
    Bits bits(deflated);
    for (bool last = false; !last;) {
        last = bits.Take(1) != 0;
        switch (bits.Take(2)) {
            case 0: {
                const auto header = bits.Raw(4);
                const std::uint16_t length = convert::Half(header, 0);
                if (static_cast<std::uint16_t>(~convert::Half(header, 2)) != length) {
                    Fail("the deflated data has a malformed stored block");
                }
                if (length > size - out.size()) {
                    Fail("the deflated data makes more than its {} bytes", size);
                }
                const auto stored = bits.Raw(length);
                out.insert(out.end(), stored.begin(), stored.end());
                break;
            }
            case 1:
                Codes(bits, out, size, FixedCodes().first, FixedCodes().second);
                break;
            case 2: {
                Huffman literals;
                Huffman distances;
                Dynamic(bits, literals, distances);
                Codes(bits, out, size, literals, distances);
                break;
            }
            default:
                Fail("the deflated data has a block of no known kind");
        }
    }
    if (out.size() != size) {
        Fail("the deflated data makes {} bytes, not its {}", out.size(), size);
    }
    return out;
}

std::optional<std::string> SafeName(std::string_view stored) {
    if (stored.empty() || stored.front() == '/' || stored.front() == '\\') {
        return std::nullopt;
    }
    std::string name;
    std::size_t at = 0;
    while (at <= stored.size()) {
        std::size_t end = stored.find_first_of("/\\", at);
        if (end == std::string_view::npos) {
            end = stored.size();
        }
        const std::string_view part = stored.substr(at, end - at);
        at = end + 1;
        if (part.empty() || part == ".") {
            continue;
        }
        if (part == ".." || part.back() == '.' || part.back() == ' ') {
            return std::nullopt;
        }
        for (const char c : part) {
            if (static_cast<unsigned char>(c) < 0x20 || std::string_view(":*?\"<>|~").find(c) != std::string_view::npos) {
                return std::nullopt;
            }
        }
        // Windows's device names, with any extension, are the device and not a file.
        std::string stem(part.substr(0, part.find('.')));
        std::ranges::transform(stem, stem.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
            (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem[3] >= '0' && stem[3] <= '9')) {
            return std::nullopt;
        }
        if (!name.empty()) {
            name += '/';
        }
        name += part;
    }
    if (name.empty()) {
        return std::nullopt;
    }
    return name;
}

std::vector<ZipEntry> ReadZipIndex(std::ifstream &zip) {
    zip.clear();
    zip.seekg(0, std::ios::end);
    const auto end = static_cast<std::uint64_t>(zip.tellg());
    // The end record is the last thing in the archive, followed only by a comment of up to 64 KB.
    const std::uint64_t tail_size = std::min<std::uint64_t>(end, 22 + 0xFFFF);
    const Bytes         tail = ReadAt(zip, end - tail_size, tail_size);
    std::optional<std::size_t> found;
    for (std::size_t at = tail.size() >= 22 ? tail.size() - 22 + 1 : 0; at-- > 0;) {
        if (convert::Word(tail, at) == kEnd && at + 22 + convert::Half(tail, at + 20) == tail.size()) {
            found = at;
            break;
        }
    }
    if (!found) {
        Fail("it isn't a ZIP archive");
    }
    const std::size_t record = *found;
    if (convert::Half(tail, record + 4) != 0 || convert::Half(tail, record + 6) != 0) {
        Fail("the archive is split across several files");
    }
    std::uint64_t count = convert::Half(tail, record + 10);
    std::uint64_t size = convert::Word(tail, record + 12);
    std::uint64_t offset = convert::Word(tail, record + 16);
    if (count == 0xFFFF || size == 0xFFFFFFFF || offset == 0xFFFFFFFF) {
        const std::uint64_t locator = end - tail_size + record - 20;
        const Bytes         located = ReadAt(zip, locator, 20);
        if (convert::Word(located, 0) != kLocator64) {
            Fail("the archive's ZIP64 records are missing");
        }
        const Bytes end64 = ReadAt(zip, Long(located, 8), 56);
        if (convert::Word(end64, 0) != kEnd64) {
            Fail("the archive's ZIP64 records are malformed");
        }
        count = Long(end64, 32);
        size = Long(end64, 40);
        offset = Long(end64, 48);
    }
    if (offset > end || size > end - offset || count > size / 46) {
        Fail("the archive's index is malformed");
    }
    const Bytes           index = ReadAt(zip, offset, size);
    std::vector<ZipEntry> entries;
    std::size_t           at = 0;
    for (std::uint64_t i = 0; i < count; i++) {
        if (at + 46 > index.size() || convert::Word(index, at) != kCentral) {
            Fail("the archive's index is malformed");
        }
        const std::uint16_t made_by = convert::Half(index, at + 4);
        const std::uint16_t flags = convert::Half(index, at + 8);
        const std::size_t   name_size = convert::Half(index, at + 28);
        const std::size_t   extra_size = convert::Half(index, at + 30);
        const std::size_t   comment_size = convert::Half(index, at + 32);
        const std::uint32_t attributes = convert::Word(index, at + 38);
        if (at + 46 + name_size + extra_size + comment_size > index.size()) {
            Fail("the archive's index is malformed");
        }
        ZipEntry entry;
        entry.method = convert::Half(index, at + 10);
        entry.crc = convert::Word(index, at + 16);
        entry.packed = convert::Word(index, at + 20);
        entry.size = convert::Word(index, at + 24);
        entry.header = convert::Word(index, at + 42);
        entry.stored.assign(reinterpret_cast<const char *>(index.data() + at + 46), name_size);
        // ZIP64 sizes and offset, in that order, for those the record gives as all ones.
        const auto extra = std::span(index).subspan(at + 46 + name_size, extra_size);
        for (std::size_t field = 0; field + 4 <= extra.size();) {
            const std::uint16_t id = convert::Half(extra, field);
            const std::size_t   length = convert::Half(extra, field + 2);
            if (field + 4 + length > extra.size()) {
                break;
            }
            if (id == 0x0001) {
                std::size_t value = field + 4;
                for (std::uint64_t *wide : {&entry.size, &entry.packed, &entry.header}) {
                    if (*wide == 0xFFFFFFFF) {
                        if (value + 8 > field + 4 + length) {
                            Fail("the archive's ZIP64 sizes are malformed");
                        }
                        *wide = Long(extra, value);
                        value += 8;
                    }
                }
            }
            field += 4 + length;
        }
        if ((flags & 1) != 0) {
            Fail("{} in the archive is encrypted", entry.stored);
        }
        // Made on a Unix system: the high half is its mode, which says what's a link and what runs.
        const std::uint32_t mode = (made_by >> 8) == 3 ? attributes >> 16 : 0;
        entry.link = (mode & 0170000) == 0120000;
        entry.executable = (mode & 0111) != 0;
        entry.folder = entry.stored.ends_with('/') || entry.stored.ends_with('\\') || (mode & 0170000) == 0040000 ||
                       ((made_by >> 8) == 0 && (attributes & 0x10) != 0);
        entry.name = SafeName(entry.stored).value_or("");
        entries.push_back(std::move(entry));
        at += 46 + name_size + extra_size + comment_size;
    }
    return entries;
}

Bytes ReadZipEntry(std::ifstream &zip, const ZipEntry &entry) {
    if (entry.method != 0 && entry.method != 8) {
        Fail("{} in the archive is compressed in a way this can't undo ({})", entry.stored, entry.method);
    }
    if (entry.size > kMostEntry || entry.packed > kMostEntry) {
        Fail("{} in the archive is too large", entry.stored);
    }
    const Bytes local = ReadAt(zip, entry.header, 30);
    if (convert::Word(local, 0) != kLocal) {
        Fail("the archive's record of {} is malformed", entry.stored);
    }
    // The local header's own sizes may be zeros, written before the file was (a data descriptor follows it): the index's are the ones used.
    const std::uint64_t data = entry.header + 30 + convert::Half(local, 26) + convert::Half(local, 28);
    const Bytes         packed = ReadAt(zip, data, entry.packed);
    Bytes               bytes;
    if (entry.method == 0) {
        if (entry.packed != entry.size) {
            Fail("the archive's record of {} is malformed", entry.stored);
        }
        bytes = packed;
    } else {
        try {
            bytes = Inflate(packed, static_cast<std::size_t>(entry.size));
        } catch (const convert::Failure &failure) {
            Fail("{} in the archive is damaged: {}", entry.stored, failure.what());
        }
    }
    if (convert::Crc32(bytes) != entry.crc) {
        Fail("{} in the archive is damaged: its CRC doesn't match", entry.stored);
    }
    return bytes;
}

} // namespace noktus::launcher
