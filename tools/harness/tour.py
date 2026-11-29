#!/usr/bin/env python3
"""Tours the game ahead of a playthrough: every floor of the first six dungeons through the debug floor select, the back side of each
that has one, the Demon Shaft every 20 floors, every town at four times of day, every town sub map, every interior, and every scene in
scenes.json. Each stop is checked for a crash, a game assertion, a file the game couldn't open, a script call it doesn't know, a draw the
renderer skipped, dropped or sent elsewhere, a draw outside the passes' count, and, in the report, a picture that came out black. See
README.md, "Tour".

  sdk.sh "python3 tour.py run --build <build> --out <folder> [--only REGEX] [--jobs 4]"
  python3 tour.py report <folder>     on the host: tour.md, and a contact sheet per group in sheets/

Captures are disc-derived, so the folder belongs in MoonSea/disc-derived/runs/."""
import argparse, json, os, re, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True  # no __pycache__ beside the harness
from capture import fixture  # noqa: E402  the same frozen saves and settings as the scenes

# Floors each dungeon's floor select lists, and those the scripts build from a fixed map, which have no back side (Chronicle's
# port/src/dungeon/limits.cpp, kFixedMapFloors), counted from 1 here as the floor select counts them.
FLOORS = [15, 17, 18, 18, 15, 25]
FIXED_MAPS = [{4, 8, 15}, {9, 17}, {9, 18}, {9, 18}, {8, 15}, {25}]
SHAFT_FLOORS = [1, 20, 40, 60, 80, 100]
# The towns as the scenes reach them (e01 to e05; Matataki from the saves' autosave, as edit:1 has none of its houses built), and each one's
# interiors, by their folders in gedit/eNN/in.
TOWNS = {1: "e01", 2: "autosave", 3: "e03", 4: "e04", 5: "edit:4"}
HOURS = [7, 12, 18, 23]
INTERIORS = {
    1: ["i01h01", "i01h011", "i01h02", "i01h03", "i01h04", "i01h05", "i01h051", "i01h06", "i01h07", "i01h10", "i01h11"],
    2: ["i02c09", "i02c15", "i02c16", "i02h01", "i02h02", "i02h03", "i02h04", "i02h05", "i02h06", "i02h07", "i02h08", "i02h10"],  # e02/in/i03h02 is a stray file
    3: ["i03h04", "i03h05", "i03h06", "i03h07", "i03h08", "i03h081", "i03h09", "i03h10"],
    4: ["i04h01", "i04h02", "i04h03", "i04h04", "i04h05", "i04h06", "i04h08", "i04h09"],
    5: ["i05h01", "i05h04"],
}
# The town sub maps, by their folders (gedit/sNN), which the town loads as map NN + 10 (EditInit): --jump edit:<NN + 10>. The disc's s21
# and s22 are empty.
SUB_MAPS = [1, 3, 4, 9, *range(11, 18), *range(23, 52), *range(76, 89), *range(90, 100)]

# What a log says when something went wrong. Each is a finding; the report lists every line, so a new kind shows up too.
FINDINGS = [
    ("crash", re.compile(r"crash:|Segmentation fault|Aborted|PS2_UNIMPLEMENTED|unimplemented", re.I)),
    ("assertion", re.compile(r"assertion failed|Assertion")),
    ("file", re.compile(r"File open error|can't open|cannot open|not found:|no such file", re.I)),
    ("script", re.compile(r"not found ext|illegal function call")),
    ("vulkan", re.compile(r"VUID-|validation error|VK_ERROR", re.I)),
    # A back side the tour expected and the floor hasn't: the stop shows the front under a _back name.
    ("hook", re.compile(r"--dungeon-ura: (this floor has no back side|already on the back side)")),
    # A monster a floor asked for that its list didn't load (Chronicle's SetupViewMonstor guard).
    ("monsters", re.compile(r"^monsters: ")),
]
# Paletted pictures, made as they're first drawn, are no fault, so only the first three counts are.
MIRROR = re.compile(r"noktus mirror: \d+ drawn, (\d+) skipped for a texture it lacks, (\d+) to other targets, (\d+) dropped")


def floor_input(path, floor):
    """The debug floor select: unlock every floor (R1 with Select and L2 held), to the top (Left jumps five), down to the floor, then
    Cross every second through the floor's start, its questions and its events. Returns the frame the presses end on."""
    lines = ["0", "300 select l2", "306 select l2 r1", "312"]
    frame = 320
    for _ in range(6):
        lines += [f"{frame} left", f"{frame + 3}"]
        frame += 6
    for _ in range(floor - 1):
        lines += [f"{frame} down", f"{frame + 3}"]
        frame += 6
    for press in range(20):
        lines += [f"{frame + 40 + 60 * press} cross", f"{frame + 46 + 60 * press}"]
    path.write_text("\n".join(lines) + "\n")
    return frame + 46 + 60 * 19


