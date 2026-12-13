"""Checks of the source tree, not of a built library: the experiment flags (docs/experiments.md) and the header's
status codes. The wheel tests leave this file out; the CI runs it on the checkout."""

from __future__ import annotations

import re
from pathlib import Path

from dunnock import _engine

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src"


def source_defaults() -> dict[str, str]:
    found: dict[str, str] = {}
    for path in sorted(SRC.iterdir()):
        if path.suffix in (".cpp", ".hpp", ".inc"):
            for name, value in re.findall(r"#ifndef (PNC_\w+)\n#define \1 (\S+)", path.read_text(encoding="utf-8")):
                assert found.setdefault(name, value) == value, f"{name} has two defaults"
    return found


def documented_defaults() -> dict[str, str]:
    text = (ROOT / "docs" / "experiments.md").read_text(encoding="utf-8")
    return dict(re.findall(r"^\| `(PNC_\w+)` \| (\S+) \|", text, re.MULTILINE))


def test_the_docs_list_every_experiment_flag_with_its_default():
    assert documented_defaults() == source_defaults()


def test_every_file_that_reads_a_flag_sees_its_default():
    """A flag read in a file that cannot see its #define is undefined there (0 in an #if), so the release would lack
    what a -D build of the same value has."""
    texts = {p.name: p.read_text(encoding="utf-8") for p in SRC.iterdir() if p.suffix in (".cpp", ".hpp", ".inc")}
    where: dict[str, set[str]] = {}
    for name, text in texts.items():
        for flag in re.findall(r"#ifndef (PNC_\w+)\n#define \1 ", text):
            where.setdefault(flag, set()).add(name)

    def visible(name, seen):
        for included in re.findall(r'#include "([^"]+)"', texts.get(name, "")):
            if included in texts and included not in seen:
                seen.add(included)
                visible(included, seen)
        return seen

    for name, text in texts.items():
        if name.endswith(".cpp"):
            files = visible(name, {name})
            code = re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)
            for flag in sorted(set(re.findall(r"\b(PNC_\w+)\b", code)) & where.keys()):
                assert where[flag] & files, f"{name} reads {flag}, whose default is only in {sorted(where[flag])}"


def test_no_build_file_sets_an_experiment_flag():
    flags = set(source_defaults())
    files = [ROOT / "CMakeLists.txt", ROOT / "pyproject.toml", *sorted((ROOT / ".github" / "workflows").glob("*.yml"))]
    for path in files:
        named = flags & set(re.findall(r"\bPNC_\w+", path.read_text(encoding="utf-8")))
        assert not named, f"{path.name} names {sorted(named)}"


def test_the_status_codes_are_the_header_s():
    header = next((ROOT / "include").glob("*.h")).read_text(encoding="utf-8")
    codes = dict(re.findall(r"^#define DUNNOCK_([A-Z_]+) (\d+)", header, re.MULTILINE))
    assert codes.pop("ABI_VERSION") == str(_engine.ABI_VERSION)
    assert codes.pop("OK") == "0"
    assert {int(n) for n in codes.values()} == set(_engine._STATUS_ERRORS)
