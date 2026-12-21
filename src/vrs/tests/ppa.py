"""Check linked FastPPA against its standalone report and replay."""
from pathlib import Path
import json
import re
import subprocess
from tempfile import TemporaryDirectory

tests = Path(__file__).resolve().parent
vrs = tests.parent / "vrs"
fastppa = tests.parents[1] / "fastppa" / "fastppa"
ref = tests / "counter.sv"
parent = tests / "controller.sv"
params = ["--process", "28nm", "--clock-freq", "500e6", "--toggle-rate", "0.2"]
cmd = [vrs, "optimize", "--transform", "narrow", "--top", "counter", "--strategy", "exhaustive",
       "--parent", parent, ref]
standalone = subprocess.check_output(
    [fastppa, ref, parent, "--top", "controller", *params], text=True)
with TemporaryDirectory() as tmp:
    root = Path(tmp)
    for metric, field in [("area", "area_um2"), ("power", "power_mw"), ("delay", "delay_ps")]:
        out = root / metric
        subprocess.run([*cmd, "--metric", metric, *params, "--out", out],
                       check=True, capture_output=True, timeout=30)
        best = json.loads((out / "report.json").read_text())["best"]
        data = best["fastppa"]
        assert data["process"] == "28nm" and data["clock_hz"] == 500e6
        assert data["toggle_rate"] == 0.2
        assert best["cost"] == [data[k][field] for k in ("original", "specialized")]
        assert best["cost"][0] > best["cost"][1]
        for key, label, unit, tolerance in [
                ("area_um2", "Total", "um2", 0.051),
                ("delay_ps", "Reg-to-reg delay", "ps", 0.051),
                ("power_mw", "Total", "mW", 0.00051)]:
            number = re.search(rf"{label}:\s+([0-9.]+) {unit}", standalone)
            assert abs(float(number[1]) - data["original"][key]) < tolerance
        case = out / best["directory"]
        replay = json.loads((case / "replay.json").read_text())
        subprocess.run([vrs, *replay, "--out", out / "recheck"],
                       cwd=case, check=True, capture_output=True, timeout=30)
        assert json.loads((out / "recheck/report.json").read_text())["best"]["fastppa"] == data
    for option, value in [("--clock-freq", "inf"), ("--toggle-rate", "1.2"),
                          ("--process", "99nm")]:
        assert subprocess.run([*cmd, "--metric", "area", option, value],
                              cwd=root, capture_output=True).returncode == 2
    # Lower estimated cost alone cannot override a refuted integration.
    bad = root / "bad.sv"
    bad.write_text(parent.read_text().replace("reset, enable,", "reset, request,"))
    proc = subprocess.run([*cmd, "--parent", bad, "--metric", "area",
                           "--out", root / "bad"], capture_output=True)
    report = json.loads((root / "bad/report.json").read_text())
    assert proc.returncode == 2 and report["best"] is None
    assert report["results"][0]["checks"]["composed"] == "REFUTED"
print("FastPPA metrics and replay passed")
