#!/usr/bin/env python3
"""Plans a release for .github/workflows/release.yml: what version it is, whether to build it, and which old nightlies to delete.

  plan.py --releases <GitHub's releases, as JSON> --commit <commit> --date <YYYYMMDD> [--version <version>] [--force]

Without --version it's a nightly (docs/BUILDING.md, "Versions"): after the full release X.Y.Z it's X.Y.(Z+1)-nightly.<date>, after a
pre-release tag T it's T.nightly.<date>, so it sorts after the release it was built after and before the next. Before any release the base
is 0.0.0. It isn't built when the newest nightly was built from the same commit, unless --force. With --version it's a release of
that version, made as a draft for the owner to check its notes and publish: a pre-release if it has a pre-release part (-rc.N) and a full
release came before it, so that release candidates are Stable's until the first full release. Writes key=value lines for GitHub's step
outputs.

  plan.py --test  runs its own cases."""

import argparse
import json
import re
import sys

KEEP_NIGHTLIES = 14
# Anchored to the publish step's own line: the notes above it come from CHANGELOG.md, whose words could name a commit. Nightlies from before
# Chronicle joined this repository say "Built from Chronicle <its commit>", which no commit here matches.
BUILT_FROM = re.compile(r"^Built from (?:Chronicle )?([0-9a-f]{40})", re.MULTILINE)


def parse(tag):
    """A tag's version as (numbers, pre-release parts), or None if it isn't one. A leading v is allowed, build data after + ignored."""
    text = tag[1:] if tag[:1] in ("v", "V") else tag
    text = text.split("+", 1)[0]
    core, _, pre = text.partition("-")
    numbers = core.split(".")
    if not numbers or any(not n.isdigit() or len(n) > 9 for n in numbers):
        return None
    parts = pre.split(".") if pre else []
    if any(not p or not re.fullmatch(r"[0-9A-Za-z-]+", p) for p in parts):
        return None
    return [int(n) for n in numbers], parts


def key(version):
    """Semantic versioning's order, as the launcher compares (launcher/update.cpp)."""
    numbers, pre = version
    numbers = numbers + [0] * (3 - len(numbers))
    if not pre:
        return (numbers, 1, [])
    ordered = [(0, int(p), "") if p.isdigit() else (1, 0, p) for p in pre]
    return (numbers, 0, ordered)


def text(version):
    numbers, pre = version
    return ".".join(map(str, numbers)) + ("-" + ".".join(pre) if pre else "")


def is_nightly(version):
    return any(p.lower() == "nightly" for p in version[1])


def plan(releases, commit, date, version=None, force=False):
    known = []  # (version, release) for each release with a readable version
    for release in releases:
        parsed = parse(release.get("tag_name", ""))
        if parsed:
            known.append((parsed, release))
    tags = {release.get("tag_name") for release in releases}
    out = {"commit": commit}

    if version:
        parsed = parse(version)
        if not parsed:
            raise SystemExit(f"plan: {version} isn't a version (X.Y.Z, or X.Y.Z-rc.N)")
        if is_nightly(parsed):
            raise SystemExit("plan: nightly versions are made by the schedule, not by hand")
        tag = "v" + text(parsed)
        if tag in tags:
            raise SystemExit(f"plan: {tag} is released already")
        # Before the first full release, its candidates are the release Stable players follow (the owner's call); after it, a version
        # with a pre-release part (1.1.0-rc.1) is a pre-release.
        released = any(not v[0][1] and not v[1].get("draft") for v in known)
        out.update(build="true", kind="release", version=text(parsed), tag=tag, prerelease="true" if parsed[1] and released else "false",
                   draft="true", prune="")
        return out

    nightlies = sorted((v for v in known if is_nightly(v[0]) and not v[1].get("draft")), key=lambda v: key(v[0]), reverse=True)
    if nightlies and not force:
        match = BUILT_FROM.search(nightlies[0][1].get("body") or "")
        if match and match.group(1) == commit:
            out.update(build="false", reason=f"the newest nightly, {nightlies[0][1]['tag_name']}, is of this commit already")
            return out

    bases = sorted((v for v in known if not is_nightly(v[0]) and not v[1].get("draft")), key=lambda v: key(v[0]), reverse=True)
    base = bases[0][0] if bases else ([0, 0, 0], [])
    numbers, pre = base
    if pre:
        made = (numbers, pre + ["nightly", date])
    else:
        numbers = numbers + [0] * (3 - len(numbers))
        made = (numbers[:2] + [numbers[2] + 1] + numbers[3:], ["nightly", date])
    # A second nightly the same day: .2, .3 after the date, which sort after it.
    candidate = made
    count = 1
    while "v" + text(candidate) in tags:
        count += 1
        candidate = (made[0], made[1] + [str(count)])
    tag = "v" + text(candidate)
    # The nightly made now counts among those kept.
    prune = [v[1]["tag_name"] for v in nightlies[KEEP_NIGHTLIES - 1:]]
    out.update(build="true", kind="nightly", version=text(candidate), tag=tag, prerelease="true", draft="false", prune=" ".join(prune))
    return out


