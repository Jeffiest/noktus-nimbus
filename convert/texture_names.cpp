#include "texture_names.hpp"

#include <format>
#include <optional>
#include <vector>

#include "bytes.hpp"
#include "sha256.hpp"

namespace noktus::convert {

namespace {

constexpr std::size_t kLongest = 160; // past this, a document or picture is named by a digest

std::vector<std::string> Parts(std::string_view key) {
    std::vector<std::string> parts;
    for (std::size_t at = 0; at <= key.size();) {
        const std::size_t end = std::min(key.find('/', at), key.size());
        if (end > at) {
            parts.emplace_back(key.substr(at, end - at));
        }
        at = end + 1;
    }
    return parts;
}

std::string Joined(const std::vector<std::string> &parts) {
    std::string joined;
    for (std::size_t i = 0; i < parts.size(); i++) {
        joined += i == 0 ? "" : "/";
        joined += parts[i];
    }
    return joined;
}

bool EndsLower(std::string_view text, std::string_view ending) {
    return text.size() >= ending.size() && Lower(text.substr(text.size() - ending.size())) == ending;
}

// A part's name before any '#' marker.
std::string_view Base(std::string_view part) {
    return part.substr(0, part.find('#'));
}

// The oldest naming: each container a folder, a marker its own part ("#offset:<n>" an embedded-offset-<n>.json inside its file's folder,
// "#entry:<n>" the member's stem with -entry-<n>.json), an IMG container's folder ending -img, and the source's own .img or .tm2 a .json.
// A path past 180 characters keeps its first two parts and a name from its digest.
std::string FirstPath(std::string_view key) {
    std::vector<std::string> parts = Parts(key);
    for (std::size_t at = 0; at < parts.size();) {
        if (const std::size_t mark = parts[at].rfind("#offset:"); mark != std::string::npos) {
            std::string inside = "embedded-offset-" + parts[at].substr(mark + 8) + ".json";
            parts[at].resize(mark);
            parts.insert(parts.begin() + static_cast<std::ptrdiff_t>(at) + 1, std::move(inside));
            continue; // the part may hold a marker still
        }
        if (const std::size_t mark = parts[at].find("#entry:"); mark != std::string::npos) {
            const std::string name = parts[at].substr(0, mark);
            parts[at] = name.substr(0, std::min(name.rfind('.'), name.size())) + "-entry-" + parts[at].substr(mark + 7) + ".json";
        }
        at++;
    }
    for (std::string &part : parts) {
        part = SafeComponent(part);
    }
    if (parts.empty()) {
        Fail("a texture source with no name");
    }
    for (std::size_t i = 0; i + 1 < parts.size(); i++) {
        if (EndsLower(parts[i], ".img")) {
            parts[i].replace(parts[i].size() - 4, 4, "-img");
        }
    }
    std::string &last = parts.back();
    if (EndsLower(last, ".tm2") || EndsLower(last, ".img")) {
        last.replace(last.size() - 4, 4, ".json");
    } else if (!last.ends_with(".json")) {
        parts.push_back("embedded.json");
    }
    const std::string path = Joined(parts);
    if (path.size() > 180) {
        const std::string digest = Sha256Hex(path).substr(0, 20);
        parts.resize(std::min<std::size_t>(parts.size(), 2));
        parts.push_back("long-path-" + digest + ".json");
        return Joined(parts);
    }
    return path;
}

// The extensions Dark Cloud's pictures come in: their own, and .img or .tm2 with underscores after, as the disc keeps spare copies.
bool PictureExtension(std::string_view extension) {
    if (extension == "img" || extension == "tm2" || extension == "im2" || extension == "im3" || extension == "tim2") {
        return true;
    }
    if (!extension.starts_with("img") && !extension.starts_with("tm2")) {
        return false;
    }
    const std::string_view rest = extension.substr(3);
    return !rest.empty() && rest.find_first_not_of('_') == std::string_view::npos;
}

} // namespace

std::string Lower(std::string_view text) {
    std::string lower(text);
    for (char &c : lower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c + ('a' - 'A'));
        }
    }
    return lower;
}

std::string SafeComponent(std::string_view part) {
    if (part == "." || part == "..") {
        std::string dots;
        for (std::size_t i = 0; i < part.size(); i++) {
            dots += "%2E";
        }
        return dots;
    }
    std::string safe;
    for (const char c : part) {
        const bool kept = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        safe += kept ? std::string(1, c) : std::format("%{:02X}", static_cast<unsigned>(static_cast<unsigned char>(c)));
    }
    return safe;
}

