"""CLI tests for structural, range-guided and counterexample-guided discovery."""
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

tests = Path(__file__).resolve().parent
vrs = tests.parent / "vrs"


def check(name, source, budget, *extra):
    out = root / name
    subprocess.run([vrs, "optimize", "--top", "wide_counter",
                    "--parent", tests / "width_parent.sv", "--out", out,
                    "--budget", str(budget), *extra, source], check=True, timeout=60)
    report = json.loads((out / "report.json").read_text())
    best = report["best"]
    assert best["accepted"] and best["cost"] == [8, 4]
    assert all(best["checks"][k] == "PROVED" for k in best["required"])
    return report["results"]


with TemporaryDirectory() as work:
    root = Path(work)
    source = tests / "wide_counter.sv"
    param = root / "parameter.sv"
    param.write_text(source.read_text().replace("wide_counter(", "wide_counter #(parameter W=8)(")
                     .replace("reg [7:0]", "reg [W-1:0]"))
    edits = json.loads(subprocess.check_output(
        [vrs, "propose", "--transform", "width", "--top", "wide_counter", param]))
    assert len(edits["proposals"]) == 7
    assert "reg [3:0] q;" in edits["proposals"][3]

    problem = root / "problem.json"
    problem.write_text(json.dumps({"alternatives": ["q < 16"]}))
    hint, = check("hint", source, 1, "--problem", problem)
    assert hint["origin"] == "range_hint" and hint["assumptions"] == ["q[7:4] == 0"]

    # Decimal 10 in the parent trace must not be interpreted as binary 2.
    load = root / "load.sv"
    load.write_text(source.read_text().replace("q + 1'b1", "8'd10"))
    failed, repaired = check("repair", load, 2)
    assert failed["checks"]["parent_guarantee"] == "REFUTED" and not failed["accepted"]
    assert repaired["origin"] == "parent_width"
    assert repaired["predecessor"] == failed["directory"]
    assert repaired["assumptions"] == ["q[7:4] == 0"]

    # The default must skip 8 -> 7 even when the budget allows all widths.
    default = check("default", source, 12, "--strategy", "exhaustive")
    assert {r["cost"][1] for r in default} == set(range(1, 7))
