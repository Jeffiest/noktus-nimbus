#include "index.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_set>

#include "bytes.hpp"

namespace noktus::convert {

namespace {

constexpr std::size_t kRecordBytes = 32;

char Fold(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

} // namespace

std::string FoldPath(std::string_view path) {
    std::string folded;
    folded.reserve(path.size());
    for (const char c : path) {
#if defined(_WIN32) || defined(__APPLE__)
        if (static_cast<unsigned char>(c) >= 0x80) {
            folded += std::format("%{:02x}", static_cast<unsigned char>(c));
            continue;
        }
#endif
        folded += c == '\\' ? '/' : Fold(c);
    }
    folded.erase(0, folded.find_first_not_of('/'));
    return folded;
}

bool SameFolded(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return Fold(x) == Fold(y); });
}

bool SafeRelative(std::string_view path) {
    if (path.empty() || path.back() == '/') {
        return false;
    }
    for (std::size_t start = 0; start <= path.size();) {
        const std::size_t      end = std::min(path.find('/', start), path.size());
        const std::string_view part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == ".." || part.find(':') != std::string_view::npos) {
            return false;
        }
        start = end + 1;
    }
    return true;
}

std::vector<Entry> ReadIndex(std::span<const unsigned char> index) {
    if (index.size() < kRecordBytes) {
        Fail("DATA.HD2 is {} bytes: too short to hold a record", index.size());
    }
    // The first record's name comes straight after the records, so where it is says how many there are.
    const std::uint32_t count = Word(index, 0) / kRecordBytes;
    if (count == 0 || std::uint64_t(count) * kRecordBytes > index.size()) {
        Fail("DATA.HD2 says it has {} records, which {} bytes can't hold", count, index.size());
    }
    std::vector<Entry> entries;
    entries.reserve(count);
    for (std::uint32_t i = 0; i < count; i++) {
        const std::size_t   record = i * kRecordBytes;
        const std::uint32_t name_at = Word(index, record);
        if (name_at >= index.size()) {
            Fail("DATA.HD2's record {} names a place past its end", i);
        }
        const char *name = reinterpret_cast<const char *>(index.data() + name_at);
        const void *name_end = std::memchr(name, 0, index.size() - name_at);
        if (name_end == nullptr) {
            Fail("DATA.HD2's record {} has a name with no end", i);
        }
        Entry entry;
        entry.name.assign(name, static_cast<const char *>(name_end));
        // The index ends with an empty record, which no search ever matches.
        if (entry.name.empty() && i > 0 && Word(index, record + 20) == 0) {
            break;
        }
        std::ranges::replace(entry.name, '\\', '/');
        entry.path = FoldPath(entry.name);
        if (!SafeRelative(entry.path)) {
            Fail("DATA.HD2's record {} names \"{}\", which isn't a path inside the data", i, entry.name);
        }
        entry.size = Word(index, record + 20);
        entry.sector = Word(index, record + 24);
        entry.sectors = Word(index, record + 28);
        if (entry.size >= 0x80000000u || entry.sector >= 0x80000000u) {
            Fail("DATA.HD2's record {} ({}) has a size or sector the game would read as negative", i, entry.name);
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

std::vector<const Entry *> Reachable(const std::vector<Entry> &entries, std::vector<const Entry *> *unreached) {
    std::vector<const Entry *>      reachable;
    std::unordered_set<std::string> seen;
    for (const Entry &entry : entries) {
        if (seen.insert(entry.path).second) {
            reachable.push_back(&entry);
        } else if (unreached != nullptr) {
            unreached->push_back(&entry);
        }
    }
    return reachable;
}

} // namespace noktus::convert
