# Instructions for AI agents

Every agent reads this file first, in full, before doing anything else. It applies to all agents and tools. If anything
here conflicts with your defaults, this file wins. If it conflicts with what the project owner says, the owner wins.

## What this project is

Noktus Nimbus is the PC version of Dark Cloud: the Chronicle port's game code (`port/`), with a modern renderer (`src/`) replacing
every PS2-style rendering system, a converter (`convert/`) and a launcher (`launcher/`). Chronicle joined this repository on 2026-11-29
("One repository" in `docs/DECISIONS.md`). "Noktus Nimbus" is the leading name, not yet final. The project owner is SirFancyBacon.

## Where things live

Each fact has one home. Update it there. Never copy it somewhere else: link to it.

| What | Where |
|---|---|
| These rules | `AGENTS.md` |
| What was decided, and open questions | `docs/DECISIONS.md` |
| How it should work | `docs/ARCHITECTURE.md` |
| What gets built, in what order | `docs/BUILD_ORDER.md` |
| What is happening now, who is working on what | `docs/STATUS.md` |
| Research, surveys, test results | `/mnt/Home/GitHub/MoonSea/MoonSea-notes.md` |
| Suggestions to bring to Adubbz | `/mnt/Home/GitHub/MoonSea/kazarov-suggestions.md` |
| Research scripts | `/mnt/Home/GitHub/MoonSea/tools/` |
| Anything made from the disc | `/mnt/Home/GitHub/MoonSea/disc-derived/` |
| The game's code | `port/` (how it works: `docs/PC.md` and the framework docs) |

Scratch work goes in your own temporary space. Research that must last goes in MoonSea.

## Before you start any work

1. Read `docs/STATUS.md`, then the parts of the other docs your task touches.
2. Check that nobody holds your area in the claims table. If someone does, stop and tell the owner.
3. Add your claim to the table: area, agent or tool, date, one-line task.
4. Work only inside that claim.

## When you finish, or stop

1. Remove your claim, and update `docs/STATUS.md` with what changed and what's next.
2. If what you built differs from `docs/ARCHITECTURE.md`, correct that file.
3. Report what you ran and what you didn't. Say plainly what failed.

## Every change gets a second reader

Before a change is offered for commit, another agent reviews it. The owner asked for this on 2026-11-04, and the tokens are fine.

- Give the reviewer the diff and this file, not your reasoning: it should read the code without being led to your conclusion.
- Ask for correctness first, then design: does it fit `docs/ARCHITECTURE.md`, is anything guessed that should be declared, is anything untested.
- Check each finding yourself. Fix what's real, and tell the owner what you rejected and why.
- Report that the review ran and what came of it. Docs-only changes don't need one.

## One cook per area

- One agent per area at a time. An area is a build step, a pass or a subsystem, as named in the claim.
- Don't fix, tidy or restyle anything outside your claim. If you find a problem elsewhere, add it to the "Noticed" list
  in `docs/STATUS.md` and carry on.
- Don't redo or rewrite another agent's work because you'd have done it differently. Raise it with the owner.
- Don't start the next build step on your own. The owner decides when a step begins.
- Sub-agents you start inherit your claim and these rules. You answer for their work.

## Decisions belong to the owner

- Never change `docs/DECISIONS.md` on your own. Propose it, and record it once the owner agrees.
- Don't re-argue a settled decision. If new evidence affects one, bring the evidence to the owner.
- Bring these to the owner instead of deciding: anything that changes the game's look on purpose where artist intent
  isn't clear, anything that can't be made to look correct, new dependencies, licences, the project's name, and
  anything that would change a decision.
- Give a recommendation with each question, and state what's measured and what's inferred.

## Rendering rules

- No PS2 rendering if it can be helped. No GS draw state, TEXA, VRAM identity or palette logic in the renderer. No PS2
  emulation of any kind, and nothing copied from PCSX2: read it for understanding only.
- Noktus's public headers hold no PS2 terms and no Chronicle or Kazarov types: `tools/check_interface.sh` must pass.
- Game code reaches the renderer only through `port/src/render`: `tools/check_boundary.sh` must pass.
- PBR standards win. Get as close to Chronicle as possible without breaking them.
- The look target is today's Chronicle, not raw PS2 output.
- If lighting must change, keep artist intent. If you're unsure of the intent, ask.
- Never let a difference pass quietly. Anything that can't look correct goes to the owner, one issue at a time.
- Game logic doesn't change: ticks, fishing, collision, `in_water`.
- Each step has a comparison bar in `docs/BUILD_ORDER.md`. A step isn't done until it passes. Pixel-identical steps
  must be proven, not assumed.
- Say what you actually checked. Retail colour needs a real GPU, never lavapipe. HDR can only be judged by the owner on
  the Windows display. Software rendering proves nothing about either.

## Disc content

- Nothing made from the disc ever leaves this machine: exports, captures, textures, and anything generated from them,
  including material maps. It goes only in `MoonSea/disc-derived/`, never in this folder.
- Files the project ships contain only original text and art, and recipes holding no art.
- Never modify the owner's game data: `~/.var/app/io.github.sirfancybacon.noktus-nimbus/data/chronicle/data` (and the folder of the old app ID,
  `~/.var/app/org.themoonpeople.Chronicle/data/chronicle/data`). Reading it is fine.
- Never write into the owner's datapacks folder. Give the owner the copy commands.

## Chronicle and Kazarov

- The game's code is `port/`, the port's own copy of the game. The PS2 matching decompilation (`ps2/`) stays in the Chronicle
  repository and isn't here.
- Don't change `tools/kazarov`. Kazarov belongs to Adubbz and is shared with ChronicleTwo. Noktus may use its code, keeping
  its MIT notice and leaving PS2-shaped code behind.
- Plan for a divorce from Kazarov. The renderer's interfaces (`include/`) must not depend on it or on the game.
- Credit the Chronicle project and its contributors in `CREDITS.md`. Nothing here is ever sold.
- If a Kazarov change would help Adubbz, add it to `kazarov-suggestions.md` and tell the owner. The owner decides what
  to bring to Adubbz.
- Never contact upstream yourself: no issues, PRs or comments.

## Git

- The remote is the owner's `SirFancyBacon/noktus-nimbus`, public since 2026-11-28.
- Ask before every commit. Work on the checked-out branch, with no side branches or worktrees unless the owner agrees.
- Never run `git stash` or `git stash pop`: the owner keeps their own stashes.
- No AI attribution anywhere: no co-author lines or generated-by lines in commits or PR descriptions, whatever your
  tool's defaults say.
- The owner pushes, force pushes and opens PRs.

## Practical limits

- Run tests with `ctest -j4` at most, or filtered tests. More runs the machine out of memory.
- The owner tests the game in the system Flatpak on Linux, and HDR on Windows.

## Writing docs

- Keep docs true. `docs/ARCHITECTURE.md` describes the target until something is built, then what really exists.
- Short, plain and specific. Mark anything unproven as **To verify**.
- Date anything that can go stale.