def stops(inputs):
    """Every stop: a name, its group, the game's arguments, its frames, and its input script if any."""
    out = []
    for dungeon, count in enumerate(FLOORS + [None]):
        floors = SHAFT_FLOORS if count is None else range(1, count + 1)
        for floor in floors:
            script = inputs / f"floor_{floor}.txt"
            last = floor_input(script, floor)
            base = ["--jump", "autosave", "--town-dungeon", str(dungeon)]
            out.append({"name": f"d{dungeon}_f{floor:03}", "group": f"dungeon{dungeon}", "args": base, "frames": last + 200, "input": script})
            if count is not None and floor not in FIXED_MAPS[dungeon]:
                out.append({"name": f"d{dungeon}_f{floor:03}_back", "group": f"dungeon{dungeon}_back", "args": base + ["--dungeon-ura"],
                            "frames": last + 400, "input": script})
    for town, jump in TOWNS.items():
        settle = 1000 if jump == "e03" else 240  # Queens takes until about frame 1,000 to settle into a time (README, "Scenes")
        for hour in HOURS:
            out.append({"name": f"e{town:02}_h{hour:02}", "group": "towns", "args": ["--jump", jump, "--town-clock", str(hour)], "frames": settle})
        for interior in INTERIORS[town]:
            out.append({"name": f"e{town:02}_{interior}", "group": "interiors", "args": ["--jump", jump, "--town-interior", interior],
                        "frames": settle + 460})
    for sub in SUB_MAPS:
        out.append({"name": f"s{sub:02}", "group": "sub_maps", "args": ["--jump", f"edit:{sub + 10}"], "frames": 300})
    for scene in json.loads((HERE / "scenes.json").read_text())["scenes"]:
        out.append({"name": f"scene_{scene['name']}", "group": "scenes", "args": scene.get("args", []), "frames": scene["frames"],
                    **({"input": HERE / "inputs" / scene["input"]} if "input" in scene else {})})
    return out


def visit(stop, build, out, seed, work):
    name = stop["name"]
    shot = out / f"{name}.png"
    for old in out.glob(f"{name}.*"):
        old.unlink()
    args = [str(build / "darkcloud"), "--offscreen", "--fast-load", "--data", os.environ["DC_DATA"], "--save", str(work / "save" / name),
            "--seed-save", str(seed), "--width", "1280", "--height", "720", "--frames", str(stop["frames"]), "--screenshot", str(shot), *stop["args"]]
    if "input" in stop:
        args += ["--input", str(stop["input"])]
    started = time.time()
    try:
        run = subprocess.run(args, capture_output=True, text=True, errors="replace", timeout=900, cwd=build,
                             env={**os.environ, "DC_AUDIO": "off", "DC_PASS_TRACE": str(out / f"{name}.passes.json")})
        log, status = run.stdout + run.stderr, run.returncode
    except subprocess.TimeoutExpired as expired:
        log, status = (expired.stdout or b"").decode(errors="replace") + (expired.stderr or b"").decode(errors="replace"), "timeout"
    (out / f"{name}.log").write_text(log)
    findings = []
    if status != 0:
        findings.append(("exit", f"status {status}" + (f" ({-status}, a signal)" if isinstance(status, int) and status < 0 else "")))
    for line in log.splitlines():
        for kind, pattern in FINDINGS:
            if pattern.search(line):
                findings.append((kind, line.strip()[:200]))
                break
        if (mirror := MIRROR.search(line)) and any(int(count) for count in mirror.groups()):
            findings.append(("renderer", line.strip()[:200]))
    trace = out / f"{name}.passes.json"
    if trace.exists():
        passes = json.loads(trace.read_text())
        bad = {key: passes.get(key, 0) for key in ("mismatched_ticks", "unnamed", "layer_wrong", "copy_unsaid", "noktus_differing", "steps_differing")}
        if any(bad.values()):
            findings.append(("passes", ", ".join(f"{key} {value}" for key, value in bad.items() if value)))
    if not shot.exists():
        findings.append(("picture", "no screenshot"))
    return {"name": name, "group": stop["group"], "args": stop["args"], "status": status, "seconds": round(time.time() - started, 1),
            "findings": findings}


