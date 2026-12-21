"""Integration-first regression with real EBMC parent and component traces."""
import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

tests = Path(__file__).resolve().parent
vrs = tests.parent / "vrs"


def run(name, *args, parent="controller.sv", code=0, env=None):
    out = root / name
    cmd = [vrs, "optimize", "--transform", "narrow", "--top", "counter", "--parent", tests / parent,
           "--out", out, *args, tests / "counter.sv"]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=60, env=env)
    assert proc.returncode == code, (cmd, proc.stdout, proc.stderr)
    report = json.loads((out / "report.json").read_text())
    assert report["strategy"] == "context"
    assert (report["best"] is None) == bool(code)
    return report


with TemporaryDirectory() as work:
    root = Path(work)
    learned = run("learn")
    trial, *rest = learned["results"]
    assert trial["contract_feedback"] == "permits_mismatch"
    ranges = [r for r in rest if r["origin"] == "context_range"]
    assert [r["assumptions"] for r in ranges] == [["q <= 1"], ["q <= 2"], ["q <= 3"]]
    for r in ranges[:-1]:
        assert r["checks"]["conditional"] == "PROVED"
        assert r["contract_feedback"] == "excludes_parent_behavior"
        assert not r["accepted"]
        assert any(o["property"] == "parent_guarantee" and o["trace"]
                   for o in r["obligations"])
    best = learned["best"]
    assert best == ranges[-1] and best["contract_feedback"] == "admissible"
    assert best["cost"] == [3, 2] and best["metric"] == "parent_aig_latches"

    bypass = "context_controller.sv"
    free = run("free", parent=bypass, code=2)
    assert all(r["checks"]["composed"] == "REFUTED" for r in free["results"])
    restricted = run("restricted", "--external", "!bypass", parent=bypass)["best"]
    assert restricted["contract"]["external"] == ["!bypass"]
    assert restricted["checks"]["composed"] == "PROVED"
    case = root / "restricted" / restricted["directory"]
    replay = json.loads((case / "replay.json").read_text())
    subprocess.run([vrs, *replay, "--engines", "bdd", "--out", root / "replay"],
                   cwd=case, timeout=30, check=True, capture_output=True)
    assert json.loads((root / "replay/report.json").read_text())["best"]["accepted"]
    empty = run("empty", "--external", "request && !request", code=2)
    assert all(r["checks"]["parent_cover_0"] == "REFUTED" for r in empty["results"])
    invalid = run("invalid", "--external", "value == 0", code=2)
    assert all("external contracts" in r["error"] for r in invalid["results"])

    # A missing synthesis tool must never fall back to a local RTL improvement.
    missing = run("missing", "--metric", "cells", code=2, env={"PATH": ""})
    assert any(r["admissible"] and r["cost"] is None and r["cost_error"]
               for r in missing["results"])

    # Exercise stat parsing and tie rejection using a deterministic test double.
    tool = root / "yosys"
    tool.write_text("""#!/bin/sh
case "$2" in
original.ys) top=controller ;;
specialized.ys) top=controller ;;
*) exit 1 ;;
esac
printf '{"modules":{"\\\\\\\\%s":{"num_cells":9}}}' "$top" > "${2%.ys}.stat.json"
""")
    tool.chmod(0o755)
    tie = run("tie", "--metric", "cells", code=2, env={**os.environ, "PATH": str(root)})
    assert all(r["cost"] == [9, 9] and not r["improved"] for r in tie["results"])

print("Context search, external contract and integrated cost regressions passed")
