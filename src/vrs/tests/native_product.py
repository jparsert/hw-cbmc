"""Public CLI regression for AST edits and direct EBMC products."""
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

vrs = Path(__file__).resolve().parents[1] / "vrs"


def run(*args, expected=0):
    proc = subprocess.run([vrs, *args], cwd=root, capture_output=True, text=True, timeout=60)
    assert proc.returncode == expected, (args, proc.stdout, proc.stderr)
    return proc.stdout


def verify(name, original, candidate, *options, expected=0):
    run("verify", "--top", "unit", "--candidate", candidate, "--out", name,
        *options, original, expected=expected)
    folder = root / name / "case-0000"
    for artifact in ("game.sv", "product.sv", "variant.sv", "parent_edit.sv"):
        assert not (folder / artifact).exists()
    return json.loads((folder / "report.json").read_text())


with TemporaryDirectory() as work:
    root = Path(work)
    (root / "config.svh").write_text("parameter N = 8;\n")
    ref = root / "unit.sv"
    ref.write_text("""// module unit() and reg [99:0] q; in comments are inert.
module unit(input clk, reset, step, output [2:0] value);
  `include "config.svh"
  reg [$clog2(N)-1:0] q; // preserve this annotation
  always @(posedge clk)
    if (reset) q <= 0;
    else if (step) q <= q + 1'b1;
  assign value = q;
endmodule
""")
    args = ("-I", root)
    proposals = json.loads(run("propose", "--top", "unit", "--transform", "width", *args, ref))
    assert [m["width"] for m in proposals["edits"]] == [1, 2]
    candidate = root / "narrow.sv"
    candidate.write_text(proposals["proposals"][1])
    assert "reg [1:0] q; // preserve this annotation" in candidate.read_text()
    assert "reg [99:0] q;" in candidate.read_text()
    (root / "bridge.sv").write_text("""module bridge(input clk, reset, step, output [2:0] value);
  unit leaf(clk, reset, step, value);
endmodule
""")
    (root / "controller.sv").write_text("""module controller(input clk, reset, request, output [2:0] value);
  wire step = request && value < 3;
  bridge dut(clk, reset, step, value);
endmodule
""")
    parent = (*args, "--dependency", "bridge.sv", "--parent", "controller.sv",
              "--instance", "dut.leaf", "--assumption", "q <= 3")
    result = verify("nested", ref, candidate, *parent)
    assert result["checks"]["unconditional"] == "REFUTED"
    assert result["accepted"] and all(result["checks"][k] == "PROVED" for k in result["required"])
    result = verify("wrong_path", ref, candidate, *parent, "--instance", "dut", expected=2)
    assert not result["accepted"]

    # Both files can have the same module and instance names. The candidate
    # must still have independent state and identical primary inputs.
    (root / "left.sv").write_text("""module unit #(parameter W=2)
(input clk, reset_n, input signed [0:1] data, output logic signed [0:1] y);
  always_ff @(posedge clk or negedge reset_n)
    if (!reset_n) y <= 0;
    else y <= data;
  assert property (@(posedge clk) y == y);
endmodule
""")
    (root / "right.sv").write_text("""module unit #(parameter W=2)
(input clk, reset_n, input signed [0:1] data, output logic signed [0:1] y);
  always_ff @(posedge clk or negedge reset_n)
    if (!reset_n) y <= 0;
    else y <= ~data;
endmodule
""")
    low = ("--reset", "reset_n", "--reset-active-low")
    result = verify("self", "left.sv", "left.sv", *low)
    assert result["checks"]["unconditional"] == "PROVED"
    result = verify("mutant", "left.sv", "right.sv", *low, expected=10)
    assert result["checks"]["conditional"] == "REFUTED"
    result = verify("wrong_polarity", "left.sv", "left.sv", "--reset", "reset_n", expected=2)
    assert result["diagnostics"]["clock_abstraction"] and not result["accepted"]

print("Native product regressions passed")
