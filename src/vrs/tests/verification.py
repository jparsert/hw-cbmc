"""End-to-end checks through the public VRS commands and real EBMC."""
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

tests = Path(__file__).resolve().parent
vrs = tests.parent / "vrs"
ref = tests / "counter.sv"
parent = tests / "controller.sv"
guard = "q[2] == 0"


def run(*options, mode="verify", source=ref, code=0, cover="q == 3", control=True):
    out = root / str(len(list(root.iterdir())))
    cmd = [vrs, mode, "--top", "counter", "--out", out, "--cover", cover]
    if mode == "optimize":
        cmd.extend(["--transform", "narrow"])
    if control:
        cmd.extend(["--control", "step"])
    proc = subprocess.run([*cmd, *options, source], capture_output=True, text=True)
    assert proc.returncode == code, (cmd, options, proc.stdout, proc.stderr)
    report = json.loads((out / "report.json").read_text())
    if code:
        assert report["best"] is None
    return report


with TemporaryDirectory() as work:
    root = Path(work)
    good = run("--parent", parent, "--compare", "q <= 3", mode="optimize")["best"]
    assert good["register_bits"] == [3, 2]
    assert good["checks"]["unconditional"] == "REFUTED"
    assert good["checks"]["contract_equivalence"] == "PROVED"
    assert all(good["checks"][k] == "PROVED" for k in good["required"])
    folder = root / "0" / good["directory"]
    assert json.loads((folder / "strategy.json").read_text())["permissive_strategy"]
    replay = json.loads((folder / "replay.json").read_text())
    subprocess.run([vrs, *replay, "--engines", "bdd"], cwd=folder, check=True)
    candidate = folder / "candidate.sv"
    args = ["--candidate", candidate, "--assumption", guard]

    def check(*extra, **kwargs):
        return run(*args, *extra, **kwargs)["results"][0]["checks"]

    assert check("--engines", "bmc", code=2)["conditional"] == "UNKNOWN"
    assert check("--game-bits", "1", code=2)["realizability"] == "UNKNOWN"
    failed = check(control=False, code=10)
    assert failed["consistency"] == "PROVED" and failed["realizability"] == "REFUTED"
    assert check("--assumption", "q[2] == 1", code=10)["consistency"] == "REFUTED"
    assert check("--baseline", "!step", code=10)["cover_0"] == "REFUTED"
    comparison = check("--assumption", "q <= 3", "--compare", "q <= 5")
    assert comparison["redundant_0"] == comparison["forward_implies"] == "PROVED"
    assert comparison["reverse_implies"] == "REFUTED"
    bad = root / "bad.sv"
    bad.write_text(parent.read_text().replace("reset, enable,", "reset, request,"))
    failed = check("--parent", bad, code=10)
    assert failed["parent_guarantee"] == failed["composed"] == "REFUTED"
    bad.write_text(candidate.read_text().replace("|q", "&q"))
    assert run("--candidate", bad, "--assumption", guard, code=10)["results"][0]["checks"]["conditional"] == "REFUTED"
    assert run("--candidate", ref)["best"] is None
    pair = root / "pair.sv"
    pair.write_text(ref.read_text().replace("  assign flag = |q;", """  reg [2:0] r;
  always @(posedge clk)
    if (reset) r <= 0;
    else if (step) r <= r + 1'b1;
  assign flag = |r;"""))
    combined = run("--max-edits", "2", source=pair, mode="optimize")
    assert len(combined["results"]) == 3 and combined["best"]["register_bits"] == [6, 4], combined
    print("VRS verification and optimization regressions passed")

with TemporaryDirectory() as work:
    root = Path(work)
    def automatic(*args, expected=0):
        out = root / str(len(list(root.iterdir())))
        cmd = [vrs, "optimize", "--transform", "narrow", "--top", "counter", "--out", out, *args, ref]
        proc = subprocess.run(cmd, env={"PATH": "/usr/bin", "EBMC": "/missing"})
        assert proc.returncode == expected
        return json.loads((out / "report.json").read_text())

    auto = automatic("--parent", parent)["best"]
    assert auto["checks"]["parent_cover_0"] == "PROVED"
    assert auto["contract"]["controls"] == []
    standalone = automatic(expected=2)
    assert standalone["best"] is None
    assert standalone["results"][0]["suggested_controls"] == ["step"]
    problem = root / "problem.json"
    problem.write_text(json.dumps({"alternatives": ["q <= 3", "!step", "q <= 7"]}))
    cases = automatic("--problem", problem, "--control", "step")["results"]
    assert [r["accepted"] for r in cases] == [True, True, False, False], cases
    assert cases[2]["checks"]["cover_0"] == "REFUTED"
    assert cases[3]["checks"]["conditional"] == "REFUTED"
    print("Automatic workflow regressions passed")
