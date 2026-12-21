"""Exercise VRS's RTL rewrites and the unbounded acceptance gate."""
from pathlib import Path
import argparse
import json
import subprocess
from tempfile import TemporaryDirectory

tests = Path(__file__).resolve().parent
vrs = tests.parent / "vrs"
parser = argparse.ArgumentParser()
parser.add_argument("--out", type=Path, help="retain cases under a new directory")
args = parser.parse_args()


def run(name, top, parent, transform, *extra, code=0):
    out = root / name
    cmd = [vrs, "optimize", "--transform", transform, "--top", top,
           "--parent", parent, "--out", out, "--engines", "bmc,kind,ic3",
           "--timeout", "8", *extra, tests / (top + ".sv")]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=100)
    assert proc.returncode == code, (cmd, proc.stdout, proc.stderr)
    report = json.loads((out / "report.json").read_text())
    best = report["best"]
    if code:
        assert best is None
        assert report["results"] and all(not r["accepted"] for r in report["results"])
        assert any(r["checks"]["composed"] == "REFUTED" for r in report["results"])
        return
    assert best and best["cost"][1] < best["cost"][0]
    assert all(best["checks"][k] == "PROVED" for k in best["required"])
    folder = out / best["directory"]
    print(name, best["metric"], best["cost"], best["assumptions"])
    return report, best, (folder / "candidate.sv").read_text()


def change(name, path, old, new):
    text = path.read_text()
    assert old in text
    copy = root / (name + ".sv")
    copy.write_text(text.replace(old, new))
    return copy


with TemporaryDirectory() as work:
    root = args.out or Path(work)
    if args.out:
        root.mkdir(parents=True)
    width = tests / "width_parent.sv"
    report, best, rtl = run("width", "wide_counter", width, "width")
    assert best["cost"] == [8, 4] and "reg [3:0] q;" in rtl
    assert best["assumptions"] == ["q[7:4] == 0"]
    for case in report["results"]:
        if case["cost"][1] < 4:
            assert case["checks"]["parent_guarantee"] == "REFUTED"
    run("too_small", "wide_counter", width, "width", "--budget", "1", code=2)

    mux, best, rtl = run("mux", "choose", tests / "choose_parent.sv", "mux")
    assert best["metric"] == "parent_aig_ands" and best["assumptions"] == ["sel"]
    assert "assign y = a;" in rtl and any(
        r["checks"]["composed"] == "REFUTED" and not r["accepted"] for r in mux["results"])

    multiply = tests / "multiply_parent.sv"
    _, best, rtl = run("arithmetic", "multiply", multiply, "arithmetic")
    assert best["metric"] == "parent_aig_ands" and best["assumptions"] == ["factor == 3"]
    assert "(x << 1) + x" in rtl and "x * factor" not in rtl
    variable = change("variable", multiply, "3'd3", "x[2:0]")
    run("variable_factor", "multiply", variable, "arithmetic", "--budget", "6", code=2)

    registers = tests / "registers_parent.sv"
    _, best, rtl = run("registers", "registers", registers, "register_merge")
    assert best["cost"] == [8, 4] and "wire [3:0] y = x" in rtl
    assert best["assumptions"] == ["y == x"]
    distinct = change("distinct", registers, "a, a,", "a, ~a,")
    run("different_values", "registers", distinct, "register_merge", code=2)

    queue = tests / "queue_parent.sv"
    _, best, rtl = run("fifo", "fifo", queue, "fifo", "--budget", "1",
                       "--cover", "count == 2 && push && pop", "--cover", "rd == 0 && wr == 1")
    assert best["cost"] == [28, 12] and best["assumptions"] == ["count <= 2"]
    assert best["proved_by"]["conditional"] == "queue_local"
    assert best["proved_by"]["composed"] == "queue_parent"
    assert "mem [0:1]" in rtl and "reg [0:0] rd" in rtl and "reg [0:0] wr" in rtl
    overflow = change("overflow", queue, "level < 2", "level < 3")
    run("overfill", "fifo", overflow, "fifo", "--budget", "1", code=2)
    print("Optimization regressions passed")
