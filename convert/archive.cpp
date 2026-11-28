#include "archive.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <fstream>
#include <functional>
#include <memory>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "disc.hpp"
#include "index.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

namespace {

// ---- CRC-32 (IEEE), eight bytes at a time ----

// A byte at a time manages well under a gigabyte a second on a core; the archive is several gigabytes, and the checksum is most of a small
// file's cost once it's in the page cache.
constexpr std::array<std::array<std::uint32_t, 256>, 8> MakeCrcTables() {
    std::array<std::array<std::uint32_t, 256>, 8> tables{};
    for (std::uint32_t value = 0; value < 256; value++) {
        std::uint32_t crc = value;
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        tables[0][value] = crc;
    }
    for (std::size_t slice = 1; slice < tables.size(); slice++) {
        for (std::size_t value = 0; value < 256; value++) {
            const std::uint32_t before = tables[slice - 1][value];
            tables[slice][value] = (before >> 8) ^ tables[0][before & 0xFF];
        }
    }
    return tables;
}

constexpr auto kCrc = MakeCrcTables();

/** Carries a CRC on over more bytes: start from 0xFFFFFFFF, and invert at the end. */
std::uint32_t CrcUpdate(std::uint32_t crc, std::span<const unsigned char> bytes) {
    const unsigned char *at = bytes.data();
    std::size_t          left = bytes.size();
    for (; left >= 8; at += 8, left -= 8) {
        const std::uint32_t one = crc ^ (at[0] | at[1] << 8 | at[2] << 16 | static_cast<std::uint32_t>(at[3]) << 24);
        const std::uint32_t two = at[4] | at[5] << 8 | at[6] << 16 | static_cast<std::uint32_t>(at[7]) << 24;
        crc = kCrc[7][one & 0xFF] ^ kCrc[6][(one >> 8) & 0xFF] ^ kCrc[5][(one >> 16) & 0xFF] ^ kCrc[4][one >> 24] ^ kCrc[3][two & 0xFF] ^
              kCrc[2][(two >> 8) & 0xFF] ^ kCrc[1][(two >> 16) & 0xFF] ^ kCrc[0][two >> 24];
    }
    for (; left > 0; at++, left--) {
        crc = kCrc[0][(crc ^ *at) & 0xFF] ^ (crc >> 8);
    }
    return crc;
}

// ---- The records ----

constexpr std::uint32_t kLocalSignature = 0x04034B50;
constexpr std::uint32_t kCentralSignature = 0x02014B50;
constexpr std::uint32_t kEndSignature = 0x06054B50;
constexpr std::uint32_t kZip64EndSignature = 0x06064B50;
constexpr std::uint32_t kZip64LocatorSignature = 0x07064B50;
constexpr std::size_t   kLocalBytes = 30;
constexpr std::size_t   kCentralBytes = 46;
constexpr std::size_t   kEndBytes = 22;
constexpr std::size_t   kZip64EndBytes = 56;
constexpr std::size_t   kZip64LocatorBytes = 20;
constexpr std::size_t   kZip64OffsetExtra = 12; // its header, then the one field the archive ever needs: where a far file starts
constexpr std::uint16_t kUtf8Names = 1u << 11;
// MS-DOS time 00:00:00, date 1980-01-01, the earliest it can say: a file's time would make the same folder pack differently each time.
constexpr std::uint16_t kDosDate = 0x0021;
constexpr std::uint16_t kVersion = 20;
constexpr std::uint16_t kVersionZip64 = 45;

void Put16(Bytes &out, std::uint16_t value) {
    out.push_back(static_cast<unsigned char>(value));
    out.push_back(static_cast<unsigned char>(value >> 8));
}

void Put32(Bytes &out, std::uint32_t value) {
    Put16(out, static_cast<std::uint16_t>(value));
    Put16(out, static_cast<std::uint16_t>(value >> 16));
}

void Put64(Bytes &out, std::uint64_t value) {
    Put32(out, static_cast<std::uint32_t>(value));
    Put32(out, static_cast<std::uint32_t>(value >> 32));
}

void PutName(Bytes &out, const std::string &name) {
    out.insert(out.end(), name.begin(), name.end());
}

std::uint64_t Long(std::span<const unsigned char> bytes, std::size_t at) {
    return Word(bytes, at) | static_cast<std::uint64_t>(Word(bytes, at + 4)) << 32;
}

struct Member {
    fs::path           source;
    std::string        name; // as the folder spells it, UTF-8, with '/'
    std::uint32_t      size = 0;
    fs::file_time_type time;
    std::uint64_t      offset = 0; // of its local header
    std::uint32_t      crc = 0;

