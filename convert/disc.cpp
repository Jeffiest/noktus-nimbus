#include "disc.hpp"

#include <array>
#include <cstring>
#include <optional>
#include <system_error>

#include "index.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

namespace {

constexpr std::uint64_t kSectorBytes = 2048;
constexpr std::uint64_t kFirstDescriptor = 16;  // ISO 9660's volume descriptors start here
constexpr std::size_t   kRecordHeader = 33;     // a directory record's bytes before its name

struct DirectoryEntry {
    std::string   name;
    std::uint32_t sector = 0;
    std::uint32_t size = 0;
    bool          folder = false;
};

DirectoryEntry ParseEntry(std::span<const unsigned char> record) {
    const std::size_t name_size = record[32];
    if (kRecordHeader + name_size > record.size()) {
        Fail("the disc image has a directory entry whose name runs past it");
    }
    return {std::string(reinterpret_cast<const char *>(record.data() + kRecordHeader), name_size), Word(record, 2), Word(record, 10),
            (record[25] & 2) != 0};
}

// An ISO 9660 name without its version (";1") or a bare extension's dot.
std::string_view Plain(std::string_view name) {
    name = name.substr(0, name.find(';'));
    if (!name.empty() && name.back() == '.') {
        name.remove_suffix(1);
    }
    return name;
}

// The root directory's entries: only DATA.DAT and DATA.HD2 are wanted, and they're at the root.
std::vector<DirectoryEntry> RootEntries(const fs::path &image) {
    Reader                                reader(image);
    std::array<unsigned char, kSectorBytes> sector;
    std::optional<DirectoryEntry>         root;
    for (std::uint64_t at = kFirstDescriptor; !root; at++) {
        reader.Read(at * kSectorBytes, sector.data(), sector.size());
        if (std::memcmp(sector.data() + 1, "CD001", 5) != 0) {
            Fail("{} isn't a disc image (ISO 9660)", Text(image));
        }
        if (sector[0] == 255) { // the list's end, with no primary descriptor
            Fail("{} has no primary volume descriptor", Text(image));
        }
        if (sector[0] == 1) {
            root = ParseEntry(std::span(sector).subspan(156, 34));
        }
    }
    if (!root->folder) {
        Fail("{}'s root isn't a directory", Text(image));
    }
    Bytes listing(root->size);
    reader.Read(std::uint64_t(root->sector) * kSectorBytes, listing.data(), listing.size());
    std::vector<DirectoryEntry> entries;
    for (std::size_t at = 0; at < listing.size();) {
        const std::size_t length = listing[at];
        if (length == 0) { // no record crosses a sector: the rest of this one is padding
            at = (at / kSectorBytes + 1) * kSectorBytes;
            continue;
        }
        if (length < kRecordHeader + 1 || at + length > listing.size()) {
            Fail("{} has a broken directory at sector {}", Text(image), root->sector);
        }
        entries.push_back(ParseEntry(std::span(listing).subspan(at, length)));
        at += length;
    }
    return entries;
}

} // namespace

Reader::Reader(const fs::path &file) : file_(file), stream_(file, std::ios::binary) {
    std::error_code error;
    size_ = fs::file_size(file, error);
    if (!stream_ || error) {
        Fail("can't open {}", Text(file));
    }
}

void Reader::Read(std::uint64_t offset, unsigned char *into, std::size_t size) {
    if (offset > size_ || size > size_ - offset) {
        Fail("{} is cut short: {} bytes at {} lie past its end", Text(file_), size, offset);
    }
    stream_.clear();
    stream_.seekg(static_cast<std::streamoff>(offset));
    stream_.read(reinterpret_cast<char *>(into), static_cast<std::streamsize>(size));
    if (static_cast<std::size_t>(stream_.gcount()) != size) {
        Fail("can't read {} at {}", Text(file_), offset);
    }
}

Bytes ReadExtent(const Extent &extent) {
    Reader reader(extent.file);
    Bytes  bytes(extent.size);
    reader.Read(extent.offset, bytes.data(), bytes.size());
    return bytes;
}

Disc OpenDisc(const fs::path &source) {
    Disc            disc{.source = source};
    std::error_code error;
    if (fs::is_directory(source, error)) {
        for (fs::directory_iterator it(source, error), end; !error && it != end; it.increment(error)) {
            if (!it->is_regular_file(error)) {
                continue;
            }
            const std::string name = Text(it->path().filename());
            Extent           *into = SameFolded(name, "DATA.DAT") ? &disc.data : SameFolded(name, "DATA.HD2") ? &disc.index : nullptr;
            if (into != nullptr) {
                *into = {it->path(), 0, it->file_size(error)};
            }
        }
        if (disc.data.file.empty() || disc.index.file.empty()) {
            Fail("{} doesn't hold DATA.DAT and DATA.HD2: choose the disc, or the folder its files were copied to", Text(source));
        }
        return disc;
    }
    if (!fs::is_regular_file(source, error)) {
        Fail("{} is neither a disc image nor a folder", Text(source));
    }
    disc.image = true;
    for (const DirectoryEntry &entry : RootEntries(source)) {
        const std::string_view name = Plain(entry.name);
        Extent                *into = SameFolded(name, "DATA.DAT") ? &disc.data : SameFolded(name, "DATA.HD2") ? &disc.index : nullptr;
        if (into != nullptr && !entry.folder && into->file.empty()) {
            *into = {source, std::uint64_t(entry.sector) * kSectorBytes, entry.size};
        }
    }
    if (disc.data.file.empty() || disc.index.file.empty()) {
        Fail("{} has no DATA.DAT and DATA.HD2: it isn't a Dark Cloud disc", Text(source));
    }
    const std::uint64_t image_size = fs::file_size(source, error);
    for (const Extent *extent : {&disc.data, &disc.index}) {
        if (error || extent->offset + extent->size > image_size) {
            Fail("{} is cut short: it's {} bytes, and its files reach byte {}", Text(source), image_size, extent->offset + extent->size);
        }
    }
    return disc;
}

} // namespace noktus::convert
