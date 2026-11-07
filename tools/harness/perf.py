#!/usr/bin/env python3
"""Measures tick times for every scene from a Release build, one scene at a time. Run inside sdk.sh; see README.md."""
import argparse, json, os, re, shutil, subprocess, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
LINE = re.compile(r"^perf [\d.]+s mode \d+ target \d+x\d+: ticks (\d+) .*? work ([\d.]+)/([\d.]+) render ([\d.]+)/([\d.]+) .*? gpu canon ([\d.]+)/([\d.]+)")
SETTLE = 6000  # ticks past the scene's own frame: at a thousand a second the log needs seconds to say anything


def measure(scene, build, work, size):
    save = work / "save" / scene["name"]
    args = [str(build / "darkcloud"), "--offscreen", "--fast-load", "--perf-log", "--data", os.environ["DC_DATA"],
            "--save", str(save), "--seed-save", str(work / "seed"), "--width", str(size[0]), "--height", str(size[1]),
            "--frames", str(scene["frames"] + SETTLE)] + scene.get("args", [])
    if "input" in scene:
        args += ["--input", str(HERE / "inputs" / scene["input"])]
    run = subprocess.run(args, capture_output=True, text=True, timeout=300, env={**os.environ, "DC_AUDIO": "off", "DC_RENDERER": "kazarov"}, cwd=build)
    log = run.stdout + run.stderr
    if "Vulkan: using NVIDIA" not in log and "llvmpipe" in log:
        raise SystemExit("not on a real GPU")
    # The first line holds the loading.
    rows = [[float(x) for x in m.groups()] for m in map(LINE.match, log.splitlines()) if m][1:]
    ticks = sum(r[0] for r in rows)
    if not ticks:
        return None
    mean = lambda i: round(sum(r[i] * r[0] for r in rows) / ticks, 3)
    return {"ticks": int(ticks), "game_ms": mean(1), "render_ms": mean(3), "gpu_ms": mean(5),
            "game_max_ms": max(r[2] for r in rows), "gpu_max_ms": max(r[6] for r in rows)}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--size", nargs=2, type=int, default=[1920, 1080])
    options = parser.parse_args()
    scenes = json.loads((HERE / "scenes.json").read_text())["scenes"]
    results = {}
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        shutil.copytree(Path(os.environ["DC_SAVE_SOURCE"]) / "saves", work / "seed" / "saves")
        (work / "seed" / "config.json").write_text((HERE / "config.json").read_text())
        for scene in scenes:
            results[scene["name"]] = measure(scene, options.build.resolve(), work, options.size)
    options.out.write_text(json.dumps({"size": options.size, "scenes": results}, indent=1))


if __name__ == "__main__":
    main()
