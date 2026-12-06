# 11. Finding and updating mods

## The gap

To use a pack today, a player:

1. unpacks it into the right folder, since the game skips a ZIP pack;
2. turns it on and orders it on the launcher's Mods page;
3. watches for updates themselves.

Step 2 was built on 2026-11-25. Steps 1 and 3 still lose players, and so modders, too.

## How other games do it

- **Factorio's in-game mod portal:** you browse, install, update and turn mods on and off, and dependencies come along
  automatically. It's the best example of a game owning this itself.
- **Minecraft launchers** (Modrinth App, CurseForge, Prism) do it outside the game. Modpacks are a small file listing
  each mod, its version and a hash (`.mrpack`), so a whole setup can be shared in one file.
- **SMAPI** checks for updates using each mod's update keys and says so in the console. It doesn't download anything
  itself.
- **Steam Workshop:** subscribing installs and updates. It's simple, but tied to Steam.

The lesson: a mods page in the launcher first, a pack file format second, and an online index last.

## What exists today

- **Noktus** (checked at a3ff3eae, 2026-12-06):
  - a launcher that converts the disc to `data.zip`;
  - packs as folders in `datapacks/`, and packs the game ships in `assets/datapacks/`. The game's own
    `datapacks.json` turns on Quality of Life until the player saves a list (`port/datapacks/README.md`);
  - **a Mods page** in the launcher (docs/LAUNCHER_PLAN.md, slice 1; `ModsPage` in `launcher/main.cpp`,
    `launcher/packs.cpp`). It lists the player's packs and the shipped ones with the name, version, author and
    description from `modpack.json`, and says when a listed pack is missing. The player ticks packs on, orders them
    with up and down arrows and saves, which writes `datapacks.json`, keeping anything else in it;
  - a ZIP in `datapacks/` is skipped (docs/ITEM_FRAMEWORK.md, "Datapacks");
  - the launcher checks GitHub releases for a newer **game** each time it opens (a setting turns that off) and
    installs one only when the player says so, each download checked against its SHA-256 (slice 9: `launcher/update`,
    `launcher/http`, `launcher/unzip`; not in the Flatpak). Nothing does this for packs.
- **MoonMod:** packs, live on/off and a required-mods check for co-op.

## Proposal

Five steps. Stop after any of them.

**1. A mods page in the launcher.** Built (above). Left: if [09](09-mod-conflicts.md) is built, it shows dependency
problems before the game starts.

**2. A pack file.** A pack is a `.zip` with `modpack.json` at its root. Dropping it on the launcher installs it, and the
launcher keeps the hash of what it installed. The launcher already has its own inflater (`launcher/unzip`), so
unpacking needs no new dependency. Packs stay data only, so installing one can't run code. When scripts
arrive, the launcher shows the pack's permissions (MoonMod's model) before turning it on.

**3. A profile file.** This is the whole setup in one file, for sharing and for co-op:

```json
{
  "schema_version": 1,
  "kind": "mod_profile",
  "name": "Fishing run",
  "game": "1.0.0",
  "packs": [
    { "id": "qol", "version": "0.1.0", "sha256": "..." },
    { "id": "enhanced_fishing", "version": "0.2.0", "sha256": "..." }
  ]
}
```

In co-op the host sends its profile, and the other player's launcher says exactly what's missing or different. That's
MoonMod's required-mods check, with versions and hashes.

**4. Update checks, only when asked.** A pack can name where its releases live:

```json
"update": { "github": "someone/my-pack" }
```

The launcher checks when the player presses "check for updates". It shows what's newer and downloads only when the
player says so. Nothing happens in the background. The launcher's own update code (GitHub releases, SHA-256 checks)
can do the fetching.

**5. An index.** This is a public list of packs, as JSON in a git repository that anyone can open a pull request
against. The launcher can browse it. It needs no server until it's popular enough to want one.

## How to build it

1. **The mods page** in the launcher. Built; only the dependency problems are left.
2. **Installing pack files**, with hashes recorded.
3. **Profiles**: export, import, and the comparison for co-op.
4. **Update checks** against GitHub releases.
5. **The index repository** and a browse page.

## How to test it

- **Launcher:** unit tests for reading packs, writing `datapacks.json`, reordering, and a broken `modpack.json` named
  in the page rather than crashing. `launcher/packs.cpp` has none yet.
- **Archives:** `validate.py` learns to check a pack `.zip` (root `modpack.json`, every file valid) before install.
- **End to end:** turn QoL off in the launcher (it's on by default), start headless with the game's test hooks
  (`--jump`, `--input`, `--screenshot`), and check something QoL changes, for example the `dungeon_rules` key-item
  filter.
- **Profiles:** two profiles that differ by one version produce exactly one difference.

## Effort and risks

- **Effort:**
  - step 1: built; the dependency problems take a day once 09 exists;
  - step 2: 2 days;
  - step 3: 2 to 3 days;
  - step 4: 2 days;
  - step 5: depends on hosting.
- **Risk:** low while packs are data only. Downloading anything at all needs care: the player always says yes first.

## Works with

- [09 conflicts](09-mod-conflicts.md): pack ids, versions and dependency checks are what the mods page shows.
- [07 screens](07-ui-screens.md): an in-game mods screen as well as the launcher page.

## Open questions

- Should the in-game menu have a mods page too, or only the launcher?
- Should packs be signed? It probably isn't needed while packs are data only. It matters once scripts arrive.
