# Noktus Nimbus

A modern renderer for the Chronicle port of Dark Cloud, replacing every PS2-style rendering system: physically based
lighting, real shadows, HDR, and better water, while keeping the game's look and the artists' intent.

Noktus Nimbus comes from the Chronicle project and is built on its contributors' work: see [CREDITS.md](CREDITS.md). It is not for sale, and never will be.

Early work: Noktus can draw the game in its own window, with today's renderer holding the textures and drawing nothing. "Noktus Nimbus" is the leading name, not yet final.

- [AGENTS.md](AGENTS.md): rules for AI agents, read first
- [docs/STATUS.md](docs/STATUS.md): where things stand
- [docs/DECISIONS.md](docs/DECISIONS.md): what has been decided
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how it should work
- [docs/BUILD_ORDER.md](docs/BUILD_ORDER.md): Stage 1, step by step

To build the game with Noktus and install it for testing: `./compile-n-install.sh`. To run it through Noktus: `flatpak run --env=DC_RENDERER=noktus org.themoonpeople.Chronicle`, or set `video.renderer` to `noktus` in `config.json`. Stage 1 keeps the
picture the same on purpose: what's different is how it moves.

Research lives outside this folder in `/mnt/Home/GitHub/MoonSea`.