    /** Its header starts beyond 32 bits' reach: the central entry then holds all ones there, and the real offset in a ZIP64 extra field. */
    bool Far() const { return offset >= std::numeric_limits<std::uint32_t>::max(); }
};

void PutLocal(Bytes &out, const Member &member, std::uint32_t crc) {
    Put32(out, kLocalSignature);
    Put16(out, kVersion);
    Put16(out, kUtf8Names);
    Put16(out, 0); // stored
    Put16(out, 0);
    Put16(out, kDosDate);
    Put32(out, crc);
    Put32(out, member.size);
    Put32(out, member.size);
    Put16(out, static_cast<std::uint16_t>(member.name.size()));
    Put16(out, 0);
    PutName(out, member.name);
}

void PutCentral(Bytes &out, const Member &member) {
    const bool far = member.Far();
    Put32(out, kCentralSignature);
    Put16(out, far ? kVersionZip64 : kVersion); // made by
    Put16(out, far ? kVersionZip64 : kVersion); // needed
    Put16(out, kUtf8Names);
    Put16(out, 0);
    Put16(out, 0);
    Put16(out, kDosDate);
    Put32(out, member.crc);
    Put32(out, member.size);
    Put32(out, member.size);
    Put16(out, static_cast<std::uint16_t>(member.name.size()));
    Put16(out, far ? kZip64OffsetExtra : 0);
    Put16(out, 0); // comment
    Put16(out, 0); // disk
    Put16(out, 0); // internal attributes
    Put32(out, 0); // external attributes
    Put32(out, far ? std::numeric_limits<std::uint32_t>::max() : static_cast<std::uint32_t>(member.offset));
    PutName(out, member.name);
    if (far) {
        Put16(out, 1);
        Put16(out, 8);
        Put64(out, member.offset);
    }
}

// ---- Packing ----

constexpr std::size_t kChunk = 4 << 20;
constexpr auto        kReportEvery = std::chrono::milliseconds(100);

bool Inside(const fs::path &path, const fs::path &folder) {
    const auto [in_folder, in_path] = std::mismatch(folder.begin(), folder.end(), path.begin(), path.end());
    return in_folder == folder.end();
}

std::vector<Member> Gather(const fs::path &data) {
    std::vector<Member> members;
    std::error_code     error;
    for (fs::recursive_directory_iterator it(data, fs::directory_options::skip_permission_denied, error), end; !error && it != end;
         it.increment(error)) {
        std::error_code   kind_error;
        const fs::file_status kind = it->symlink_status(kind_error);
        if (kind_error) {
            Fail("can't look at {}: {}", Text(it->path()), kind_error.message());
        }
        if (!fs::is_regular_file(kind)) {
            continue;
        }
        const std::u8string utf8 = it->path().lexically_relative(data).generic_u8string();
        Member              member{.source = it->path(), .name = std::string(utf8.begin(), utf8.end())};
        if (!SafeRelative(member.name) || member.name.size() > 0xFFFF) {
            Fail("{} can't go in the archive: its path isn't a plain path inside the data, or is too long", member.name);
        }
        std::error_code      size_error;
        std::error_code      time_error;
        const std::uintmax_t size = it->file_size(size_error);
        member.time = it->last_write_time(time_error);
        if (size_error || time_error) {
            Fail("can't look at {}: {}", Text(it->path()), (size_error ? size_error : time_error).message());
        }
        // The game reads offsets and sizes within a file as signed 32-bit numbers.
        if (size > static_cast<std::uintmax_t>(std::numeric_limits<std::int32_t>::max())) {
            Fail("{} is {} bytes: past the 2 GiB a file in the archive can be", member.name, size);
        }
        member.size = static_cast<std::uint32_t>(size);
        members.push_back(std::move(member));
    }
    if (error) {
        Fail("can't list {}: {}", Text(data), error.message());
    }
    return members;
}

struct Packing {
    std::vector<Member>       &members;
    const fs::path            &part;
    std::atomic<std::size_t>   next = 0;
    std::atomic<std::uint64_t> bytes = 0;
    std::atomic<std::size_t>   files = 0;
    std::atomic<bool>          stop = false;
    std::mutex                 failure_lock;
    std::exception_ptr         failure;

