#!/usr/bin/env python3
"""Small helpers for keeping Tatools releases consistent. Standard library only.

Usage:
  python Scripts/repo_tools.py check [--tag v2.1.0]   Validate the repo (CI runs this on every push).
  python Scripts/repo_tools.py bump 2.2.0             Set the plugin version and add a CHANGELOG entry.
  python Scripts/repo_tools.py notes 2.1.0            Print the CHANGELOG section for a version.
  python Scripts/repo_tools.py engines                Print the engine list as JSON (for the CI matrix).
"""
from __future__ import annotations

import argparse
import datetime
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
UPLUGIN = ROOT / "ThreepeatAnimTools.uplugin"
CHANGELOG = ROOT / "CHANGELOG.md"
ENGINES = ROOT / "Scripts" / "engines.json"

SEMVER = re.compile(r"^(\d+)\.(\d+)\.(\d+)$")
ENGINE = re.compile(r"^5\.\d+$")
# Paths that are build output and must never be committed.
FORBIDDEN_PREFIXES = ("Binaries/", "Intermediate/", "Saved/", "DerivedDataCache/", "Build/")


def version_code(version: str) -> int:
    """2.1.0 -> 20100. The integer "Version" field in the .uplugin must only ever increase."""
    m = SEMVER.match(version)
    if not m:
        raise ValueError(f"'{version}' is not a MAJOR.MINOR.PATCH version")
    major, minor, patch = (int(x) for x in m.groups())
    if minor > 99 or patch > 99:
        raise ValueError("minor and patch must be below 100")
    return major * 10000 + minor * 100 + patch


def load_uplugin() -> dict:
    # .uplugin files may start with a UTF-8 BOM when saved from Visual Studio.
    return json.loads(UPLUGIN.read_text(encoding="utf-8-sig"))


def load_engines() -> list[str]:
    return json.loads(ENGINES.read_text(encoding="utf-8"))["engines"]


def changelog_section(version: str) -> str | None:
    if not CHANGELOG.exists():
        return None
    text = CHANGELOG.read_text(encoding="utf-8")
    m = re.search(rf"^## \[{re.escape(version)}\][^\n]*\n(.*?)(?=^## \[|\Z)", text, re.M | re.S)
    return m.group(1).strip() if m else None


def cmd_check(args: argparse.Namespace) -> int:
    errors: list[str] = []

    try:
        plugin = load_uplugin()
    except (OSError, json.JSONDecodeError) as e:
        print(f"error: cannot read {UPLUGIN.name}: {e}")
        return 1

    version_name = plugin.get("VersionName", "")
    try:
        expected_code = version_code(version_name)
        if plugin.get("Version") != expected_code:
            errors.append(f"uplugin Version is {plugin.get('Version')}, expected {expected_code} for VersionName {version_name}")
    except ValueError as e:
        errors.append(f"uplugin VersionName: {e}")

    for module in plugin.get("Modules", []):
        if module.get("Type") == "Editor":
            bad = set(module.get("PlatformAllowList", [])) - {"Win64", "Mac", "Linux"}
            if bad:
                errors.append(f"Editor module {module.get('Name')} lists non-editor platforms: {sorted(bad)}")

    try:
        engines = load_engines()
        if not engines or not all(ENGINE.match(e) for e in engines):
            errors.append(f"{ENGINES.name}: engines must be a non-empty list like [\"5.6\", \"5.7\"]")
    except (OSError, json.JSONDecodeError, KeyError) as e:
        errors.append(f"cannot read {ENGINES.name}: {e}")

    if changelog_section(version_name) is None:
        errors.append(f"CHANGELOG.md has no '## [{version_name}]' section")

    if args.tag:
        tag_version = args.tag.removeprefix("refs/tags/").removeprefix("v")
        if tag_version != version_name:
            errors.append(f"tag {args.tag} does not match uplugin VersionName {version_name}; run 'python Scripts/repo_tools.py bump {tag_version}' and commit first")

    try:
        tracked = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.splitlines()
        committed_build_output = [p for p in tracked if p.startswith(FORBIDDEN_PREFIXES)]
        if committed_build_output:
            errors.append(f"build output is committed ({len(committed_build_output)} files, e.g. {committed_build_output[0]}); remove it with 'git rm -r --cached'")
    except (OSError, subprocess.CalledProcessError):
        print("warning: git not available, skipped the build-output check")

    for e in errors:
        print(f"error: {e}")
    if not errors:
        print(f"ok: Tatools {version_name}, engines {', '.join(load_engines())}")
    return 1 if errors else 0


def cmd_bump(args: argparse.Namespace) -> int:
    new_code = version_code(args.version)
    plugin = load_uplugin()
    if new_code <= int(plugin.get("Version", 0)):
        print(f"error: {args.version} ({new_code}) is not newer than the current {plugin.get('VersionName')} ({plugin.get('Version')})")
        return 1

    # Edit the text in place so the file's formatting and key order are kept.
    text = UPLUGIN.read_text(encoding="utf-8-sig")
    text = re.sub(r'("Version"\s*:\s*)\d+', rf"\g<1>{new_code}", text, count=1)
    text = re.sub(r'("VersionName"\s*:\s*)"[^"]*"', rf'\g<1>"{args.version}"', text, count=1)
    UPLUGIN.write_text(text, encoding="utf-8", newline="")

    if changelog_section(args.version) is None:
        today = datetime.date.today().isoformat()
        entry = f"## [{args.version}] - {today}\n\n### Added\n\n### Changed\n\n### Fixed\n\n"
        log = CHANGELOG.read_text(encoding="utf-8")
        m = re.search(r"^## \[", log, re.M)
        log = log[: m.start()] + entry + log[m.start():] if m else log.rstrip() + "\n\n" + entry
        CHANGELOG.write_text(log, encoding="utf-8")

    print(f"Bumped to {args.version}. Fill in CHANGELOG.md, commit, then: git tag v{args.version} && git push origin v{args.version}")
    return 0


def cmd_notes(args: argparse.Namespace) -> int:
    section = changelog_section(args.version.removeprefix("v"))
    if section is None:
        print(f"error: no CHANGELOG section for {args.version}", file=sys.stderr)
        return 1
    print(section)
    return 0


def cmd_engines(_: argparse.Namespace) -> int:
    print(json.dumps(load_engines()))
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("check")
    p.add_argument("--tag", help="release tag that must match VersionName, e.g. v2.1.0")
    p.set_defaults(func=cmd_check)
    p = sub.add_parser("bump")
    p.add_argument("version")
    p.set_defaults(func=cmd_bump)
    p = sub.add_parser("notes")
    p.add_argument("version")
    p.set_defaults(func=cmd_notes)
    p = sub.add_parser("engines")
    p.set_defaults(func=cmd_engines)
    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