std::string SourceDocument(std::string_view key) {
    const std::string_view leaf = key.substr(key.rfind('/') + 1);
    const std::string_view source_name = Base(leaf);
    const std::size_t      dot = source_name.rfind('.');
    if (dot == std::string_view::npos) {
        return FirstPath(key);
    }
    const std::string extension = Lower(source_name.substr(dot + 1));
    if (!PictureExtension(extension)) {
        return FirstPath(key);
    }
    // Named as if it were an .img, then its own extension added, so that panel.im2 and panel.img don't share a name.
    std::string projected(key);
    if (extension != "img" && extension != "tm2") {
        const std::size_t      source_end = std::min(key.find('#'), key.size());
        const std::string_view source = key.substr(0, source_end);
        if (!source.ends_with("." + extension)) {
            Fail("a texture source's name doesn't end in its extension: {}", key);
        }
        projected = std::string(source.substr(0, source.size() - extension.size() - 1)) + ".img" + std::string(key.substr(source_end));
    }
    std::string path = FirstPath(projected);
    path.resize(path.size() - 5); // its .json
    return path + "_" + extension + ".json";
}

bool InContainer(std::string_view key) {
    const std::vector<std::string> parts = Parts(key);
    for (std::size_t i = 0; i + 1 < parts.size(); i++) {
        if (Base(parts[i]).find('.') != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

namespace {

// The published path from a source's first name: its folders but those of containers, a character's name before its own, and when
// `tagged`, the key's FNV-1a for a source inside a container.
std::string Published(std::string_view key, const std::string &first, bool tagged) {
    const std::vector<std::string> parts = Parts(key);
    std::vector<std::string>       path = {"textures"};
    std::optional<std::string>     character;
    for (std::size_t i = 0; i < parts.size(); i++) {
        const std::string_view base = Base(parts[i]);
        const std::size_t      dot = base.rfind('.');
        if (base == "." || base == "..") {
            path.push_back(SafeComponent(base));
        } else if (dot != std::string_view::npos) {
            // A container leaves no folder; a character's names its pictures.
            const std::string extension = Lower(base.substr(dot + 1));
            if (extension == "chr" || extension == "chr_") {
                character = SafeComponent(base);
            }
        } else if (i + 1 < parts.size()) {
            path.push_back(SafeComponent(base));
        }
    }
    const std::string leaf = first.substr(first.rfind('/') + 1);
    if (character) {
        const std::string owner = character->substr(0, character->rfind('.'));
        path.push_back(owner + (EndsLower(*character, ".chr_") ? "_" : "") + "-" + leaf);
    } else {
        path.push_back(leaf);
    }
    std::string joined = Joined(path);
    if (tagged && InContainer(key)) {
        // Sources in different containers would otherwise share a name: tagged by their whole key.
        joined.resize(joined.size() - 5);
        joined += std::format("-{:016x}.json", Fnv1a(std::span(reinterpret_cast<const unsigned char *>(key.data()), key.size())));
    }
    if (joined.size() > kLongest) {
        return "textures/long-path-" + Sha256Hex(key).substr(0, 24) + ".json";
    }
    return joined;
}

} // namespace

std::string DocumentPath(std::string_view key) {
    return Published(key, SourceDocument(key), true);
}

std::string UntaggedDocumentPath(std::string_view key) {
    return Published(key, FirstPath(key), false);
}

std::string Reserve(const std::string &candidate, std::string_view identity, std::set<std::string> &used) {
    const std::string digest = Sha256Hex(identity);
    std::string       name = candidate;
    std::string       extension = name.substr(name.rfind('.') + 1);
    if (name.size() > kLongest) {
        name = std::format("textures/long-path-{}.{}", digest.substr(0, 24), extension);
    }
    if (used.insert(Lower(name)).second) {
        return name;
    }
    const std::string stem = name.substr(0, name.rfind('.'));
    for (std::size_t ordinal = 0;; ordinal++) {
        std::string another = std::format("{}-{}-{}.{}", stem, digest.substr(0, 12), ordinal, extension);
        if (another.size() > kLongest) {
            another = std::format("textures/long-path-{}-{}.{}", digest.substr(0, 24), ordinal, extension);
        }
        if (used.insert(Lower(another)).second) {
            return another;
        }
    }
}

} // namespace noktus::convert
