"""End-to-end VRS proposal regression. Run from any directory with Python 3."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
VRS = HERE.parent / "vrs"
EBMC = os.getenv("EBMC", "ebmc")


def propose(source, *options):
    output = subprocess.check_output(
        [VRS, "propose", "--top", "counter", *options, source], timeout=10)
    result = json.loads(output)
    assert result["status"] == "unverified"
    assert result["target"] == result["top"] == "counter"
    return result["proposals"]


def check(directory, mutant=False, conflict=False):
    directory.mkdir()
    original = (HERE / "counter.sv").read_text()
    if mutant:
        # Reduction AND is width-sensitive even if the lost bit was zero.
        original = original.replace("|q", "&q")
    source = directory / "counter.sv"
    source.write_text(original)
    candidate, = propose(source, "--transform", "narrow")
    assert candidate == original.replace("reg [2:0]", "reg [1:0]")
    edit = directory / "edited.sv"
    edit.write_text(candidate)
    guard, = propose(source, "--assume", "high_bit_zero", "--candidate", edit)
    assert guard == "q[2] == 1'b0"
    assert not propose(source, "--assume", "high_bit_zero", "--candidate", source)
    assert source.read_text() == original
    # Rename only the module for co-elaboration. Qualify the emitted predicate
    # at each reference instance in the product, never at the variant.
    (directory / "variant.sv").write_text(candidate.replace("module counter(", "module edited(", 1))
    product = (HERE / "product.sv").read_text()
    for ref in ("ref_free", "ref_parent"):
        condition = f"({ref}.{guard})"
        if conflict:
            condition = f"({condition} && !{condition})"
        product = product.replace(ref + ".GUARD", condition)
    (directory / "product.sv").write_text(product)
    command = [EBMC, "counter.sv", "variant.sv", "product.sv", "--top", "product",
               "--bdd", "--trace", "--json-result", "results.json"]
    with (directory / "ebmc.log").open("w") as log:
        proc = subprocess.run(command, cwd=directory, stdout=log, stderr=subprocess.STDOUT, timeout=30)
    assert proc.returncode in (0, 10), (directory / "ebmc.log").read_text()[-1200:]
    expected = {"conditional_eq": "REFUTED" if mutant else "PROVED",
                "unrestricted_eq": "REFUTED", "useful": "PROVED",
                "parent_guarantee": "PROVED", "service": "PROVED",
                "composed_eq": "REFUTED" if mutant else "PROVED"}
    if conflict:
        # The conditional proof survives an impossible guard. Acceptance must fail.
        expected.update(parent_guarantee="REFUTED", useful="REFUTED")
    assert (directory / "results.json").is_file()
    for prop in json.loads((directory / "results.json").read_text())["properties"]:
        key = prop["identifier"].removeprefix("Verilog::$root.product.")
        print(directory.name, key, prop["status"])
        assert expected.pop(key) == prop["status"], key
        if (key in ("service", "useful")) == (prop["status"] == "PROVED"):
            assert prop["trace"]["states"]
    assert not expected, expected


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, help="retain products, logs and EBMC JSON here")
    args = parser.parse_args()
    if not __debug__:
        raise SystemExit("Tests require Python assertions")
    if os.path.dirname(EBMC):
        EBMC = str(Path(EBMC).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        root = args.out or Path(tmp)
        root.mkdir(exist_ok=True, parents=True)
        check(root / "counter", False)
        check(root / "reduction_and", mutant=True)
        check(root / "contradiction", conflict=True)
