"""Works out an image's version and build ID from Git, for mk/version.mk.

    python git_version.py --repo .
    python git_version.py --repo . --override 4
    python git_version.py --repo . --release

Prints one line for make: the version as a number, the commit hash, the
dirty flag (0 or 1) and a describe string for FW_VERSION, for example

    0x00010002 3f2a9c1e...(40 hex digits) 1 v0.1.2-3-g3f2a9c1-dirty

The version comes from the latest tag named vMAJOR.MINOR.PATCH, packed as
MAJOR << 24 | MINOR << 16 | PATCH (8, 8 and 16 bits), so v1.2.3 is
0x01020003 and later releases still compare higher. Builds after a tag get
the tag's version. With no such tag the version is 0. --override gives the
number to use instead, for test builds such as a rollback test.

The tree is dirty if git status --porcelain shows anything, untracked files
included: the makefiles build every .c file in a folder, so a file not yet
added to Git still ends up in the image.

--release refuses, with a message on stderr and exit status 1, an override,
a dirty tree, or a HEAD that isn't exactly on a vMAJOR.MINOR.PATCH tag.

See documentation/build_system.md#image-versions.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

TAG_PATTERN = "v[0-9]*.[0-9]*.[0-9]*"
TAG_RE = re.compile(r"^v(\d+)\.(\d+)\.(\d+)$")
NO_COMMIT = "0" * 40


class VersionError(ValueError):
    """The build can't get a version, or a release build isn't allowed."""


def pack(major: int, minor: int, patch: int) -> int:
    if major > 0xFF or minor > 0xFF or patch > 0xFFFF:
        raise VersionError(f"v{major}.{minor}.{patch} doesn't fit: the "
                           "limits are 255.255.65535")
    return major << 24 | minor << 16 | patch


def unpack(version: int) -> str:
    return f"{version >> 24}.{(version >> 16) & 0xFF}.{version & 0xFFFF}"


def parse_tag(tag: str) -> int:
    match = TAG_RE.match(tag)
    if not match:
        raise VersionError(f"tag {tag} isn't vMAJOR.MINOR.PATCH")
    return pack(*(int(part) for part in match.groups()))


def git(repo: Path, *args: str) -> str | None:
    """git's output, stripped, or None if it fails"""
    try:
        result = subprocess.run(["git", "-C", str(repo), *args],
                                capture_output=True, text=True, check=False)
    except FileNotFoundError:
        return None
    return result.stdout.strip() if result.returncode == 0 else None


def build_id(repo: Path, override: int | None = None,
             release: bool = False) -> tuple[int, str, bool, str]:
    """The version, the commit hash (40 hex digits, zeros outside Git),
    whether the tree is dirty, and the describe string"""
    commit = git(repo, "rev-parse", "HEAD")
    if commit is None:
        if release:
            raise VersionError("not in a Git repository: a release needs "
                               "a tagged commit")
        return (override or 0), NO_COMMIT, False, "unknown"
    # A SHA-256 repository has 64-digit hashes: keep the first 40, as the
    # header has room for 20 bytes
    commit = commit[:40]
    dirty = bool(git(repo, "status", "--porcelain"))

    latest = git(repo, "describe", "--tags", "--abbrev=0", "--match",
                 TAG_PATTERN)
    version = parse_tag(latest) if latest else 0
    describe = (git(repo, "describe", "--tags", "--always", "--match",
                    TAG_PATTERN) or commit[:7])
    if dirty:
        describe += "-dirty"

    if release:
        exact = git(repo, "describe", "--tags", "--exact-match", "--match",
                    TAG_PATTERN)
        problems = []
        if override is not None:
            problems.append("a release takes its version from the tag, not "
                            "APP_VERSION or STAGE2_VERSION")
        if exact is None:
            problems.append(f"HEAD ({commit[:7]}) isn't on a vX.Y.Z tag")
        if dirty:
            problems.append("the tree is dirty: commit or remove what git "
                            "status --porcelain lists, untracked files "
                            "included")
        if problems:
            raise VersionError("RELEASE=1 refused: " + "; ".join(problems))

    if override is not None:
        version = override
    return version, commit, dirty, describe


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--repo", type=Path, default=Path("."))
    parser.add_argument("--override", type=lambda text: int(text, 0),
                        help="the version to use instead of the tag's")
    parser.add_argument("--release", action="store_true",
                        help="refuse an override, a dirty tree or an "
                        "untagged HEAD")
    args = parser.parse_args(argv)
    try:
        version, commit, dirty, describe = build_id(
            args.repo, args.override, args.release)
        if not 0 <= version <= 0xFFFFFFFF:
            raise VersionError(f"version {version} doesn't fit in 32 bits")
    except VersionError as e:
        print(e, file=sys.stderr)
        return 1
    print(f"0x{version:08X} {commit} {int(dirty)} {describe}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