def test():
    def rel(tag, body="", draft=False):
        return {"tag_name": tag, "body": body, "draft": draft}

    sha = "a" * 40
    other = "b" * 40
    cases = [
        ([], {}, "0.0.1-nightly.20261128"),
        ([rel("v1.0.0")], {}, "1.0.1-nightly.20261128"),
        ([rel("v1.0.0-rc.1")], {}, "1.0.0-rc.1.nightly.20261128"),
        ([rel("v1.0.0"), rel("v1.0.0-rc.1"), rel("v0.9.0")], {}, "1.0.1-nightly.20261128"),
        ([rel("v1.1.0-rc.2"), rel("v1.0.0")], {}, "1.1.0-rc.2.nightly.20261128"),
        ([rel("v1.0.0"), rel("v2.0.0", draft=True)], {}, "1.0.1-nightly.20261128"),
        ([rel("v1.0.0"), rel("v1.0.1-nightly.20261128", f"Built from {other}.")], {}, "1.0.1-nightly.20261128.2"),
        ([rel("v1.0.0"), rel("v1.0.1-nightly.20261127", f"Built from {sha}.")], {}, None),
        ([rel("v1.0.0"), rel("v1.0.1-nightly.20261127", f"Built from {sha}.")], {"force": True}, "1.0.1-nightly.20261128"),
        # The notes before the line, from the changelog, may name another commit: only the line counts.
        ([rel("v1.0.0"), rel("v1.0.1-nightly.20261127", f"See {other} and Built from {other}\n\nBuilt from {sha}.")], {}, None),
        # A nightly from before the merge names Chronicle's commit, and the line's old wording is still read.
        ([rel("v1.0.0"), rel("v1.0.1-nightly.20261127", f"Built from Chronicle {sha} with Noktus {other}.")], {}, None),
        ([rel("latest"), rel("v1.0.0")], {}, "1.0.1-nightly.20261128"),
        ([rel("v1.0.0")], {"version": "1.1.0"}, "1.1.0"),
        ([rel("v1.0.0")], {"version": "v1.1.0-rc.1"}, "1.1.0-rc.1"),
    ]
    failed = 0
    for releases, options, want in cases:
        got = plan(releases, sha, "20261128", **options)
        result = got.get("version") if got["build"] == "true" else None
        if result != want:
            failed += 1
            print(f"FAIL: {[r['tag_name'] for r in releases]} {options}: {result}, wanted {want}")
    # Release candidates are full releases, which Stable follows, until the first full release; nightlies and drafts don't count as one.
    boxes = [
        ([], "1.0.0-rc.2", "false"),
        ([rel("v1.0.0-rc.1"), rel("v1.0.0-rc.1.nightly.20261128")], "1.0.0-rc.2", "false"),
        ([rel("v1.0.0", draft=True)], "1.0.0-rc.2", "false"),
        ([rel("v1.0.0")], "1.1.0-rc.1", "true"),
        ([rel("v1.0.0-rc.2")], "1.0.0", "false"),
    ]
    for releases, version, want in boxes:
        got = plan(releases, sha, "20261128", version=version)["prerelease"]
        if got != want:
            failed += 1
            print(f"FAIL: {version} after {[r['tag_name'] for r in releases]}: prerelease {got}, wanted {want}")
    # Ordering agrees with the launcher's: each sorts after the one before.
    order = ["0.0.1-nightly.20261128", "1.0.0-rc.1", "1.0.0-rc.1.nightly.20261128", "1.0.0-rc.1.nightly.20261129", "1.0.0-rc.2", "1.0.0",
             "1.0.1-nightly.20261128", "1.0.1-nightly.20261128.2", "1.0.1-nightly.20261129", "1.0.1"]
    for a, b in zip(order, order[1:]):
        if not key(parse(a)) < key(parse(b)):
            failed += 1
            print(f"FAIL: {a} should sort before {b}")
    # Pruning: with 20 nightlies, the 7 oldest go, so that 14 remain with the new one.
    many = [rel(f"v0.0.1-nightly.202611{d:02}", f"Built from {other}.") for d in range(1, 21)]
    pruned = plan(many, sha, "20261128")["prune"].split()
    if pruned != [f"v0.0.1-nightly.202611{d:02}" for d in range(7, 0, -1)]:
        failed += 1
        print(f"FAIL: pruned {pruned}")
    for bad in ["1.0.0-nightly.5", "latest", "v1.0.0"]:
        try:
            plan([rel("v1.0.0")], sha, "20261128", version=bad)
            failed += 1
            print(f"FAIL: {bad} accepted as a release version")
        except SystemExit:
            pass
    print(f"plan: {len(cases) + len(boxes) + len(order) + 3} cases, {failed} failed")
    return 1 if failed else 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--releases")
    parser.add_argument("--commit")
    parser.add_argument("--date")
    parser.add_argument("--version", default="")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--test", action="store_true")
    args = parser.parse_args()
    if args.test:
        return test()
    with open(args.releases) as f:
        releases = json.load(f)
    if not re.fullmatch(r"[0-9a-f]{40}", args.commit or "") or not re.fullmatch(r"\d{8}", args.date or ""):
        raise SystemExit("plan: --commit takes a full commit, --date YYYYMMDD")
    for k, v in plan(releases, args.commit, args.date, args.version or None, args.force).items():
        print(f"{k}={v}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
