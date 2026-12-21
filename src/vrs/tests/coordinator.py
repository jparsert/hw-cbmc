"""Reproduce the two-step counter specialization with actual EBMC proofs."""
import argparse
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

tests = Path(__file__).resolve().parent
vrs = tests.parent / "vrs"
parser = argparse.ArgumentParser()
parser.add_argument("--out", type=Path, help="retain the counter run in a new directory")
args = parser.parse_args()


def run(out, *extra, code=0, source=tests / "counter.sv"):
    if "--transform" not in extra:
        extra = ("--transform", "narrow", *extra)
    cmd = [vrs, "optimize", "--top", "counter", "--strategy", "feedback",
           "--parent", tests / "controller.sv", "--out", out, *extra, source]
    result = subprocess.run(cmd, text=True, capture_output=True, timeout=60)
    assert result.returncode == code, (cmd, result.stdout, result.stderr)
    report = json.loads((out / "report.json").read_text())
    assert report["strategy"] == "feedback"
    if code:
        assert report["best"] is None
    return report


with TemporaryDirectory() as work:
    root = Path(work)
    out = args.out or root / "counter"
    report = run(out)
    trial, repaired = report["results"]
    assert trial["origin"] == "trial" and trial["assumptions"] == []
    assert trial["checks"]["conditional"] == "REFUTED" and not trial["accepted"]
    obligation, = [o for o in trial["obligations"] if o["property"] == "conditional"]
    trace = json.loads((out / trial["directory"] / obligation["trace"]).read_text())
    assert obligation["required"] and trace["properties"][0]["trace"]["states"]
    assert repaired["predecessor"] == trial["directory"]
    assert repaired["origin"] == "high_bit_zero"
    assert repaired["assumptions"] == ["q[2] == 1'b0"]
    assert repaired["checks"]["unconditional"] == "REFUTED"
    assert all(repaired["checks"][k] == "PROVED" for k in repaired["required"])
    assert repaired == report["best"] and repaired["register_bits"] == [3, 2]
    assert report["duplicates"] == 1  # weakening would repeat the failed trial
    limited = run(root / "limited", "--budget", "1", code=2)
    assert len(limited["results"]) == 1
    bounded = run(root / "bounded", "--engines", "bmc", code=2)
    assert bounded["results"][-1]["status"] == "UNKNOWN"
    alternative = run(root / "alternate", "--synthesizer", "unrestricted",
                      "--synthesizer", "high_bit_zero", "--assumption", "q <= 7")
    assert alternative["results"][1]["origin"] == "unrestricted"
    assert alternative["best"]["assumptions"][0] == "q <= 7"
    identity = run(root / "identity", "--transform", "identity", code=2)
    assert identity["results"][0]["status"] == "PROVED"
    assert not identity["results"][0]["improved"]

    # Two synchronized registers permit dropping either synthesized guard.
    pair = root / "pair.sv"
    pair.write_text((tests / "counter.sv").read_text().replace(
        "  assign flag = |q;", """  reg [2:0] r;
  always @(posedge clk)
    if (reset) r <= 0;
    else if (step) r <= r + 1'b1;
  assign flag = |r;"""))
    problem = root / "problem.json"
    problem.write_text(json.dumps({"alternatives": ["q <= 7"]}))
    combined = run(root / "combined", "--max-edits", "2", "--problem", problem,
                   source=pair)
    cases = {r["directory"]: r for r in combined["results"]}
    assert combined["best"]["register_bits"] == [6, 4]
    assert len(combined["best"]["assumptions"]) == 1
    assert any(r["origin"] == "weaken" and r["accepted"] and
               len(r["assumptions"]) == 1 for r in cases.values())
    undo = [r for r in cases.values() if r["origin"] == "undo_edit"]
    assert undo and all(r["register_bits"] == [6, 5] and
                        cases[r["predecessor"]]["status"] == "REFUTED"
                        for r in undo)
    print("Coordinator regression passed")
    if args.out:
        print("Saved counter run", out.resolve())
