#pragma once

#include <optional>
#include <string_view>

/**
 * Ground grass's document (docs/GRASS.md): how tall the grass grows in each town, dungeon and scene (a town's sub-map: the tree house, the
 * ending's hillside), gameplay/visuals/grass.json. Noktus grows it where the ground's colour is grass's; this says how tall, or none. And
 * the pictures that are paths' ground over it (render::SetPathPictures).
 */
namespace dc::world::grass {

/** The height a town left out of the document grows, in metres. */
inline constexpr float kDefaultHeight = 0.25f;
/** The most a document may ask for. */
inline constexpr float kMostHeight = 1.5f;

/** Reads the document; without one, every town grows grass kDefaultHeight tall. */
void Load();

/** A town's grass height in metres, by the Georama's number; 0 for none. */
float TownHeight(int town);

/** A dungeon's grass height in metres, by selectMapNo's number; 0 for none, as for a dungeon left out. */
float DungeonHeight(int dungeon);

/** A scene's grass height in metres, by its folder's name ("s41"); 0 for none, as for a scene left out. */
float SceneHeight(std::string_view scene);

/** The grass height where the game is now, in metres: a town's, a scene's or a dungeon's; 0 in Georama's view and its menus. A town's or
 *  a scene's grows only under the sky (render::OutdoorLight: not indoors), a dungeon's under its own light. */
float HeightHere();

/** Where the game is now, the height (in the world's units) over which nothing is the grass's ground: in a dungeon, kCeilingAbovePlayer
 *  over the player's feet, so the forest's canopy, which seen from above hides its floors, isn't taken for its ground. None elsewhere. */
std::optional<float> CeilingHere();

/** How far over the player's feet a dungeon's grass ground reaches, in the world's units (a tenth of a metre each): over the forest's
 *  raised ledges, under its canopy. */
inline constexpr float kCeilingAbovePlayer = 60.0f;

} // namespace dc::world::grass