def run(options):
    if not os.environ.get("DC_DATA"):
        raise SystemExit("tour: DC_DATA isn't set; run inside sdk.sh, which sets it to the game data")
    options.out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=options.out, prefix=".work") as temp:
        work = Path(temp)
        inputs = work / "inputs"
        inputs.mkdir()
        chosen = [stop for stop in stops(inputs) if not options.only or re.search(options.only, stop["name"])]
        seed = fixture(work)
        build = options.build.resolve()
        print(f"tour: {len(chosen)} stops", flush=True)
        done = []

        def one(stop):
            result = visit(stop, build, options.out.resolve(), seed, work)
            done.append(result)
            print(f'{len(done):4}/{len(chosen)} {"ok  " if not result["findings"] else "FIND"} {result["name"]} {result["seconds"]}s', flush=True)
            return result

        with ThreadPoolExecutor(options.jobs) as pool:
            results = list(pool.map(one, chosen))
    previous = options.out / "tour.json"
    if options.only and previous.exists():  # a partial run updates the stops it ran
        kept = {r["name"]: r for r in json.loads(previous.read_text())}
        kept.update({r["name"]: r for r in results})
        results = list(kept.values())
    previous.write_text(json.dumps(results, indent=1))
    found = [r for r in results if r["findings"]]
    print(f"tour: {len(results)} stops, {len(found)} with findings")
    return 1 if found else 0


def report(folder):
    from PIL import Image, ImageDraw, ImageStat
    results = json.loads((folder / "tour.json").read_text())
    for result in results:
        shot = folder / f"{result['name']}.png"
        if shot.exists():
            with Image.open(shot) as picture:
                grey = picture.convert("L")
                mean = ImageStat.Stat(grey).mean[0]
                low, high = grey.getextrema()
            result["brightness"] = round(mean, 1)
            # A black or one-colour picture: a stop that never drew its scene. Event stages are dark sets with Toan alone lit, so it's
            # nothing lit anywhere that counts, not darkness.
            if high - low < 12:
                result["findings"].append(["picture", f"every pixel between {low} and {high}: black or one colour"])
    sheets = folder / "sheets"
    sheets.mkdir(exist_ok=True)
    groups = {}
    for result in results:
        groups.setdefault(result["group"], []).append(result)
    for group, members in groups.items():
        members.sort(key=lambda r: r["name"])
        columns, width, height = 6, 320, 180
        sheet = Image.new("RGB", (columns * width, ((len(members) + columns - 1) // columns) * (height + 16)), (24, 24, 24))
        pen = ImageDraw.Draw(sheet)
        for index, result in enumerate(members):
            x, y = (index % columns) * width, (index // columns) * (height + 16)
            shot = folder / f"{result['name']}.png"
            if shot.exists():
                with Image.open(shot) as picture:
                    sheet.paste(picture.convert("RGB").resize((width, height)), (x, y + 16))
            pen.text((x + 4, y + 2), result["name"] + ("  !" if result["findings"] else ""), fill=(255, 120, 120) if result["findings"] else (220, 220, 220))
        sheet.save(sheets / f"{group}.png")
    lines = ["# Tour", "", f"{len(results)} stops, {sum(1 for r in results if r['findings'])} with findings. Contact sheets in `sheets/`.", ""]
    kinds = {}
    for result in results:
        for kind, text in result["findings"]:
            kinds.setdefault((kind, re.sub(r"\d+", "N", text)), []).append(result["name"])
    lines += ["## Findings by kind", ""]
    for (kind, text), names in sorted(kinds.items(), key=lambda item: (-len(item[1]), item[0])):
        lines.append(f"- **{kind}** ({len(names)}): `{text}`: {', '.join(sorted(names)[:12])}{' and more' if len(names) > 12 else ''}")
    lines += ["", "## Stops", "", "| stop | status | seconds | brightness | findings |", "|---|---|---|---|---|"]
    for result in sorted(results, key=lambda r: r["name"]):
        found = "; ".join(f"{kind}: {text}" for kind, text in result["findings"][:3]).replace("|", "/")
        lines.append(f"| {result['name']} | {result['status']} | {result['seconds']} | {result.get('brightness', '')} | {found} |")
    (folder / "tour.md").write_text("\n".join(lines) + "\n")
    print(f"tour: {folder / 'tour.md'}")


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="command", required=True)
    run_args = commands.add_parser("run")
    run_args.add_argument("--build", required=True, type=Path)
    run_args.add_argument("--out", required=True, type=Path)
    run_args.add_argument("--only", help="a regular expression the stops' names are searched with")
    run_args.add_argument("--jobs", type=int, default=4)
    report_args = commands.add_parser("report")
    report_args.add_argument("folder", type=Path)
    options = parser.parse_args()
    if options.command == "run":
        return run(options)
    report(options.folder)
    return 0


if __name__ == "__main__":
    sys.exit(main())
