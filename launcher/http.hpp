#pragma once

// HTTPS GET for the launcher's updates (docs/LAUNCHER_PLAN.md, slice 9): WinHTTP on Windows, which every Windows has; elsewhere libcurl, loaded
// only when it's first needed, so that the launcher still starts, and only updates are missing, where it isn't installed.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace noktus::launcher::http {

struct Request {
    std::string              url;
    std::string              user_agent;
    std::vector<std::string> headers;            // whole lines, "Name: value"
    bool                     allow_http = false; // plain http as well as https: a local test server's, never the real one's
};

/** Whether requests can be made on this machine; if not, `why` says why in words for the player. */
bool Available(std::string &why);

/**
 * Bytes so far and in all (0 if not yet known); false stops the request. Called on the requesting thread: with libcurl about once a second
 * even while nothing arrives; with WinHTTP only between reads, which block, so a stop while nothing arrives waits for the read to time out.
 */
using Progress = std::function<bool(std::uint64_t done, std::uint64_t total)>;

/**
 * GETs `request.url` into `body`, following redirects, keeping at most `most` bytes. Its answer's status goes in `status`, whatever it is:
 * false only when no whole answer came (no connection, a timeout, too large, stopped), with `error` saying why.
 */
bool Get(const Request &request, std::size_t most, long &status, std::string &body, std::string &error, const Progress &progress = nullptr);

/**
 * GETs `request.url` into the file `into`, following redirects, written over. As `Get`, but a status other than 200 is an error too. The file
 * is left as it is on failure, for the caller to delete.
 */
bool Download(const Request &request, const std::filesystem::path &into, const Progress &progress, std::string &error);

} // namespace noktus::launcher::http
