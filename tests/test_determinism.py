"""The same input, preset and seed give the same output text: twice in one process, and in a fresh process."""

from __future__ import annotations

import hashlib
import json
import subprocess
import sys

import pytest

from test_cases import CASES, run
from test_golden import BENCH_CASES, bench

VALID = [c for c in CASES if "error" not in c["expect"]]
WITH_HOLES = [c for c in VALID if any(p.get("holes") for p in c["parts"])]


@pytest.mark.parametrize("case", VALID[:6] + WITH_HOLES[:6], ids=lambda c: c["name"])
def test_a_case_run_twice_gives_the_same_output(case):
    assert run(case).engine_output == run(case).engine_output


@pytest.mark.parametrize("name", [
    "L-bracket 400x400 arm 100 x60",
    "3 levels snug: 600/400 > 380/200 > 180",
    "U-channel 300x200 + bar 165x100 in slot",
    "bar 400x60 drawn at 30deg x120",
    "ring sector R400/R250 90deg x60",
])
def test_a_bench_case_run_twice_gives_the_same_output(name):
    parts, sheets = BENCH_CASES[name]
    assert bench.run(parts, sheets).engine_output == bench.run(parts, sheets).engine_output


@pytest.mark.parametrize("seed", [0, 1, 2**64 - 1])
def test_each_seed_gives_the_same_output_twice(seed):
    parts, sheets = BENCH_CASES["right triangle 500x300 x60"]
    assert (bench.run(parts, sheets, seed=seed).engine_output
            == bench.run(parts, sheets, seed=seed).engine_output)


def test_a_fresh_process_gives_the_same_output():
    """Nothing a calculation leaves behind in the process changes the next one."""
    case = WITH_HOLES[0]
    here = hashlib.sha256(run(case).engine_output.encode()).hexdigest()
    code = ("import hashlib, json, sys; from datetime import date; import dunnock; c = json.loads(sys.argv[1]); "
            "parts = [dunnock.Part(p['id'], p['outline'], p['quantity'], p.get('holes', ()), "
            "date.fromisoformat(p['planned_start']) if 'planned_start' in p else None) for p in c['parts']]; "
            "sheets = [dunnock.Sheet(s['length_mm'], s['width_mm'], s.get('stock', 0), s['id']) for s in c['sheets']]; "
            "print(hashlib.sha256(dunnock.nest(parts, sheets, **c['settings']).engine_output.encode()).hexdigest())")
    done = subprocess.run([sys.executable, "-c", code, json.dumps(case)], capture_output=True, text=True, check=True)
    assert done.stdout.strip() == here

