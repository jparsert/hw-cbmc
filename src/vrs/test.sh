#!/bin/sh
set -eu
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat > "$work/counter.sv" <<'RTL'
module counter(input logic clk, en, output logic [2:0] q);
  always_ff @(posedge clk)
    if(en) q <= q + 1'b1;
  limit: assert property (@(posedge clk) q != 7);
endmodule
RTL
./vrs --help | grep -q 'vrs inspect'
./vrs inspect --top counter --dump-rtl "$work/counter.sv" > "$work/out"
grep -Fx 'Register Verilog::$root.counter.q[2:0]' "$work/out"
grep -Fx 'Register slices 1' "$work/out"
grep -Fx 'Properties 1' "$work/out"
grep -q 'next-state value' "$work/out"
if ./vrs inspect --top absent "$work/counter.sv" > "$work/error" 2>&1; then
  exit 1
fi
grep -q 'not found' "$work/error"

python3 - "$work" <<'PY'
import json
from pathlib import Path
import subprocess
import sys

work = Path(sys.argv[1])
ref = work / "counter.sv"
candidate = work / "candidate.sv"
trace = work / "trace.txt"
reply = work / "reply.txt"
candidate.write_text(ref.read_text().replace("q + 1'b1", "q + 3'd1"))
trace.write_text("test trace at cycle 3")
reply.write_text("!en")

def run(*options, valid=True):
    proc = subprocess.run(["./vrs", "propose", "--top", "counter", ref, *options],
                          capture_output=True, text=True)
    if not valid:
        assert proc.returncode != 0
        return
    assert proc.returncode == 0, proc.stderr
    return json.loads(proc.stdout)

assert run("--transform", "identity")["proposals"] == [ref.read_text()]
transform = ["--transform", "llm"]
discovery = ["--assume", "llm", "--candidate", candidate, "--trace", trace]
assert ref.read_text() in run(*transform)["prompt"]
request = run(*discovery)
assert request["status"] == "pending" and request["proposals"] == []
assert candidate.read_text() in request["prompt"] and trace.read_text() in request["prompt"]
for options, response in [(transform, candidate), (discovery, reply)]:
    result = run(*options, "--response", response)
    assert result["status"] == "unverified"
    assert result["proposals"] == [response.read_text()]
assert run("--assume", "unrestricted", "--candidate", candidate)["proposals"] == ["1'b1"]
run("--assume", "llm", valid=False)
run("--transform", "unrestricted", valid=False)
run(*transform, *discovery, valid=False)
PY

cat > "$work/system.sv" <<'RTL'
module pair(input logic clk, en);
  wire [2:0] a, b;
  counter left(clk, en, a);
  counter left2(clk, en, b);
endmodule
module system_top(input logic clk, en);
  pair unit0(clk, en);
  pair unit1(clk, en);
endmodule
RTL
inspect_pair() {
  ./vrs inspect --top system_top "$work/counter.sv" "$work/system.sv" "$@"
}
inspect_pair --target system_top.unit0.left --dump-rtl > "$work/leaf"
grep -Fx 'Register slices 1' "$work/leaf"
grep -Fx 'Properties 1' "$work/leaf"
grep -Fq 'unit0.left.q' "$work/leaf"
if grep -Eq 'unit1|left2' "$work/leaf"; then exit 1; fi
inspect_pair --target system_top.unit0 | grep -Fx 'Register slices 2'
inspect_pair --target system_top | grep -Fx 'Register slices 4'
for bad in unit0 system_top.unit0.left.q system_top.missing wrong.unit0; do
  if inspect_pair --target "$bad" > "$work/error" 2>&1; then exit 1; fi
  grep -q 'Unknown module instance' "$work/error"
done
for mode in transform assume; do
  set -- "--$mode" llm
  if [ "$mode" = assume ]; then set -- "$@" --candidate "$work/system.sv"; fi
  ./vrs propose "$@" --top system_top --target system_top.unit0.left \
    "$work/counter.sv" "$work/system.sv" > "$work/request"
  python3 - "$work/request" <<'PY'
import json, sys
request = json.load(open(sys.argv[1]))
assert request["top"] == "system_top"
assert request["target"] == "system_top.unit0.left"
assert request["target"] in request["prompt"] and "pair unit1" in request["prompt"]
PY
done

# Exercise independent edits, output exclusion and exact candidate matching.
python3 - "$work" <<'PY'
import json
from pathlib import Path
import subprocess
import sys

work = Path(sys.argv[1])
ref = work / "two.sv"
ref.write_text("""module two(clk, result);
  input clk;
  output [2:0] result;
  reg [2:0] result;
  reg [2:0] a;
  logic [1:0] b;
  always @(posedge clk) begin
    a <= a + 1;
    b <= b + 1;
    result <= a + b;
  end
endmodule
""")
def run(*opts):
    return json.loads(subprocess.check_output(
        ["./vrs", "propose", "--top", "two", ref, *opts]))["proposals"]

edits = run("--transform", "narrow")
assert len(edits) == 2
for edit, name, high in zip(edits, ["a", "b"], [2, 1]):
    assert edit == ref.read_text().replace(f"[{high}:0] {name};", f"[{high-1}:0] {name};")
    path = work / "narrowed.sv"
    path.write_text(edit)
    subprocess.check_output(["./vrs", "inspect", "--top", "two", path])
    assert run("--assume", "high_bit_zero", "--candidate", path) == [f"{name}[{high}] == 1'b0"]
    path.write_text(edit + "// unrelated edit\n")
    assert run("--assume", "high_bit_zero", "--candidate", path) == []
PY
