#!/usr/bin/env python3
"""Release notes from CHANGELOG.md, for .github/workflows/release.yml, and its section for a release.

  changelog.py notes <CHANGELOG.md> [--version <version>]
  changelog.py release <CHANGELOG.md> <version> --date <YYYY-MM-DD>

CHANGELOG.md holds a section per release, newest first, each a "## " heading naming its version, under an "## Unreleased" section for
what's changed since the last one. notes prints a section's body: the version's own for a release, falling back to Unreleased when it has
none (a draft, whose notes are written before publishing), and Unreleased for a nightly. release turns Unreleased into the version's
section, dated, under a new empty Unreleased: run before a release is built, and committed with the pin moved.

  changelog.py --test  runs its own cases."""

import argparse
import re
import sys

UNRELEASED = "Unreleased"
HEADING = re.compile(r"^## +(\S+)")


def sections(text):
    """The file's sections as (name, heading line index, end line index), in order; what's before the first is the preamble."""
    lines = text.split("\n")
    starts = [(i, m.group(1)) for i, line in enumerate(lines) if (m := HEADING.match(line))]
    return [(name, start, starts[n + 1][0] if n + 1 < len(starts) else len(lines)) for n, (start, name) in enumerate(starts)], lines


def body(text, name):
    """A section's body, trimmed, or None if there's no such section."""
    found, lines = sections(text)
    for section, start, end in found:
        if section.lstrip("vV") == name.lstrip("vV"):
            return "\n".join(lines[start + 1:end]).strip()
    return None


def notes(text, version=None):
    """What a release's notes say of its changes: its own section, or Unreleased."""
    if version:
        own = body(text, version)
        if own:
            return own
    unreleased = body(text, UNRELEASED)
    return unreleased or "No changes noted."


def release(text, version, date):
    """The file with Unreleased made the version's section, dated, under a new empty Unreleased."""
    if not re.fullmatch(r"\d{4}-\d{2}-\d{2}", date):
        raise SystemExit("changelog: --date takes YYYY-MM-DD")
    if body(text, version) is not None:
        raise SystemExit(f"changelog: {version} already has a section")
    found, lines = sections(text)
    unreleased = [(start, end) for name, start, end in found if name == UNRELEASED]
    if not unreleased:
        raise SystemExit("changelog: no Unreleased section")
    start, end = unreleased[0]
    if not "\n".join(lines[start + 1:end]).strip():
        raise SystemExit("changelog: Unreleased is empty, so the release would say nothing")
    lines[start:start + 1] = [f"## {UNRELEASED}", "", f"## {version} ({date})"]
    return "\n".join(lines)


def test():
    sample = "# Changelog\n\nIntro.\n\n## Unreleased\n\n### Fixed\n\n- A.\n\n## 1.0.0-rc.1 (2026-11-28)\n\n- First.\n"
    failed = 0
    cases = 0

    def check(what, got, want):
        nonlocal failed, cases
        cases += 1
        if got != want:
            failed += 1
            print(f"FAIL: {what}: {got!r}, wanted {want!r}")

    check("nightly", notes(sample), "### Fixed\n\n- A.")
    check("a release with its section", notes(sample, "1.0.0-rc.1"), "- First.")
    check("a release with a v", notes(sample, "v1.0.0-rc.1"), "- First.")
    check("a release without one", notes(sample, "1.0.0-rc.2"), "### Fixed\n\n- A.")
    check("an empty Unreleased", notes("## Unreleased\n\n## 1.0.0\n\n- B.\n"), "No changes noted.")
    released = release(sample, "1.0.0-rc.2", "2026-11-30")
    check("released: its section", notes(released, "1.0.0-rc.2"), "### Fixed\n\n- A.")
    check("released: Unreleased emptied", body(released, UNRELEASED), "")
    check("released: the one before kept", notes(released, "1.0.0-rc.1"), "- First.")
    check("released: order", [name for name, _, _ in sections(released)[0]], [UNRELEASED, "1.0.0-rc.2", "1.0.0-rc.1"])
    for what, args in [("twice", (released, "1.0.0-rc.2", "2026-11-30")), ("empty", (released, "1.0.0", "2026-11-30")),
                       ("bad date", (sample, "1.0.0", "30.11.2026")), ("no Unreleased", ("## 1.0.0\n\n- B.\n", "1.0.1", "2026-11-30"))]:
        cases += 1
        try:
            release(*args)
            failed += 1
            print(f"FAIL: release {what} accepted")
        except SystemExit:
            pass
    print(f"changelog: {cases} cases, {failed} failed")
    return 1 if failed else 0


def main():
    if sys.argv[1:] == ["--test"]:
        return test()
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="command", required=True)
    notes_args = commands.add_parser("notes")
    notes_args.add_argument("file")
    notes_args.add_argument("--version", default="")
    release_args = commands.add_parser("release")
    release_args.add_argument("file")
    release_args.add_argument("version")
    release_args.add_argument("--date", required=True)
    args = parser.parse_args()
    with open(args.file, encoding="utf-8") as f:
        text = f.read()
    if args.command == "notes":
        print(notes(text, args.version or None))
    else:
        with open(args.file, "w", encoding="utf-8") as f:
            f.write(release(text, args.version, args.date))
    return 0


if __name__ == "__main__":
    sys.exit(main())