    void Write(std::fstream &out, std::uint64_t at, std::span<const unsigned char> bytes) {
        out.seekp(static_cast<std::streamoff>(at));
        out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            Fail("can't write {}", Text(part));
        }
    }

    // Read once: its CRC is taken from the very bytes written, so a file changing under the packer can only make the archive disagree with
    // the folder, never with itself; its size and time, looked at again once it's read, catch that.
    std::uint32_t Copy(std::fstream &out, Bytes &buffer, const Member &member) {
        std::ifstream input(member.source, std::ios::binary);
        if (!input) {
            Fail("can't read {}", Text(member.source));
        }
        const auto changed = [&member] { Fail("{} changed while the archive was written", Text(member.source)); };
        const auto read = [&](unsigned char *into, std::size_t size) {
            input.read(reinterpret_cast<char *>(into), static_cast<std::streamsize>(size));
            if (static_cast<std::size_t>(input.gcount()) != size) {
                changed();
            }
        };
        const std::size_t head = kLocalBytes + member.name.size();
        std::uint32_t     crc = 0xFFFFFFFF;
        // Most files are small: header and bytes go out in one write.
        const bool whole = head + member.size <= buffer.size();
        if (whole) {
            read(buffer.data() + head, member.size);
            crc = CrcUpdate(crc, std::span(buffer.data() + head, member.size));
            bytes += member.size;
        } else {
            std::uint64_t at = member.offset + head;
            for (std::uint32_t left = member.size; left > 0 && !stop;) {
                const std::size_t step = std::min<std::size_t>(left, buffer.size());
                read(buffer.data(), step);
                crc = CrcUpdate(crc, std::span(buffer.data(), step));
                Write(out, at, std::span(buffer.data(), step));
                at += step;
                left -= static_cast<std::uint32_t>(step);
                bytes += step;
            }
            if (stop) {
                return 0;
            }
        }
        std::error_code size_error;
        std::error_code time_error;
        if (input.peek() != std::ifstream::traits_type::eof() || fs::file_size(member.source, size_error) != member.size ||
            fs::last_write_time(member.source, time_error) != member.time) {
            changed();
        }
        if (size_error || time_error) {
            Fail("can't look at {}: {}", Text(member.source), (size_error ? size_error : time_error).message());
        }
        crc = ~crc;
        Bytes header;
        header.reserve(head);
        PutLocal(header, member, crc);
        if (whole) {
            std::ranges::copy(header, buffer.begin());
            Write(out, member.offset, std::span(buffer.data(), head + member.size));
        } else {
            Write(out, member.offset, header);
        }
        return crc;
    }

