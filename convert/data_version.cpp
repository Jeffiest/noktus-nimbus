#include "data_version.hpp"

#include <nlohmann/json.hpp>

#include "archive.hpp"
#include "bytes.hpp"

namespace noktus::convert {

void WriteDataVersion(const std::filesystem::path &data) {
    const nlohmann::ordered_json document = {
        {"schema_version", 1}, {"kind", "data_version"}, {"data_version", kDataVersion}, {"converter", "noktus-convert"}};
    const std::string text = document.dump(2) + "\n";
    WriteWhole(data / kDataVersionName, std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
}

std::optional<int> DataVersionIn(std::span<const unsigned char> document) {
    const nlohmann::json read = nlohmann::json::parse(document.begin(), document.end(), nullptr, false);
    if (!read.is_object()) {
        return std::nullopt;
    }
    const auto kind = read.find("kind");
    const auto schema = read.find("schema_version");
    const auto version = read.find("data_version");
    if (kind == read.end() || *kind != "data_version" || schema == read.end() || *schema != 1 || version == read.end() ||
        !version->is_number_integer() || *version < 0 || *version > 1'000'000) {
        return std::nullopt;
    }
    return version->get<int>();
}

std::optional<int> ReadDataVersion(const std::filesystem::path &folder, const std::filesystem::path &archive) {
    constexpr std::uint64_t kMost = 64 << 10;
    try {
        std::error_code error;
        if (std::filesystem::is_regular_file(archive, error)) {
            const std::optional<Bytes> document = ReadStored(archive, kDataVersionName, kMost);
            return document ? DataVersionIn(*document) : std::nullopt;
        }
        const std::filesystem::path file = folder / kDataVersionName;
        if (std::filesystem::is_regular_file(file, error) && std::filesystem::file_size(file, error) <= kMost && !error) {
            return DataVersionIn(ReadWhole(file));
        }
    } catch (const std::exception &) {
    }
    return std::nullopt;
}

} // namespace noktus::convert
