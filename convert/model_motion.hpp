#pragma once

// Motions as the published bundles keep them: a character's configurations cut its motions into actions (KEY lines: a name, a first and
// a last frame), each action becomes a glTF clip named in English, and what a clip can't give back bit for bit (the keys on an action's
// ends or outside any, channels glTF has no place for) is kept beside it in the sidecar, so the game can rebuild the disc's motion.

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "model_math.hpp"

namespace noktus::convert {

/** The English names of the game's motions, by their original (Japanese) names, from a JSON object. */
class MotionNames {
public:
    /** Kazarov's table, built in. */
    MotionNames();
    /** Another table, of the same shape: an object of the game's names to English ones. */
    explicit MotionNames(const std::filesystem::path &table);

    /** An original name in English: the table's, or for an ASCII name it lacks, the name in snake case; a Failure otherwise. */
    std::string English(const std::string &game) const;

private:
    std::map<std::string, std::string> names_;
};

/** Lower-case ASCII letters and digits, each run of anything else one underscore, none at either end. */
std::string SnakeCase(std::string_view text);
/** A motion's name for its whole: its stem in snake case, or "motion". */
std::string StemName(std::string_view stem);

/** One action of a motion: a KEY's frames, or a whole motion without KEY lines (no name). */
struct KeyAction {
    nlohmann::json game; /**< The KEY's name argument as read ({"type":"string",...}), or null. */
    std::uint64_t  start = 0;
    std::uint64_t  end = 0;
    bool           operator==(const KeyAction &) const = default;
};

/** The KEY actions of every motion a character's configurations name. */
struct ProfileActions {
    std::map<std::string, std::vector<KeyAction>>                         motions; /**< By motion alias, in first KEY order. */
    std::map<std::pair<std::string, std::size_t>, std::vector<KeyAction>> unbound; /**< Of a MOTION naming no file: by profile and command. */
    std::vector<std::pair<std::string, KeyAction>>                        order;   /**< Every KEY, in profile order, with its motion. */
};

/** The KEY lines of each profile (alias, parsed commands), grouped by the motion of the MOTION before them. */
ProfileActions KeyActions(const std::vector<std::pair<std::string, nlohmann::json>> &profiles);
/** How a MOTION that names no file is told apart: by its profile and command. */
std::string UnboundMotion(std::string_view profile, std::size_t command);

/** Hands out English action names unique in one bundle, remembering the original each stands for. */
class NameBook {
public:
    explicit NameBook(const MotionNames &table) : table_(&table) {}

    /** One action's name: the same action of the same motion always gets the same name, different ones different names. */
    std::string Action(const std::string &motion, const KeyAction &action, std::string_view fallback);
    /** A reference to an original name (a sound's motion), reusing an action's name for it. */
    std::string Reference(const nlohmann::json &game);

    /** Every name handed out, with its original (null for a whole motion). */
    const std::map<std::string, nlohmann::json> &Names() const { return names_; }

private:
    std::string Allocate(const std::string &base, const nlohmann::json &game, bool reuse);

    const MotionNames                                                                  *table_;
    std::map<std::string, nlohmann::json>                                               names_;
    std::map<std::tuple<std::string, std::string, std::uint64_t, std::uint64_t>, std::string> actions_;
};

using LocalKeys = std::vector<std::pair<std::uint64_t, std::vector<float>>>;

/** A transform channel's keys inside [start, end], frames from start, with a key sampled at either end that lacks one. */
LocalKeys SliceKeys(std::span<const MotionKey> keys, bool rotation, std::uint64_t start, std::uint64_t end, std::size_t &sampled);

nlohmann::json KeyJson(const MotionKey &key);
nlohmann::json ChannelJson(const MotionChannel &channel);
/** A channel the clips don't hold (vertex, colour, visibility...) cut to an action, as its sidecar entry. */
nlohmann::json SliceAuxiliary(const MotionChannel &channel, std::uint64_t start, std::uint64_t end);
/** A sound's absolute frame as a share of its action. */
nlohmann::json Ratio(double frame, std::uint64_t start, std::uint64_t end);

/** The last key frame of any channel: the length of a motion without actions. */
std::uint64_t MotionExtent(std::span<const MotionChannel> channels);

/**
 * What a rebuild can't read back from a motion's clips, every channel listed in the motion's order: keys outside the actions and on their
 * ends, keys a clip gives back differently (with their words), and whole the channels clips don't hold as retail keys ("complete").
 */
std::vector<nlohmann::json> RetailResidue(std::span<const MotionChannel> channels, std::span<const std::pair<std::uint64_t, std::uint64_t>> actions,
                                          const std::set<std::uint64_t> &rebaked);

} // namespace noktus::convert
