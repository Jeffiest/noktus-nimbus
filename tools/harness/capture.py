#!/usr/bin/env python3
"""Captures every scene in scenes.json with one build. Run inside sdk.sh; see README.md."""
import argparse, json, os, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
MIRROR = False
MOMENT = None
MOTION = False
RENDERER = "noktus"
SETTINGS = {}


def fixture(work):
    """A copy of the saves alone, so no scene can touch the real ones and the owner's settings can't reach a capture."""
    seed = work / "seed"
    shutil.copytree(Path(os.environ["DC_SAVE_SOURCE"]) / "saves", seed / "saves")
    config = json.loads((HERE / "config.json").read_text())
    for section, values in SETTINGS.items():  # by section, so --settings' video keys don't drop config.json's
        config[section] = {**config.get(section, {}), **values} if isinstance(values, dict) and isinstance(config.get(section), dict) else values
    (seed / "config.json").write_text(json.dumps(config))
    return seed


def capture(scene, build, out, seed, work, size):
    name = scene["name"]
    save = work / "save" / name
    shot = out / f"{name}.png"
    for old in out.glob(f"{name}.*"):  # a folder used twice mustn't compare this run with the last
        old.unlink()
    args = [str(build / "darkcloud"), "--offscreen", "--fast-load", "--data", os.environ["DC_DATA"],
            "--save", str(save), "--seed-save", str(seed), "--width", str(size[0]), "--height", str(size[1]),
            "--frames", str(scene["frames"]), "--screenshot", str(shot)] + scene.get("args", [])
    if "input" in scene:
        args += ["--input", str(HERE / "inputs" / scene["input"])]
    started = time.time()
    extra = {"DC_NOKTUS_MIRROR": str(out / f"{name}.noktus.png"), "DC_NOKTUS_DEPTH_PROBE": "1"} if MIRROR else {}
    extra["DC_RENDERER"] = RENDERER
    if MOMENT is not None:
        extra["DC_NOKTUS_MOMENT"] = str(MOMENT)
    if MOTION:
        extra["DC_NOKTUS_MOTION"] = "1"
        extra["DC_NOKTUS_MOTION_OUT"] = str(out / name)
    run = subprocess.run(args, capture_output=True, text=True, timeout=600,
                         env={**os.environ, "DC_AUDIO": "off", "DC_PASS_TRACE": str(out / f"{name}.passes.json"), **extra}, cwd=build)
    log = run.stdout + run.stderr
    named = [line.split("drawing on ", 1)[1].split(", window:", 1)[0] for line in log.splitlines() if line.startswith("noktus: drawing on ")]
    named += [line.split("using ", 1)[1] for line in log.splitlines() if line.startswith("Vulkan: using ")]
    device = named[0] if named else "unknown"
    # A software device gives no error, only wrong colour.
    real_gpu = bool(named) and not any("llvmpipe" in name or "lavapipe" in name for name in named)
    result = {"name": name, "renderer": RENDERER, "status": run.returncode, "seconds": round(time.time() - started, 1),
              "saved": shot.exists() and real_gpu, "device": device}
    if run.returncode != 0 or not result["saved"]:
        result["log"] = log[-1500:]
    for line in log.splitlines():
        if line.startswith("noktus depth:"):
            result["depth"] = line
        if line.startswith("noktus mirror:"):
            result["mirror"] = line
            # A draw the renderer had no room for is a difference, whatever the picture shows.
            result["saved"] = result["saved"] and ", 0 dropped" in line
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--only", nargs="*")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--renderer", choices=["noktus", "kazarov"], default="noktus", help="what draws the scene, as <scene>.png")
    parser.add_argument("--mirror", action="store_true", help="also write the picture DC_NOKTUS_MIRROR writes, as <scene>.noktus.png. With --renderer kazarov, Noktus draws alongside, for mirror.py")
    parser.add_argument("--moment", type=float, help="with --mirror, also write the last tick drawn that far from the one before, for between.py with --renderer kazarov")
    parser.add_argument("--size", help="a window size other than the scenes', as WIDTHxHEIGHT")
    parser.add_argument("--settings", default="{}", help="settings as JSON, laid over config.json")
    parser.add_argument("--motion", action="store_true", help="with motion written, also each scene's last tick halfway and at its end, and the second's motion, for motion.py")
    options = parser.parse_args()
    global MIRROR, MOMENT, MOTION, RENDERER, SETTINGS
    MOTION = options.motion
    MIRROR = options.mirror
    RENDERER = options.renderer
    MOMENT = options.moment
    SETTINGS = json.loads(options.settings)
    manifest = json.loads((HERE / "scenes.json").read_text())
    if options.size:
        manifest["size"] = [int(side) for side in options.size.split("x")]
    scenes = [s for s in manifest["scenes"] if not options.only or s["name"] in options.only]
    options.out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=options.out, prefix=".work") as temp:
        work = Path(temp)
        seed = fixture(work)
        with ThreadPoolExecutor(options.jobs) as pool:
            results = list(pool.map(lambda s: capture(s, options.build.resolve(), options.out.resolve(), seed, work, manifest["size"]), scenes))
    (options.out / "capture.json").write_text(json.dumps(results, indent=1))
    failed = [r for r in results if r["status"] != 0 or not r["saved"]]
    for r in results:
        print(f'{"FAIL" if r in failed else "ok  "} {r["name"]} {r["seconds"]}s status {r["status"]} on {r["device"]}')
        if r in failed:
            print(r.get("log", ""))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