    void Work() {
        try {
            std::fstream out(part, std::ios::binary | std::ios::in | std::ios::out);
            if (!out) {
                Fail("can't write {}", Text(part));
            }
            Bytes buffer(kChunk);
            // In the archive's order, so the writes move along the file together rather than scattering.
            for (std::size_t i; !stop && (i = next.fetch_add(1)) < members.size();) {
                const std::uint32_t crc = Copy(out, buffer, members[i]);
                if (stop) {
                    break;
                }
                members[i].crc = crc;
                files++;
            }
            out.close();
            if (!out) {
                Fail("can't write {}", Text(part));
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

} // namespace

std::uint64_t PackData(const fs::path &data, const fs::path &zip, const Report &report, unsigned threads) {
    std::error_code error;
    if (!fs::is_directory(data, error)) {
        Fail("{} isn't a data folder", Text(data));
    }
    // Absolute first: a path none of whose folders exist yet comes back from weakly_canonical as it went in, relative.
    const fs::path folder = fs::weakly_canonical(fs::absolute(data, error), error);
    if (error) {
        Fail("can't find {}: {}", Text(data), error.message());
    }
    const fs::path zip_parent = zip.parent_path().empty() ? fs::current_path() : zip.parent_path();
    const fs::path target = fs::weakly_canonical(fs::absolute(zip_parent, error), error) / zip.filename();
    if (error) {
        Fail("can't find {}: {}", Text(zip), error.message());
    }
    // It would be packed into itself the next time.
    if (Inside(target, folder)) {
        Fail("the archive can't go inside the data folder it packs ({})", Text(target));
    }

    std::vector<Member> members = Gather(data);
    if (members.empty()) {
        Fail("{} holds no files", Text(data));
    }
    // Bytewise by UTF-8 name: char_traits<char> compares as unsigned, the same on every platform.
    std::ranges::sort(members, {}, &Member::name);
    std::unordered_set<std::string> folded;
    for (const Member &member : members) {
        if (!folded.insert(FoldPath(member.name)).second) {
            Fail("{} and another file are the same path to the game, which ignores A to Z's case", member.name);
        }
    }

    // Every place is known before a byte is read, so the files can be written at once, in parallel.
    std::uint64_t at = 0;
    std::uint64_t total_bytes = 0;
    for (Member &member : members) {
        member.offset = at;
        at += kLocalBytes + member.name.size() + member.size;
        total_bytes += member.size;
    }
    const std::uint64_t central_offset = at;
    std::uint64_t       central_size = 0;
    for (const Member &member : members) {
        central_size += kCentralBytes + member.name.size() + (member.Far() ? kZip64OffsetExtra : 0);
    }
    const std::uint64_t count = members.size();
    const bool          zip64 = count >= 0xFFFF || central_offset >= std::numeric_limits<std::uint32_t>::max() ||
                       central_size >= std::numeric_limits<std::uint32_t>::max();
    const std::uint64_t archive_size = central_offset + central_size + (zip64 ? kZip64EndBytes + kZip64LocatorBytes : 0) + kEndBytes;

    fs::create_directories(target.parent_path(), error);
    fs::path part = target;
    part += ".part";
    const auto clean = [&part] {
        std::error_code ignored;
        fs::remove(part, ignored);
    };
    try {
        {
            // One there was left by a run that was killed. Removed rather than written through, in case it's a link.
            std::error_code ignored;
            fs::remove(part, ignored);
            std::ofstream created(part, std::ios::binary | std::ios::trunc);
            if (!created) {
                Fail("can't write {}", Text(part));
            }
        }
        Packing        packing{.members = members, .part = part};
        const unsigned workers = threads != 0 ? threads : std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
        {
            std::vector<std::jthread> running;
            try {
                for (unsigned i = 0; i < workers; i++) {
                    running.emplace_back([&packing] { packing.Work(); });
                }
                // Progress from this thread, so the caller's callback never runs on a worker.
                while (packing.files < members.size() && !packing.stop) {
                    std::this_thread::sleep_for(kReportEvery);
                    if (!report.progress({packing.bytes, total_bytes, packing.files, members.size()})) {
                        packing.stop = true;
                    }
                }
            } catch (...) {
                packing.stop = true;
                throw;
            }
        }
        if (packing.failure) {
            std::rethrow_exception(packing.failure);
        }
        if (packing.files < members.size()) {
            Fail("stopped while packing {}", Text(target));
        }

        Bytes end;
        end.reserve(static_cast<std::size_t>(archive_size - central_offset));
        for (const Member &member : members) {
            PutCentral(end, member);
        }
        if (zip64) {
            const std::uint64_t record_offset = central_offset + central_size;
            Put32(end, kZip64EndSignature);
            Put64(end, kZip64EndBytes - 12); // the record's size past this field
            Put16(end, kVersionZip64);
            Put16(end, kVersionZip64);
            Put32(end, 0);
            Put32(end, 0);
            Put64(end, count);
            Put64(end, count);
            Put64(end, central_size);
            Put64(end, central_offset);
            Put32(end, kZip64LocatorSignature);
            Put32(end, 0);
            Put64(end, record_offset);
            Put32(end, 1); // disks
        }
        const auto saturated16 = [zip64](std::uint64_t value) { return zip64 ? std::uint16_t(0xFFFF) : static_cast<std::uint16_t>(value); };
        const auto saturated32 = [zip64](std::uint64_t value) {
            return zip64 ? std::numeric_limits<std::uint32_t>::max() : static_cast<std::uint32_t>(value);
        };
        Put32(end, kEndSignature);
        Put16(end, 0);
        Put16(end, 0);
        Put16(end, saturated16(count));
        Put16(end, saturated16(count));
        Put32(end, saturated32(central_size));
        Put32(end, saturated32(central_offset));
        Put16(end, 0); // comment
        {
            std::fstream out(part, std::ios::binary | std::ios::in | std::ios::out);
            out.seekp(static_cast<std::streamoff>(central_offset));
            out.write(reinterpret_cast<const char *>(end.data()), static_cast<std::streamsize>(end.size()));
            out.close();
            if (!out) {
                Fail("can't write {}", Text(part));
            }
        }
        if (fs::file_size(part, error) != archive_size || error) {
            Fail("{} came out the wrong size", Text(part));
        }
        // Tried a few times: on Windows an antivirus may still be reading the archive just closed.
        for (int attempt = 1;; attempt++) {
            fs::rename(part, target, error);
            if (!error) {
                break;
            }
            if (attempt == 4) {
                Fail("can't move {} into place: {}", Text(part), error.message());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25 << attempt));
        }
    } catch (...) {
        clean();
        throw;
    }
    report.progress({total_bytes, total_bytes, members.size(), members.size()});
    report.say(std::format("packed {} files ({} bytes) into {}", members.size(), total_bytes, Text(target)));
    return archive_size;
}

// ---- Reading ----

namespace {

/** Reads the central directory a piece at a time: a crafted archive can claim any size for it, and only what's walked is held. */
class Directory {
public:
    Directory(Reader &reader, std::uint64_t begin, std::uint64_t end) : reader_(reader), begin_(begin), end_(end) {}

    std::span<const unsigned char> Take(std::uint64_t at, std::size_t size) {
        if (at < begin_ || at > end_ || size > end_ - at) {
            Fail("the archive's central directory runs past its end");
        }
        if (at < window_ || at + size > window_ + buffer_.size()) {
            buffer_.resize(static_cast<std::size_t>(std::min<std::uint64_t>(std::max<std::size_t>(size, kWindow), end_ - at)));
            reader_.Read(at, buffer_.data(), buffer_.size());
            window_ = at;
        }
        return std::span<const unsigned char>(buffer_).subspan(static_cast<std::size_t>(at - window_), size);
    }

private:
    static constexpr std::size_t kWindow = 1 << 20;
    Reader                      &reader_;
    std::uint64_t                begin_;
    std::uint64_t                end_;
    std::uint64_t                window_ = 0;
    Bytes                        buffer_;
};

[[noreturn]] void Malformed(const fs::path &zip, std::string_view why) {
    Fail("{} isn't a ZIP archive the game can read: {}", Text(zip), why);
}

} // namespace

namespace {

/** Where an archive's central directory lies, and how many files it lists. */
struct CentralDirectory {
    std::uint64_t at = 0;
    std::uint64_t size = 0;
    std::uint64_t count = 0;
};

/** One file as the central directory lists it, its ZIP64 values read. What's wrong with its entry, if anything, is said when it's read. */
struct CentralEntry {
    std::string   name;
    std::uint16_t flags = 0;
    std::uint16_t method = 0;
    std::uint32_t crc = 0;
    std::uint64_t packed = 0;
    std::uint64_t unpacked = 0;
    std::uint64_t disk = 0;
    std::uint64_t local_at = 0;
    std::string   damaged;
};

CentralDirectory FindDirectory(const fs::path &zip, Reader &reader) {
    std::error_code     error;
    const std::uint64_t size = fs::file_size(zip, error);
    if (error) {
        Fail("can't read {}: {}", Text(zip), error.message());
    }

    // The end record, found from the tail: it ends the file, after a comment of up to 65,535 bytes.
    if (size < kEndBytes) {
        Malformed(zip, "too short");
    }
    Bytes tail(static_cast<std::size_t>(std::min<std::uint64_t>(size, kEndBytes + 0xFFFF)));
    reader.Read(size - tail.size(), tail.data(), tail.size());
    std::optional<std::size_t> found;
    for (std::size_t i = tail.size() - kEndBytes + 1; i-- > 0;) {
        if (Word(tail, i) == kEndSignature && i + kEndBytes + Half(tail, i + 20) == tail.size()) {
            found = i;
            break;
        }
    }
    if (!found) {
        Malformed(zip, "no end record");
    }
    const std::span<const unsigned char> record = std::span<const unsigned char>(tail).subspan(*found, kEndBytes);
    const std::uint64_t                  end_at = size - tail.size() + *found;
    std::uint64_t                        count = Half(record, 10);
    std::uint64_t                        directory_size = Word(record, 12);
    std::uint64_t                        directory_at = Word(record, 16);
    std::uint64_t                        directory_limit = end_at; // where the records after the central directory begin
    bool                                 one_disk = Half(record, 4) == 0 && Half(record, 6) == 0 && Half(record, 8) == count;

    std::array<unsigned char, kZip64LocatorBytes> locator{};
    if (end_at >= kZip64LocatorBytes) {
        reader.Read(end_at - kZip64LocatorBytes, locator.data(), locator.size());
    }
    if (end_at >= kZip64LocatorBytes && Word(locator, 0) == kZip64LocatorSignature) {
        const std::uint64_t record_at = Long(locator, 8);
        const std::uint64_t locator_at = end_at - kZip64LocatorBytes;
        if (record_at > locator_at || locator_at - record_at < kZip64EndBytes) {
            Malformed(zip, "its ZIP64 end record lies outside it");
        }
        std::array<unsigned char, kZip64EndBytes> zip64{};
        reader.Read(record_at, zip64.data(), zip64.size());
        if (Word(zip64, 0) != kZip64EndSignature) {
            Malformed(zip, "no ZIP64 end record where its locator says");
        }
        count = Long(zip64, 32);
        directory_size = Long(zip64, 40);
        directory_at = Long(zip64, 48);
        directory_limit = record_at;
        one_disk = Word(locator, 4) == 0 && Word(locator, 16) <= 1 && Word(zip64, 16) == 0 && Word(zip64, 20) == 0 && Long(zip64, 24) == count;
    } else if (count == 0xFFFF || directory_size == 0xFFFFFFFF || directory_at == 0xFFFFFFFF) {
        Malformed(zip, "its end record needs a ZIP64 record it doesn't have");
    }
    if (!one_disk) {
        Malformed(zip, "it spans several disks");
    }
    if (directory_at > directory_limit || directory_size > directory_limit - directory_at) {
        Malformed(zip, "its central directory lies outside it");
    }
    if (count > directory_size / kCentralBytes) {
        Malformed(zip, "its central directory is too small for the files it lists");
    }
    return CentralDirectory{directory_at, directory_size, count};
}

/** Each file the central directory lists, in its order, to `visit`, which returns true to stop there. */
void Walk(const fs::path &zip, Reader &reader, const CentralDirectory &central, const std::function<bool(CentralEntry &&)> &visit) {
    Directory     directory(reader, central.at, central.at + central.size);
    std::uint64_t at = central.at;
    for (std::uint64_t i = 0; i < central.count; i++) {
        const std::span<const unsigned char> entry = directory.Take(at, kCentralBytes);
        if (Word(entry, 0) != kCentralSignature) {
            Malformed(zip, "a central directory entry is damaged");
        }
        CentralEntry      file;
        file.flags = Half(entry, 8);
        file.method = Half(entry, 10);
        file.crc = Word(entry, 16);
        file.packed = Word(entry, 20);
        file.unpacked = Word(entry, 24);
        const std::size_t name_size = Half(entry, 28);
        const std::size_t extra_size = Half(entry, 30);
        const std::size_t comment_size = Half(entry, 32);
        file.disk = Half(entry, 34);
        file.local_at = Word(entry, 42);
        // Taken together: the window then holds the name and its extra fields while they're read.
        const std::span<const unsigned char> whole = directory.Take(at, kCentralBytes + name_size + extra_size + comment_size);
        const std::span<const unsigned char> entry_name = whole.subspan(kCentralBytes, name_size);
        at += whole.size();
        file.name.assign(reinterpret_cast<const char *>(entry_name.data()), entry_name.size());

        const std::span<const unsigned char> extra = whole.subspan(kCentralBytes + name_size, extra_size);
        for (std::size_t field = 0; field + 4 <= extra.size() && file.damaged.empty();) {
            const std::uint16_t id = Half(extra, field);
            const std::size_t   length = Half(extra, field + 2);
            if (length > extra.size() - field - 4) {
                file.damaged = std::format("{}'s extra fields run past their end", file.name);
                break;
            }
            if (id == 1) {
                // Only the values saturated in the entry are here, in this order.
                const std::span<const unsigned char> values = extra.subspan(field + 4, length);
                std::size_t                          next = 0;
                const auto                           take = [&](std::uint64_t &value, std::size_t bytes) {
                    if (!file.damaged.empty()) {
                        return;
                    }
                    if (next + bytes > values.size()) {
                        file.damaged = std::format("{}'s ZIP64 field is too short", file.name);
                        return;
                    }
                    value = bytes == 8 ? Long(values, next) : Word(values, next);
                    next += bytes;
                };
                if (file.unpacked == 0xFFFFFFFF) {
                    take(file.unpacked, 8);
                }
                if (file.packed == 0xFFFFFFFF) {
                    take(file.packed, 8);
                }
                if (file.local_at == 0xFFFFFFFF) {
                    take(file.local_at, 8);
                }
                if (file.disk == 0xFFFF) {
                    take(file.disk, 4);
                }
            }
            field += 4 + length;
        }
        if (visit(std::move(file))) {
            return;
        }
    }
}

/** A listed file's bytes, its CRC-32 checked. */
Bytes ReadEntry(const fs::path &zip, Reader &reader, const CentralDirectory &central, const CentralEntry &file, std::uint64_t most) {
    const std::string &shown = file.name;
    if (!file.damaged.empty()) {
        Malformed(zip, file.damaged);
    }
    if (file.disk != 0) {
        Malformed(zip, std::format("{} is on another disk", shown));
    }
    if ((file.flags & 1) != 0) {
        Fail("{} in {} is encrypted", shown, Text(zip));
    }
    if (file.method != 0) {
        Fail("{} in {} is compressed, where the game reads only stored files", shown, Text(zip));
    }
    if (file.packed != file.unpacked) {
        Malformed(zip, std::format("{} is stored, yet its two sizes differ", shown));
    }
    if (file.unpacked > most) {
        Fail("{} in {} is {} bytes, more than the {} expected", shown, Text(zip), file.unpacked, most);
    }

    // The local header, whose own name and extra field lengths say where the bytes start.
    if (file.local_at > central.at || central.at - file.local_at < kLocalBytes) {
        Malformed(zip, std::format("{}'s local header lies outside the files", shown));
    }
    std::array<unsigned char, kLocalBytes> local{};
    reader.Read(file.local_at, local.data(), local.size());
    if (Word(local, 0) != kLocalSignature || Half(local, 8) != file.method) {
        Malformed(zip, std::format("{}'s local header is damaged", shown));
    }
    const std::uint64_t name_at = file.local_at + kLocalBytes;
    const std::uint64_t data_at = name_at + Half(local, 26) + Half(local, 28);
    if (data_at > central.at || file.unpacked > central.at - data_at) {
        Malformed(zip, std::format("{}'s bytes lie outside the files", shown));
    }
    Bytes local_name(Half(local, 26));
    reader.Read(name_at, local_name.data(), local_name.size());
    if (!std::ranges::equal(local_name, std::span(reinterpret_cast<const unsigned char *>(file.name.data()), file.name.size()))) {
        Malformed(zip, std::format("{}'s local header names another file", shown));
    }
    Bytes bytes(static_cast<std::size_t>(file.unpacked));
    reader.Read(data_at, bytes.data(), bytes.size());
    if (~CrcUpdate(0xFFFFFFFF, bytes) != file.crc) {
        Malformed(zip, std::format("{}'s bytes don't match their checksum", shown));
    }
    return bytes;
}

} // namespace

std::optional<Bytes> ReadStored(const fs::path &zip, std::string_view name, std::uint64_t most) {
    Reader                     reader(zip);
    const CentralDirectory     central = FindDirectory(zip, reader);
    const std::string          wanted = FoldPath(name);
    std::optional<CentralEntry> found;
    Walk(zip, reader, central, [&](CentralEntry &&file) {
        if (FoldPath(file.name) != wanted) {
            return false;
        }
        found = std::move(file);
        return true;
    });
    if (!found) {
        return std::nullopt;
    }
    return ReadEntry(zip, reader, central, *found, most);
}

struct StoredArchive::Listed {
    CentralDirectory                     central;
    std::vector<CentralEntry>            entries;
    std::mutex                           lock;    // what follows
    std::vector<std::unique_ptr<Reader>> readers; // not in use: one is taken for each read, so threads read at once
};

StoredArchive::StoredArchive(fs::path zip) : zip_(std::move(zip)), listed_(std::make_unique<Listed>()) {
    auto reader = std::make_unique<Reader>(zip_);
    listed_->central = FindDirectory(zip_, *reader);
    Walk(zip_, *reader, listed_->central, [this](CentralEntry &&file) {
        files_.push_back(StoredFile{file.name, file.unpacked});
        listed_->entries.push_back(std::move(file));
        return false;
    });
    listed_->readers.push_back(std::move(reader));
}

StoredArchive::~StoredArchive() = default;

Bytes StoredArchive::Read(std::size_t index, std::uint64_t most) const {
    const CentralEntry     &file = listed_->entries.at(index);
    std::unique_ptr<Reader> reader;
    {
        const std::lock_guard hold(listed_->lock);
        if (!listed_->readers.empty()) {
            reader = std::move(listed_->readers.back());
            listed_->readers.pop_back();
        }
    }
    if (!reader) {
        reader = std::make_unique<Reader>(zip_);
    }
    Bytes bytes = ReadEntry(zip_, *reader, listed_->central, file, most);
    const std::lock_guard hold(listed_->lock);
    listed_->readers.push_back(std::move(reader));
    return bytes;
}

} // namespace noktus::convert
