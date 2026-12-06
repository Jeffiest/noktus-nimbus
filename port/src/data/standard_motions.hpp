#pragma once

/**
 * @file
 * Standard motions (docs/STANDARD_MOTIONS.md): a motion's key lists read from the standard glTF the converter wrote for it
 * (convert/standard_motion.hpp), word for word what motion_records.bin holds for it. DC_GLTF_MOTIONS=1 plays them; DC_GLTF_MOTIONS_CHECK=1
 * reads both on every load, plays the records, and says where they differ, with the counts at exit.
 */

#include <cstdint>
#include <memory>
#include <span>
#include <string>

#include "data/motion_records.hpp"

namespace dc::data::standard_motions {

/** Whether DC_GLTF_MOTIONS=1: motions are played from their glTF where the data has it. */
bool Playing();

/** Whether DC_GLTF_MOTIONS_CHECK=1. */
bool Checking();

/** The records a motion's .glb holds; none, with the reason in `why`, where it isn't one the converter writes or doesn't hold whole lists. */
std::shared_ptr<const motion_records::Records> Decode(std::span<const std::uint8_t> glb, std::string *why = nullptr);

/** The loaded motion at `bytes`, read from its .glb by its name, as motion_records::Find reads its records: none where its entry names none. */
std::shared_ptr<const motion_records::Records> Find(const void *bytes);

/** DC_GLTF_MOTIONS_CHECK: the motion at `bytes` read both ways and compared; a difference said once a motion, the counts at exit. */
void Check(const void *bytes);

} // namespace dc::data::standard_motions
