"""tools/boot/git_version.py, which mk/version.mk runs to get an image's
version and build ID from Git. Each test makes a small repository of its
own, so the results don't depend on this repository's tags.
"""
import importlib.util
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "boot" / "git_version.py"

_spec = importlib.util.spec_from_file_location("git_version", SCRIPT)
gv = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(gv)


def git(repo, *args):
    subprocess.run(["git", "-C", str(repo), *args], check=True,
                   capture_output=True)


@pytest.fixture
def repo(tmp_path):
    git(tmp_path, "init", "-q")
    git(tmp_path, "config", "user.name", "Test")
    git(tmp_path, "config", "user.email", "test@example.com")
    git(tmp_path, "config", "commit.gpgsign", "false")
    git(tmp_path, "config", "tag.gpgsign", "false")
    (tmp_path / "main.c").write_text("int main(void) { return 0; }\n")
    git(tmp_path, "add", "main.c")
    git(tmp_path, "commit", "-q", "-m", "First")
    return tmp_path


def commit(repo, name="more.c"):
    (repo / name).write_text("/* more */\n")
    git(repo, "add", name)
    git(repo, "commit", "-q", "-m", f"Add {name}")


@pytest.mark.parametrize("tag,packed", [
    ("v0.0.1", 0x00000001),
    ("v1.2.3", 0x01020003),
    ("v0.0.15", 0x0000000F),
    ("v255.255.65535", 0xFFFFFFFF),
])
def test_a_tag_packs_into_the_version(tag, packed):
    assert gv.parse_tag(tag) == packed
    assert f"v{gv.unpack(packed)}" == tag


@pytest.mark.parametrize("tag", ["v256.0.0", "v0.256.0", "v0.0.65536",
                                 "v1.2", "release-1"])
def test_a_tag_that_doesnt_fit_is_refused(tag):
    with pytest.raises(gv.VersionError):
        gv.parse_tag(tag)


def test_later_releases_compare_higher():
    order = ["v0.0.9", "v0.0.10", "v0.1.0", "v0.2.0", "v1.0.0", "v1.0.1"]
    packed = [gv.parse_tag(tag) for tag in order]
    assert packed == sorted(packed)


def test_a_clean_tagged_commit(repo):
    git(repo, "tag", "v0.1.2")
    version, commit_hash, dirty, describe = gv.build_id(repo)
    assert version == 0x00010002
    assert len(commit_hash) == 40
    assert not dirty
    assert describe == "v0.1.2"


def test_commits_after_a_tag_get_the_tags_version(repo):
    git(repo, "tag", "v0.1.2")
    commit(repo)
    version, commit_hash, dirty, describe = gv.build_id(repo)
    assert version == 0x00010002
    assert describe == f"v0.1.2-1-g{commit_hash[:7]}"


def test_other_tags_are_ignored(repo):
    git(repo, "tag", "v0.0.1")
    commit(repo)
    git(repo, "tag", "two_staged_bootloader")
    version, _, _, describe = gv.build_id(repo)
    assert version == 1
    assert describe.startswith("v0.0.1-1-g")


def test_no_tag_is_version_0(repo):
    version, commit_hash, _, describe = gv.build_id(repo)
    assert version == 0
    assert describe == commit_hash[:7]


def test_a_changed_file_makes_the_tree_dirty(repo):
    (repo / "main.c").write_text("int main(void) { return 1; }\n")
    _, _, dirty, describe = gv.build_id(repo)
    assert dirty
    assert describe.endswith("-dirty")


def test_an_untracked_file_makes_the_tree_dirty(repo):
    # The makefiles build every .c file in a folder, added to Git or not
    (repo / "new.c").write_text("/* not added */\n")
    assert gv.build_id(repo)[2]


def test_an_override_replaces_the_tags_version(repo):
    git(repo, "tag", "v0.1.2")
    assert gv.build_id(repo, override=4)[0] == 4


def test_a_release_from_a_clean_tagged_commit_is_allowed(repo):
    git(repo, "tag", "v1.0.0")
    assert gv.build_id(repo, release=True)[0] == 0x01000000


@pytest.mark.parametrize("change,why", [
    ("untagged", "isn't on a vX.Y.Z tag"),
    ("dirty", "the tree is dirty"),
    ("untracked", "the tree is dirty"),
    ("override", "not APP_VERSION"),
])
def test_a_release_is_refused(repo, change, why):
    git(repo, "tag", "v1.0.0")
    override = None
    if change == "untagged":
        commit(repo)
    elif change == "dirty":
        (repo / "main.c").write_text("/* changed */\n")
    elif change == "untracked":
        (repo / "new.c").write_text("/* not added */\n")
    elif change == "override":
        override = 5
    with pytest.raises(gv.VersionError, match=why):
        gv.build_id(repo, override=override, release=True)


def test_a_release_outside_git_is_refused(tmp_path):
    with pytest.raises(gv.VersionError, match="not in a Git repository"):
        gv.build_id(tmp_path, release=True)


def test_outside_git_is_version_0_and_no_commit(tmp_path):
    assert gv.build_id(tmp_path) == (0, "0" * 40, False, "unknown")


def test_the_command_line_prints_one_line_for_make(repo, capsys):
    git(repo, "tag", "v0.1.2")
    assert gv.main(["--repo", str(repo)]) == 0
    words = capsys.readouterr().out.split()
    assert words[0] == "0x00010002"
    assert len(words[1]) == 40
    assert words[2:] == ["0", "v0.1.2"]


def test_the_command_line_refuses_a_release_with_a_message(repo, capsys):
    assert gv.main(["--repo", str(repo), "--release"]) == 1
    assert "RELEASE=1 refused" in capsys.readouterr().err
