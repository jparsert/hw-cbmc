"""End-to-end VRO inspection checks. Run with make -C src/vro test."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
VRO = HERE.parents[1] / "src/vro/vro"
DATAPATH = HERE / "datapath.sv"
HIERARCHY = (
    "--top", "top", "-I", HERE / "include", "-D", "LARGE=16",
    HERE / "leaf.sv", HERE / "top.sv",
)


class Inspection(unittest.TestCase):
    def invoke(self, *args, success=True, code=None, error=None):
        # No EBMC binary, helper programs or scratch RTL in the run directory.
        with tempfile.TemporaryDirectory() as work:
            result = subprocess.run(
                [VRO, *args], cwd=work, env={"PATH": ""}, capture_output=True,
                text=True, timeout=15, check=False,
            )
            self.assertEqual(list(Path(work).iterdir()), [])
        if error is not None:
            self.assertIn(error, result.stderr)
        if code is not None:
            self.assertEqual(result.returncode, code, result.stderr)
        elif success:
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            self.assertGreater(result.returncode, 0, result.stderr)
        return result.stdout

    def test_sharing(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            def run(top, objective="power", *extra):
                path = folder / "stats.json"
                self.invoke("--optimise", "--share", "--top", top,
                            "--target-instance", top+".u", "--objective", objective,
                            "--stats-file", path, HERE/"sharing.sv", *extra)
                return json.loads(path.read_text())

            for top, arch in (("exclusive", "direct"), ("overlap", "double-second")):
                report = run(top, "power", "--export-dir", folder/top)
                self.assertEqual(report["accepted"], 1)
                trial, = report["trials"]
                self.assertEqual(trial["architecture"], arch)
                self.assertEqual(trial["proof_method"], "product")
                for stage in ("context", "equivalence"):
                    self.assertEqual(trial[stage][-1]["status"], "PROVED")
                self.assertNotEqual(trial["target"], trial["other_target"])
                self.assertEqual(trial["shared_unit"].count("*"), 1)
                for key in ("replacement", "second_replacement"):
                    self.assertIn("vro::shared", trial[key])
                self.assertTrue((folder/top/"optimized.v").is_file())
                self.assertGreater(report["statistics"]["sharing_samples"], 0)

            self.assertEqual(run("dependency_check")["statistics"]["sharing_pairs"], 0)
            unsafe = run("unrestricted")
            self.assertEqual(unsafe["statistics"]["sharing_impossible"], 3)
            self.assertEqual(unsafe["trials"], [])
            self.assertEqual(run("exclusive", "performance")["accepted"], 0)
            limited = run("exclusive", "power", "--branch-limit", "1")
            self.assertEqual(limited["statistics"]["sharing_guesses"], 1)
            self.assertEqual(limited["accepted"], 0)
            self.invoke("--share", HERE/"sharing.sv", success=False)

    def test_branch_queries(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "stats.json"
            def run(top, *extra):
                self.invoke("--optimise", "--top", top, HERE / "branches.sv",
                            "--target-instance", top+".u", "--objective", "power",
                            "--stats-file", log, *extra)
                return json.loads(log.read_text())

            for top, kind, reasoning in (
                    ("bounded_pair", "branch-guard", "parent_combinational"),
                    ("tracking", "branch-guard", "sequential"),
                    ("conditional_equal", "branch-equality", "parent_combinational"),
                    ("guarded_order", "branch-implication", "parent_combinational")):
                with self.subTest(top=top):
                    report = run(top)
                    self.assertTrue(any(q["kind"] == kind and q["reasoning"] == reasoning
                                        for q in report["branch_queries"]))
                    trial = next(t for t in report["trials"] if t["method"] == "branch-elimination")
                    for stage in ("context","equivalence"):
                        self.assertEqual(trial[stage][-1]["status"], "PROVED")
                    if top == "conditional_equal":
                        self.assertTrue(trial["accepted"])
                        self.assertEqual(report["statistics"]["branch_accepted"], 1)
            unsafe = run("unrestricted_pair")
            self.assertEqual(unsafe["accepted"], 0)
            self.assertEqual(unsafe["statistics"]["branch_refuted"], 4)
            self.assertFalse(run("tracking","--branch-limit","0")["branch_queries"])
            limited = run("tracking","--branch-limit","1")
            self.assertEqual(len(limited["branch_queries"]), 1)
            self.assertGreater(limited["statistics"]["branch_skipped"], 0)
            self.invoke("--optimise","--top","bounded_pair",HERE/"branches.sv",
                        "--target-instance","bounded_pair.u","--stats-file",log,
                        "--export-dir",directory,success=False)
            self.assertEqual(json.loads(log.read_text())["top"],"bounded_pair")

    def test_branch_counterexample_frames(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory)/"branch.json"
            self.invoke("--optimise", "--depth", "3", "--top", "delayed_order",
                        "--target-instance", "delayed_order.u", "--stats-file", log,
                        HERE/"branches.sv", code=11)
            report = json.loads(log.read_text())
            self.assertEqual(report["statistics"]["branch_initial_cex"],2)
            self.assertEqual(report["statistics"]["branch_later_cex"],2)
            for q in report["branch_queries"]:
                self.assertEqual(q["state_dependencies"],["Verilog::$root.delayed_order.count"])
                self.assertEqual(q["attempts"][-1]["depth"],3)
                self.assertIn(q["failing_frame"],(0,2))
                self.assertGreater(q["cone_comparisons"],0)

    def test_observable_branch(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory)/"stats.json"
            def run(top,*flags):
                self.invoke("--optimise","--top",top,HERE/"observable.sv",
                            "--target-instance",top+".u","--objective","power",
                            "--stats-file",log,*flags)
                return json.loads(log.read_text())

            def observations(report):
                return [q for q in report["branch_queries"] if "observation_status" in q]

            plain = run("masked","--no-observability")
            self.assertFalse(observations(plain))
            self.assertFalse(plain["accepted"])
            for top in ("masked","guarded_capture","reconvergent","temporal"):
                with self.subTest(top=top):
                    report = run(top)
                    edit = next(t for t in report["trials"] if t["method"]=="observable-branch")
                    q = report["branch_queries"][edit["branch_query"]]
                    self.assertEqual(q["status"],"REFUTED")
                    self.assertEqual(q["observation_status"],"PROVED")
                    self.assertEqual(q["observation_reasoning"],
                                     "sequential" if top=="temporal" else "parent_combinational")
                    self.assertEqual(bool(q["observation_updates"]),top=="guarded_capture")
                    for stage in ("context","equivalence"):
                        self.assertEqual(edit[stage][-1]["status"],"PROVED")
                    if top=="masked":
                        self.assertTrue(edit["accepted"])
                        self.assertEqual(len(report["branch_queries"]),len(plain["branch_queries"]))
            for top in ("exposed","capture","mixed_capture"):
                unsafe = run(top)
                self.assertEqual(unsafe["accepted"],0)
                self.assertEqual(unsafe["statistics"]["branch_observation_refuted"],2)
                for q in observations(unsafe):
                    # The returned witness need not be shortest.
                    self.assertIn(q["observation_failing_frame"],range(unsafe["depth"]+1))
                    if top=="mixed_capture":
                        self.assertTrue(q["observation_outputs"] and q["observation_updates"])
            self.assertEqual(run("async_control")["statistics"]["branch_observation_skipped"],2)
            combined = run("interaction")
            rejected = next(t for t in combined["trials"] if t["outcome"]=="equivalence_refuted")
            self.assertFalse(rejected["accepted"])
            self.assertEqual(rejected["proof_method"],"product")
            self.assertEqual(rejected["context"][-1]["status"],"PROVED")

    def test_repair_and_divergence(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            def run(top, *flags):
                path = folder / "stats.json"
                self.invoke("--optimise", "--top", top, "--target-instance", top+".u",
                            "--objective", "power", "--stats-file", path,
                            HERE/"repair.sv", *flags)
                return json.loads(path.read_text())

            for top, method, switch in (
                    ("twice", "cegis-arm", "--no-cegis"),
                    ("bubble", "sequential-branch", "--no-sequential")):
                with self.subTest(top=top):
                    rtl = folder / top
                    clock = ["--export-clock", "clk"] if top=="bubble" else []
                    report = run(top, "--export-dir", rtl, *clock)
                    self.assertEqual(json.loads((rtl/"export.json").read_text())["round_trip"], "PROVED")
                    trial, = [t for t in report["trials"] if t["accepted"]]
                    self.assertEqual(trial["method"], method)
                    for stage in ("context", "equivalence"):
                        self.assertEqual(trial[stage][-1]["status"], "PROVED")
                    if top=="twice":
                        self.assertIn("<<", trial["replacement"])
                        query = report["branch_queries"][trial["cegis_query"]]
                        self.assertGreater(query["cegis_samples"], 0)
                        self.assertGreater(query["cegis_pruned"], 0)
                    self.assertEqual(run(top, switch)["accepted"], 0)
            free = run("unrestricted")
            self.assertGreater(free["statistics"]["branch_cegis_samples"], 0)
            self.assertEqual(free["accepted"], 0)
            exposed = run("leak")
            self.assertEqual(exposed["statistics"]["branch_payload_tried"], 2)
            self.assertEqual(exposed["accepted"], 0)
            for trial in exposed["trials"]:
                self.assertEqual(trial["outcome"], "context_refuted")

                self.assertEqual(trial["difference"], "output")
                self.assertTrue(trial["signal"].endswith(".y"))
            hidden = run("hidden_copy", "--payload-depth", "4")
            self.assertTrue(hidden["trials"])
            for trial in hidden["trials"]:
                self.assertEqual(trial["difference"], "state")
                self.assertTrue(trial["signal"].endswith(".saved"))
                self.assertGreaterEqual(trial["frame"], 2)

    def test_finite_product(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            def run(top, *flags):
                path = folder / "stats.json"
                self.invoke("--optimise", "--top", top, "--target-instance", top+".u",
                            "--objective", "power", "--stats-file", path,
                            HERE/"repair.sv", *flags)
                return json.loads(path.read_text())
            report = run("small_set", "--export-dir", folder/"rtl")
            stats = report["statistics"]
            self.assertEqual(stats["product_sites"], 2)
            self.assertEqual(stats["product_complete"], 1)
            self.assertEqual(stats["product_reused"], 1)
            self.assertEqual(report["accepted"], 2)
            for trial in report["trials"]:
                if trial["accepted"]:
                    self.assertEqual(trial["method"], "finite-product")
                    self.assertIn("<<", trial["replacement"])
                    self.assertIn("+", trial["replacement"])
                    for stage in ("context", "equivalence"):
                        self.assertEqual(trial[stage][-1]["status"], "PROVED")
            self.assertEqual(run("small_set", "--domain-limit", "0")["accepted"], 0)
            free = run("unrestricted", "--domain-limit", "1")
            self.assertEqual(free["statistics"]["product_domains"], 1)
            self.assertEqual(free["statistics"]["product_complete"], 0)
            self.assertEqual(free["accepted"], 0)

    def test_opportunities(self):
        src = HERE / "repair.sv"
        roots = json.loads(self.invoke("--roots",src))
        self.assertIn("twice",roots)
        self.assertNotIn("arithmetic_arm",roots)
        inventory = json.loads(self.invoke("--opportunities","--json","--top","twice",src))
        site, = [s for s in inventory if s["operation"]=="multiply"]
        self.assertEqual(site["contexts"],["twice","twice.u"])
        self.assertEqual(site["width"],8)
        self.assertEqual(site["guards"],["twice.u.sel"])
        self.assertEqual(site["path"],[1])
        self.assertIn("finite-product",site["methods"])
        self.assertGreater(site["energy_fj"],0)
        flat = json.loads(self.invoke("--opportunities","--top","products",src))
        self.assertEqual(len(flat),2)
        self.assertTrue(all(s["contexts"]==["products"] for s in flat))
        self.invoke("--opportunities","--optimise","--top","products",src,success=False)
        self.invoke("--optimise","--top","products","--target","products.y",src)
        self.invoke("--optimise","--top","small_set","--target-instance","small_set.u",
                    "--target","small_set.k",src,success=False,error="outside selected instance")
        with tempfile.TemporaryDirectory() as work:
            path = Path(work)/"stats.json"
            self.invoke("--optimise","--top","small_set","--target","small_set.u.y",
                        "--objective","power","--stats-file",path,src)
            edits = [t["target"] for t in json.loads(path.read_text())["trials"] if t["accepted"]]
            self.assertEqual(edits,["Verilog::$root.small_set.u.y"])

    def test_demand_and_shifts(self):
        src = HERE / "demand.sv"
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            def run(top,*flags):
                path = folder / "stats.json"
                self.invoke("--optimise","--top",top,"--stats-file",path,src,*flags)
                return json.loads(path.read_text())
            def inventory(top):
                return json.loads(self.invoke("--opportunities","--top",top,src))
            for top, bits in (("low",4),("high",8)):
                mul, = [s for s in inventory(top) if s["operation"]=="multiply"]
                self.assertEqual(mul["demanded_low_bits"],bits)
            low = run("low","--target-instance","low.u","--objective","power",
                      "--export-dir",folder/"low")
            edit, = [t for t in low["trials"] if t["accepted"]]
            self.assertEqual((edit["method"], edit["new_width"]),("result-precision",4))
            high = run("high","--target-instance","high.u")
            self.assertFalse(any(t["method"]=="result-precision" for t in high["trials"]))
            align = run("aligned","--target-instance","aligned.u","--export-dir",folder/"aligned")
            shift, = [t for t in align["trials"] if t["accepted"]]
            self.assertEqual(shift["method"],"finite-shift")
            for name in ("aligned","low"):
                info = json.loads((folder/name/"export.json").read_text())
                self.assertEqual(info["round_trip"],"PROVED")
            self.assertEqual(run("aligned","--domain-limit","0")["statistics"]["shift_domains"],0)
            free = run("barrel")
            self.assertEqual(free["statistics"]["shift_complete"],0)
            report = run("aligner","--target-instance","aligner.u")
            self.assertEqual(report["statistics"]["shift_domains"],1)
            trials = [t for t in report["trials"] if t["method"]=="finite-shift"]
            self.assertEqual(len(trials),3)
            for t in trials + [edit,shift]:
                for stage in ("context","equivalence"):
                    self.assertEqual(t[stage][-1]["status"],"PROVED")
            products = [s for s in inventory("classify") if s["operation"]=="multiply"]
            variable = [s for s in products if s["classification"]=="variable"]
            self.assertEqual(len(variable),2)
            self.assertEqual(len({s["expression_id"] for s in variable}),1)
            distance, = [s for s in products if s["role"]=="shift_distance"]
            self.assertNotIn("finite-product",distance["methods"])
            self.assertEqual(distance["classification"],"constant_operand")

    def test_compound_domain(self):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work)/"stats.json"
            self.invoke("--optimise","--top","lane_parent","--target-instance","lane_parent.u",
                        "--stats-file",path,HERE/"demand.sv")
            report = json.loads(path.read_text())
            self.assertEqual(report["statistics"]["shift_complete"],1)
            domain = [d for d in report["discovery"] if d["kind"]=="finite-domain"]
            self.assertEqual([d["status"] for d in domain],["REFUTED","PROVED"])
            self.assertIn("== 32",domain[-1]["predicate"])
            self.assertEqual(domain[0]["sample_value"],"32")
            trial, = report["trials"]
            self.assertEqual(trial["proof_method"],"rhs-congruence")
            self.assertEqual(trial["equivalence"][-1]["status"],"PROVED")

    @unittest.skipUnless(sys.platform=="linux","requires Linux worker")
    def test_candidate_deadline(self):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work)/"stats.json"
            self.invoke("--optimise","--top","leak","--target-instance","leak.u",
                        "--candidate-ms","1","--stats-file",path,HERE/"repair.sv",code=11)
            report = json.loads(path.read_text())
            self.assertEqual(report["status"],"inconclusive")
            self.assertEqual(report["accepted"],0)
            self.assertEqual(len(report["trials"]),2)
            self.assertTrue(any(t["outcome"]=="candidate_timeout" for t in report["trials"]))
            for trial in report["trials"]:
                self.assertGreater(trial["verification_seconds"],0)
                self.assertFalse(trial["accepted"])

    def test_driver(self):
        self.assertIn("Verified RTL Optimisation", self.invoke("--help"))
        self.assertIn("EBMC", self.invoke("--version"))
        for flag, text in [
            ("--show-modules", "Verilog::comb"),
            ("--show-module-hierarchy", "comb comb"),
            ("--show-rtl", "comb.product"),
            ("--show-trans", "State constraints"),
        ]:
            self.assertIn(text, self.invoke(flag, HERE / "comb.sv"))

    def test_instances(self):
        output = self.invoke("--inspect", "--json", *HIERARCHY)
        self.assertEqual(output, self.invoke("--json", *HIERARCHY))
        report = json.loads(output)
        self.assertEqual(report["mode"], "inspection")
        self.assertEqual(report["total_states"], 2)
        self.assertEqual(report["known_state_bits"], 24)
        self.assertEqual(report["unknown_widths"], 0)
        left, right = report["states"]
        self.assertEqual(left["id"], "Verilog::$root.top.left.q")
        self.assertEqual(right["id"], "Verilog::$root.top.right.q")
        self.assertEqual((left["bits"], right["bits"]), (8, 16))
        self.assertEqual(left["dependencies"], ["Verilog::$root.top.left.data"])
        one = json.loads(self.invoke("--json", "--target", right["id"], *HIERARCHY))
        self.assertEqual(one["states"], [right])
        self.assertEqual(one["wires"], [])
        self.assertEqual(one["known_state_bits"], 24)

    def test_catalogue(self):
        rows = json.loads(self.invoke("--catalogue", *HIERARCHY))
        leaves = [node for node in rows if node["module"] == "leaf"]
        self.assertEqual(len(leaves), 2)
        for node, width in zip(leaves, [8, 16]):
            self.assertEqual(node["constants"]["W"], str(width))
            self.assertEqual(node["parent"], "top")
            ports = {p["name"]: p for p in node["ports"]}
            self.assertEqual(ports["data"]["bits"], width)
            self.assertEqual(ports["data"]["direction"], "input")
            self.assertEqual(ports["q"]["direction"], "output")
            self.assertEqual(ports["data"]["id"], node["id"] + ".data")

    def test_result_file(self):
        with tempfile.TemporaryDirectory() as directory:
            result = Path(directory) / "report.json"
            args = ("--optimise", "--top", "controls", HERE / "contracts.sv",
                    "--objective", "power", "--target-instance", "controls.u")
            self.invoke(*args, "--result-file", result)
            report = json.loads(result.read_text())
            self.assertEqual(report["schema"], "vro.optimisation.v1")
            self.assertEqual(report["top"], "controls")
            self.assertEqual(report["status"], "improved")
            self.assertGreater(report["wall_seconds"], 0)
            self.assertLess(report["final"]["power_mw"], report["original"]["power_mw"])
            trial, = report["trials"]
            self.assertTrue(trial["accepted"])
            for stage in ("context", "equivalence"):
                self.assertEqual(trial[stage][-1]["status"], "PROVED")
                self.assertGreaterEqual(trial[stage][-1]["wall_seconds"], 0)
            facts = {row["predicate"] for row in report["discovery"]
                     if row["status"] == "PROVED"}
            self.assertTrue(set(trial["support"]) <= facts)
            self.invoke("--narrow", "--top", "unrestricted", DATAPATH,
                        "--width", "8", "--result-file", result)
            report = json.loads(result.read_text())
            self.assertEqual(report["status"], "retained")
            self.assertEqual(report["original"], report["final"])
            self.assertEqual(report["trials"][0]["equivalence"], [])
            self.invoke("--optimise", "--top", "delayed", HERE / "contracts.sv",
                        "--depth", "1", "--target-instance", "delayed.u",
                        "--result-file", result, code=11)
            self.assertEqual(json.loads(result.read_text())["status"], "inconclusive")
            self.invoke(*args, "--result-file", directory,
                        error="Failed to write VRO result file", success=False)
            self.invoke("--inspect", "--top", "controls", HERE / "contracts.sv",
                        "--result-file", result, success=False)

    def test_guided_control(self):
        args = ("--optimise", "--top", "modes", HERE / "contracts.sv",
                "--objective", "power", "--target-instance")
        log = self.invoke(*args, "modes.restricted", "--show-trans")
        self.assertIn("Uses: !(issue && scale)", log)
        self.assertIn("Accepted: Verilog::$root.modes.restricted.result", log)
        self.assertIn("Context: GUARANTEED", log)
        self.assertIn("Unconditional model equivalence: PROVED", log)
        self.assertIn("Accepted edits: 1", log)
        self.assertIn("modes.general.a * modes.general.b", log)
        self.assertNotIn("modes.restricted.a * modes.restricted.b", log)
        other = self.invoke(*args, "modes.general")
        self.assertIn("Original retained", other)
        self.assertNotIn("Uses:", other)
        # The sibling multiplier still determines the critical path.
        tie = self.invoke(*args[:4], "--target-instance", "modes.restricted")
        self.assertIn("Rejected: no estimated delay reduction", tie)
        self.assertIn("Original retained", tie)

    def test_guided_boolean_order(self):
        top = "always_ready_when_valid"
        log = self.invoke("--optimise", "--top", top, HERE / "contracts.sv",
                          "--objective", "power", "--target-instance", top + ".u",
                          "--show-trans")
        self.assertEqual(log.count("Uses: !valid || ready"), 2)
        self.assertEqual(log.count("Unconditional model equivalence: PROVED"), 2)
        self.assertIn("Accepted edits: 2", log)
        self.assertIn(f"{top}.u.fire == {top}.u.valid", log)
        self.assertIn(f"{top}.u.busy == {top}.u.ready", log)

    def test_guided_unknown(self):
        # valid becomes true later. An unresolved !valid must never drive an edit.
        log = self.invoke("--optimise", "--top", "delayed", HERE / "contracts.sv",
                          "--depth", "1", "--target-instance", "delayed.u", code=11)
        self.assertIn("unknown=3", log)
        self.assertNotIn("Uses: !valid", log)
        self.assertIn("Original retained", log)

    def operand_report(self, top, child, depth=1, code=0):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / "report.json"
            self.invoke("--optimise", "--top", top, HERE / "operand.sv",
                        "--target-instance", f"{top}.{child}",
                        "--depth", str(depth), "--objective", "power",
                        "--result-file", path, code=code)
            return json.loads(path.read_text())

    def test_demand_driven_operand(self):
        report = self.operand_report("guarded_steps", "restricted")
        # No unconditional input property is needed to trigger the search.
        proved = [f for f in report["discovery"] if f["status"] == "PROVED"]
        fact, = proved
        self.assertEqual(fact["kind"], "conditional-constant")
        for token in ("active", "increase", "step", "7"):
            self.assertIn(token, fact["predicate"])
        trial, = report["trials"]
        self.assertEqual(trial["method"], "operand-specialisation")
        self.assertEqual(trial["support"], [fact["predicate"]])
        self.assertEqual(trial["context"][-1]["status"], "PROVED")
        self.assertEqual(trial["equivalence"][-1]["status"], "PROVED")
        self.assertTrue(trial["accepted"])
        self.assertLess(report["final"]["power_mw"], report["original"]["power_mw"])

    def test_delayed_signed_operand(self):
        report = self.operand_report("late_activation", "u", depth=2)
        fact, = [f for f in report["discovery"] if f["kind"] == "conditional-constant"]
        self.assertEqual(fact["activation_frame"], 2)
        self.assertIn("-5", fact["predicate"])
        trial, = report["trials"]
        self.assertTrue(trial["accepted"])
        self.assertEqual(trial["equivalence"][-1]["status"], "PROVED")

    def test_conditional_operand_range(self):
        report = self.operand_report("limited_step", "u")
        facts = report["discovery"]
        self.assertTrue(any(f["kind"] == "conditional-constant" and
                            f["status"] == "REFUTED" for f in facts))
        proved = [f["predicate"] for f in facts if f["status"] == "PROVED"]
        trial, = report["trials"]
        self.assertEqual(trial["method"], "operand-specialisation")
        self.assertTrue(trial["accepted"])
        self.assertEqual(trial["equivalence"][-1]["status"], "PROVED")
        bound, = trial["support"]
        self.assertIn(bound, proved)
        self.assertIn("step << 5", bound)
        self.assertIn("active", bound)

    def test_reject_unsafe_operand(self):
        for top, child, depth, code, status in (
                ("guarded_steps", "unrestricted", 1, 0, "REFUTED"),
                ("varying_step", "u", 1, 11, "UNKNOWN"),
                ("varying_step", "u", 4, 0, "REFUTED"),
                ("no_sub", "u", 1, 0, None)):
            with self.subTest(top=top, depth=depth):
                report = self.operand_report(top, child, depth, code)
                facts = [f["status"] for f in report["discovery"]
                         if f["kind"] == "conditional-constant"]
                self.assertEqual(facts, [status] if status else [])
                self.assertFalse(any(t["method"] == "operand-specialisation"
                                     for t in report["trials"]))

    def test_guided_arithmetic(self):
        args = ("--optimise", "--top", "bounded", DATAPATH, "--width", "8")
        self.assertIn("Target instance: bounded\n", self.invoke(*args))
        self.invoke(*args, "--target-instance", "bounded.dut", "--narrow",
                    success=False)
        log = self.invoke(*args, "--target-instance", "bounded.dut")
        self.assertIn("Accepted: Verilog::$root.bounded.dut.product", log)
        self.assertEqual(log.count("Uses: "), 2)
        self.assertNotIn("Uses: ((c ", log)
        self.assertIn("Unconditional model equivalence: PROVED", log)

    def range_report(self, top, mode="cached", *args, design="ranges.sv", code=0):
        with tempfile.TemporaryDirectory() as work:
            result = Path(work) / "report.json"
            self.invoke("--top", top, HERE / design, "--range-search", mode,
                        "--result-file", result, "--objective", "power",
                        *args, code=code)
            report = json.loads(result.read_text())
            self.assertEqual(report["range_search"], mode)
            for trial in report["trials"]:
                if trial["accepted"]:
                    for stage in ("context", "equivalence"):
                        self.assertEqual(trial[stage][-1]["status"], "PROVED")
            return report

    def operand_width_report(self, top, *extra):
        with tempfile.TemporaryDirectory() as work:
            result = Path(work) / "report.json"
            self.invoke("--top", top, HERE / "operand_width.sv", "--arithmetic",
                        "operands", "--result-file", result, "--objective", "power",
                        *extra)
            report = json.loads(result.read_text())
            self.assertEqual(report["range_search"], "cached")
            for trial in report["trials"]:
                if trial["method"] == "operand-narrowing":
                    self.assertEqual(trial["context"][-1]["status"], "PROVED")
                    self.assertEqual(trial["equivalence"][-1]["status"], "PROVED")
            return report

    def test_operand_width_signed_and_unsigned(self):
        for top, args in (("signed_ops", ("--narrow",)),
                          ("bounded_ops", ("--optimise", "--target-instance", "bounded_ops.u"))):
            with self.subTest(top=top):
                report = self.operand_width_report(top, *args)
                sites = report["operand_sites"]
                self.assertEqual(len(sites), 3)
                for site in sites:
                    self.assertEqual((site["left"], site["right"]), (3, 5))
                    self.assertEqual(site["signed"], top == "signed_ops")
                    self.assertEqual(site["intermediate"], 8 if site["operator"] == "*" else 6)
                self.assertEqual(sum(t["method"] == "operand-narrowing"
                                     for t in report["trials"]), 3)
                self.assertGreater(report["statistics"]["operand_accepted"], 0)

    def test_operand_width_guards(self):
        report = self.operand_width_report("guarded_ops", "--narrow")
        site, = report["operand_sites"]
        self.assertEqual((site["left"], site["right"], site["intermediate"]), (3, 5, 8))
        self.assertEqual(report["statistics"]["operand_conditional"], 1)
        self.assertTrue(report["trials"])
        inactive = self.operand_width_report("inactive_ops", "--narrow",
                                             "--target-instance", "inactive_ops.u")
        self.assertFalse(inactive["trials"])
        self.assertTrue(any(q["kind"] == "inactive" and q["status"] == "PROVED"
                            for q in inactive["range_queries"]))

    def test_operand_width_overflow(self):
        for top, widths in (("wrapping_ops", (6, 6, 8)), ("asymmetric_ops", (16, 3, 16))):
            report = self.operand_width_report(top, "--narrow")
            site, = report["operand_sites"]
            self.assertEqual((site["left"], site["right"], site["intermediate"]), widths)
            self.assertTrue(report["trials"])
        unrestricted = self.operand_width_report("operations", "--narrow")
        self.assertFalse(unrestricted["trials"])

    def test_operand_width_scope(self):
        report = self.operand_width_report("separate_guards", "--narrow")
        sites = {s["operator"]: s for s in report["operand_sites"]}
        self.assertEqual(sites["*"]["intermediate"], 8)
        self.assertEqual((sites["-"]["left"], sites["-"]["right"]), (16, 16))
        self.assertEqual(report["statistics"]["operand_proposals"], 1)

    def test_operand_width_sequential(self):
        report = self.operand_width_report(
            "sequential_operands", "--narrow", "--target",
            "Verilog::$root.sequential_operands.y", "--width", "3")
        site, = report["operand_sites"]
        self.assertEqual((site["left"], site["right"], site["intermediate"]), (3, 16, 16))
        trial, = report["trials"]
        self.assertEqual(trial["proof_method"], "rhs-congruence")
        self.assertEqual(trial["equivalence"][-1]["depth"], 0)
        self.assertGreater(trial["context"][-1]["depth"], 1)
        baseline = self.operand_width_report(
            "sequential_operands", "--narrow", "--target",
            "Verilog::$root.sequential_operands.y", "--width", "3",
            "--no-compositional", "--candidate-ms", "0")
        whole, = baseline["trials"]
        self.assertEqual(whole["proof_method"], "product")
        self.assertGreater(whole["equivalence"][-1]["depth"], 1)
        self.assertEqual(whole["outcome"], trial["outcome"])

    def test_operand_width_static_indices(self):
        report = self.operand_width_report("genvar_indices", "--narrow")
        self.assertFalse(report["trials"])
        self.assertFalse(report["range_queries"])
        self.assertEqual(report["statistics"]["operand_literal_only"],
                         len(report["operand_sites"]))

    def test_operand_width_literal(self):
        report = self.operand_width_report("literal_ops", "--narrow")
        self.assertEqual(report["statistics"]["operand_literal_only"], 1)
        self.assertFalse(report["trials"])

    def test_operand_width_nested(self):
        report = self.operand_width_report("nested_ops", "--narrow")
        self.assertEqual({s["operator"] for s in report["operand_sites"]}, {"+", "*"})
        self.assertEqual(report["statistics"]["operand_conditional"], 2)
        self.assertTrue(any(s["operator"] == "*" and s["intermediate"] == 8
                            for s in report["operand_sites"]))
        self.invoke("--arithmetic", "operands", "--narrow", "--range-search", "baseline",
                    "--top", "operations", HERE / "operand_width.sv", success=False)

    def test_range_widths(self):
        for top, expected in (("adaptive", 10), ("difference", 5)):
            report = self.range_report(top, "adaptive", "--narrow", design="datapath.sv")
            self.assertEqual(report["trials"][0]["new_width"], expected)
            self.assertEqual(report["range_queries"][0]["signed"], top == "difference")
        fixed = self.range_report("adaptive", "direct", "--narrow", "--width", "9",
                                  design="datapath.sv")
        self.assertFalse(fixed["trials"])
        self.assertEqual(fixed["range_queries"][0]["status"], "REFUTED")

    def test_range_guard(self):
        for top in ("guarded_range", "inactive_range"):
            report = self.range_report(top, "cached", "--optimise",
                                       "--target-instance", top + ".u")
            branches = [t for t in report["trials"] if t["method"] == "conditional-narrowing"]
            if top == "guarded_range":
                self.assertEqual(branches[0]["new_width"], 5)
                self.assertEqual(branches[0]["context"][-1]["status"], "PROVED")
            else:
                self.assertFalse(branches)
                self.assertTrue(any(q["kind"] == "inactive" and q["status"] == "PROVED"
                                    for q in report["range_queries"]))

    def test_range_cache(self):
        uncached = self.range_report("repeated", "adaptive", "--narrow")
        cached = self.range_report("repeated", "cached", "--narrow")
        self.assertEqual(uncached["final"], cached["final"])
        self.assertGreater(cached["statistics"]["range_cache_hits"], 0)
        self.assertLess(cached["statistics"]["range_attempts"],
                        uncached["statistics"]["range_attempts"])

    def test_range_witness(self):
        report = self.range_report("seeded", "cached", "--narrow", design="datapath.sv")
        query = report["range_queries"][0]
        self.assertEqual(query["minimum_required"], 11)
        self.assertEqual(query["witness_frame"], 0)
        self.assertEqual(report["trials"][0]["new_width"], 11)

    def test_unresolved_range(self):
        report = self.range_report("sequential_range", "cached", "--narrow",
                                   "--width", "2", "--depth", "1", code=11)
        self.assertEqual(report["range_queries"][0]["status"], "UNKNOWN")
        self.assertFalse(report["trials"])
        report = self.range_report("sequential_range", "cached", "--narrow",
                                   "--width", "2", "--max-depth", "8")
        self.assertEqual(report["range_queries"][0]["status"], "REFUTED")
        self.assertFalse(report["trials"])

    def test_contract_discovery(self):
        args = ("--top", "controls", HERE / "contracts.sv",
                "--target-instance", "controls.u")
        goal = "(!valid || ready) && delta < 8"
        report = json.loads(self.invoke(*args, "--discover", "--goal", goal))
        results = {r["predicate"]: r["status"] for r in report["obligations"]}
        self.assertEqual(results["!(valid && blocked)"], "PROVED")
        self.assertEqual(results["!valid || ready"], "PROVED")
        self.assertEqual(results["!ready || valid"], "REFUTED")
        self.assertNotIn("!ready || valid", report["contract"])
        self.assertTrue(report["sufficient"])
        self.assertEqual(len(report["synthesized"]), 2)
        clauses = [arg for c in report["synthesized"] for arg in ("--audit", c)]
        replay = json.loads(self.invoke(*args, *clauses, "--goal", goal))
        self.assertTrue(replay["sufficient"])
        self.assertEqual(replay["context"], "PROVED")

    def test_contract_audit(self):
        args = ("--top", "bounded", DATAPATH, "--target-instance", "bounded.dut")
        good = json.loads(self.invoke(*args, "--audit", "a < 64", "--audit", "a < 16"))
        self.assertEqual(good["irredundant"], ["a < 16"])
        self.assertTrue(good["consistent"])
        self.assertEqual(good["full_control_viability"], "REALIZABLE")
        bad = json.loads(self.invoke(*args, "--audit", "a < 1", "--audit", "a < 16",
                                     "--goal", "a < 32", code=10))
        self.assertEqual(bad["context"], "REFUTED")
        self.assertTrue(bad["consistent"])
        self.assertEqual(bad["suggested_repair"], ["a < 16"])
        contradictory = json.loads(self.invoke(*args, "--audit", "clk", "--audit", "!clk",
                                               "--goal", "a == 0", code=10))
        self.assertFalse(contradictory["consistent"])
        self.assertFalse(contradictory["sufficient"])
        self.assertNotIn("synthesized", contradictory)
        self.invoke(*args, "--audit", "q == 0", success=False, error="Expected an input")
        self.invoke(*args, "--audit", "clk", "--discover", success=False)

    def test_contract_depth(self):
        args = ("--top", "delayed", HERE / "contracts.sv", "--target-instance",
                "delayed.u", "--audit", "!valid")
        self.assertEqual(json.loads(self.invoke(*args, code=11))["context"], "UNKNOWN")
        self.assertEqual(json.loads(self.invoke(*args, "--max-depth", "4", code=10))
                         ["context"], "REFUTED")

    def test_narrowing_contract(self):
        def run(top, code):
            path = top + ".dut"
            return json.loads(self.invoke("--top", top, DATAPATH, "--discover",
                                         "--target-instance", path, "--width", "8",
                                         "--target", "Verilog::$root." + path + ".product",
                                         code=code))
        good = run("bounded", 0)
        self.assertEqual(good["integrated_equivalence"], "PROVED")
        self.assertEqual(len(good["synthesized"]), 2)
        self.assertTrue(good["sufficient"])
        bad = run("unrestricted", 10)
        self.assertFalse(bad["sufficient"])
        self.assertNotIn("integrated_equivalence", bad)
        self.assertNotIn("synthesized", bad)

    def test_combinational(self):
        report = json.loads(self.invoke("--json", HERE / "comb.sv"))
        self.assertEqual(report["states"], [])
        wire, = report["wires"]
        self.assertEqual(wire["bits"], 16)
        self.assertEqual(wire["update"], "*")
        self.assertEqual(wire["dependencies"],
                         ["Verilog::$root.comb.a", "Verilog::$root.comb.b"])
        self.assertIn(wire["id"], self.invoke("--target", wire["id"], HERE / "comb.sv"))

    def test_equivalence(self):
        for args in [(HERE / "comb.sv",), HIERARCHY, (HERE / "pipeline.sv",)]:
            self.assertIn("): PROVED", self.invoke("--check", *args))
        left = ("--check", "--target", "Verilog::$root.top.left.q", *HIERARCHY)
        # Replacing the intermediate port reference by its parent slice is valid.
        self.assertIn("): PROVED", self.invoke(*left, "--replace", "top.d[7:0]"))
        trace = self.invoke(*left, "--replace", "8'd0", "--trace", code=10)
        self.assertIn("): REFUTED", trace)
        self.assertIn("Transition system state 1", trace)
        self.assertIn("vro::candidate::Verilog::$root.top.left.q", trace)

    def test_condition(self):
        args = ("--check", HERE / "comb.sv", "--target",
                "Verilog::$root.comb.product", "--replace", "16'd0")
        self.assertIn("REFUTED", self.invoke(*args, code=10))
        self.assertIn("conditional): PROVED",
                      self.invoke(*args, "--assume", "comb.a == 0"))
        self.assertIn("REFUTED", self.invoke(*args, "--assume", "comb.a == 3", code=10))
        self.invoke(*args, "--assume", "comb.a == 0 && comb.a != 0",
                    success=False, error="Inconsistent initial states")
        self.invoke(*args, "--assume", "comb.product == 0",
                    success=False, error="Unexpected or mistyped signal")

    def test_induction_step_is_not_a_witness(self):
        args = ("--check", HERE / "pipeline.sv", "--target",
                "Verilog::$root.pipeline.hidden", "--replace", "!pipeline.d",
                "--trace", "--depth")
        shallow = self.invoke(*args, "1", code=11)
        self.assertIn("INCONCLUSIVE", shallow)
        self.assertNotIn("Transition system state", shallow)
        deep = self.invoke(*args, "2", code=10)
        self.assertIn("REFUTED", deep)
        self.assertIn("Transition system state 2", deep)

    def test_invalid_edits(self):
        product = ("--check", HERE / "comb.sv", "--target",
                   "Verilog::$root.comb.product", "--replace")
        self.invoke(*product, "comb.a", success=False, error="type mismatch")
        self.invoke(*product, "comb.product", success=False, error="cycle")
        self.invoke("--check", HERE / "contract.sv", success=False,
                    error="Embedded assumptions")
        self.invoke("--check", HERE / "comb.sv", "--target", "comb.a",
                    "--replace", "8'd0", success=False, error="No wire or state")

    def test_estimate(self):
        cost = self.invoke("--estimate", "--process", "28nm", HERE / "comb.sv")
        self.assertIn("FastPPA process: 28nm", cost)
        for metric in ("area_um2", "register_bits", "delay_ps", "energy_fj",
                       "register_area_um2", "combinational_area_um2", "operators"):
            self.assertIn(metric + "=", cost)
        self.assertIn("*[16]=1", cost)
        pair = self.invoke("--estimate", "--check", HERE / "comb.sv",
                           "--target", "Verilog::$root.comb.product",
                           "--replace", "16'd0", "--assume", "comb.a == 0")
        self.assertIn("conditional): PROVED", pair)
        self.assertIn("Original FastPPA:", pair)
        self.assertIn("Candidate FastPPA: area_um2=0 ", pair)

    def test_context_and_conjunction(self):
        good = self.invoke("--top", "bounded", DATAPATH,
                           "--validate", "bounded.dut.a < 16",
                           "--validate", "bounded.dut.b < 16")
        self.assertIn("Context: GUARANTEED", good)
        bad = self.invoke("--top", "unrestricted", DATAPATH, "--trace",
                          "--validate", "unrestricted.dut.a < 16", code=10)
        self.assertIn("Context: REFUTED", bad)
        self.assertIn("Transition system state 0", bad)
        self.assertIn("UNKNOWN (bounded prefix only)", bad)
        conflict = self.invoke("--validate", "comb.a < 10",
                               "--validate", "comb.a >= 10",
                               HERE / "comb.sv", code=10)
        self.assertIn("INCONSISTENT", conflict)

    def test_viability(self):
        # A guard can be maintainable but still exclude allowed behavior.
        conditional = self.invoke("--validate", "!pipeline.hidden",
                                  HERE / "pipeline.sv", code=10)
        self.assertIn("REFUTED", conditional)
        self.assertIn(": REALIZABLE", conditional)
        # One safe step does not suffice for an autonomous two-bit counter.
        args = ("--top", "autonomous", DATAPATH,
                "--validate", "autonomous.count != 3")
        short = self.invoke(*args, code=11)
        self.assertIn("Context: UNKNOWN", short)
        self.assertIn(": UNREALIZABLE", short)
        deep = self.invoke(*args, "--depth", "3", code=10)
        self.assertIn("Context: REFUTED", deep)
        self.assertIn(": UNREALIZABLE", deep)

    def test_instance_scope(self):
        top = ("--top", "siblings", DATAPATH)
        nodes = json.loads(self.invoke("--instances", *top))
        paths = {node["path"]: node for node in nodes}
        self.assertIsNone(paths["siblings"]["parent"])
        self.assertEqual(paths["siblings.u.dut"]["module"], "sum_leaf")
        self.assertEqual(paths["siblings.u2.dut"]["parent"], "siblings.u2")
        args = (*top, "--narrow", "--width", "8", "--objective", "power",
                "--target-instance")
        small = self.invoke(*args, "siblings.u")
        self.assertIn("Accepted edits: 1", small)
        self.assertNotIn("siblings.u2.", small)
        full = self.invoke(*args, "siblings.u2.dut")
        self.assertEqual(full.count("Context: REFUTED"), 1)
        self.assertNotIn("siblings.u.", full)
        self.invoke(*args, "siblings.missing", success=False, error="Unknown instance")
        self.invoke(*args, "siblings.u", "--target", "x", success=False)

    def test_adaptive_induction(self):
        proof = self.invoke("--top", "twostep", DATAPATH,
                            "--validate", "twostep.state != 3", "--max-depth", "8")
        self.assertIn("Induction context k=1 INCONCLUSIVE", proof)
        self.assertIn("Induction context k=2 PROVED", proof)
        self.assertNotIn("k=4", proof)
        counter = self.invoke("--check", HERE / "pipeline.sv", "--target",
                              "Verilog::$root.pipeline.hidden", "--replace",
                              "!pipeline.d", "--max-depth", "8", "--trace", code=10)
        self.assertIn("Induction equivalence k=2 REFUTED", counter)
        self.assertIn("Transition system state 2", counter)
        self.assertNotIn("k=4", counter)
        self.invoke("--check", HERE / "pipeline.sv", "--depth", "4",
                    "--max-depth", "2", success=False)

    def test_concatenated_port(self):
        args = ("--check", "--top", "joined", HERE / "connections.sv", "--target")
        result = (*args, "Verilog::$root.joined.result", "--replace")
        self.assertIn("PROVED", self.invoke(*result, "joined.data"))
        swapped = self.invoke(*result, "{joined.low, joined.high}", code=10)
        self.assertIn("REFUTED", swapped)
        self.invoke(*args, "Verilog::$root.joined.child.word", "--replace",
                    "joined.result", success=False, error="Combinational cycle")

    def test_shared_choices(self):
        args = ("--top", "choices", HERE / "connections.sv")
        self.assertIn("nondet(", self.invoke(*args, "--show-trans"))
        self.assertIn("PROVED", self.invoke(*args, "--check"))
        edit = (*args, "--check", "--target", "Verilog::$root.choices.result",
                "--replace", "choices.data")
        self.assertIn("REFUTED", self.invoke(*edit, code=10))
        self.assertIn("PROVED", self.invoke(*edit, "--assume", "choices.en"))
        claim = self.invoke(*args, "--validate", "choices.result == choices.data", code=10)
        self.assertIn("UNKNOWN (uncontrolled internal choices)", claim)

    def test_independent_choices(self):
        args = ("--top", "independent", HERE / "connections.sv")
        self.assertIn("PROVED", self.invoke(*args, "--check"))
        distinct = self.invoke(*args, "--validate", "independent.a == independent.b", code=10)
        self.assertIn("REFUTED", distinct)
        fresh = self.invoke(*args, "--validate",
                            "!independent.valid || independent.en || independent.a == independent.prev",
                            "--trace", code=10)
        self.assertIn("Transition system state 1", fresh)

    def test_composed_narrowing(self):
        args = ("--narrow", "--width", "8", DATAPATH, "--top")
        good = self.invoke(*args, "bounded", "--show-trans")
        self.assertEqual(good.count("Context: GUARANTEED"), 2)
        self.assertEqual(good.count("Unconditional model equivalence: PROVED"), 2)
        self.assertIn("Accepted edits: 2", good)
        self.assertIn("register_bits=8 ", good)
        self.assertIn("*[8]=1 +[8]=1", good)
        self.assertIn("next(vro::narrow::Verilog::$root.bounded.dut.q)", good)
        delays = [float(line.split("delay_ps=")[1].split()[0])
                 for line in good.splitlines() if " FastPPA: " in line]
        self.assertGreater(delays[0], delays[1])
        self.assertGreater(delays[1], delays[2])
        self.assertEqual(delays[2], delays[3])
        bad = self.invoke(*args, "unrestricted")
        self.assertEqual(bad.count("Context: REFUTED"), 2)
        self.assertNotIn("Trial FastPPA", bad)
        self.assertIn("Original retained", bad)

    def test_width_feedback_and_signedness(self):
        auto = self.invoke("--narrow", DATAPATH, "--top", "adaptive")
        self.assertLess(auto.index("Context: REFUTED"), auto.index("16 -> 12"))
        self.assertIn("Accepted edits: 1", auto)
        signed = ("--narrow", DATAPATH, "--top", "difference", "--width")
        self.assertIn("Original retained", self.invoke(*signed, "4"))
        self.assertIn("-[5]=1", self.invoke(*signed, "5"))

    def test_register_and_target(self):
        guarded = self.invoke("--narrow", "--top", "guarded", DATAPATH,
                              "--width", "10")
        self.assertIn("register_bits=10 ", guarded)
        seeded = self.invoke("--narrow", "--top", "seeded", DATAPATH,
                             "--width", "8")
        self.assertIn("Context: REFUTED", seeded)
        selected = self.invoke("--narrow", "--top", "bounded", DATAPATH,
                               "--target", "Verilog::$root.bounded.dut.product",
                               "--width", "8")
        self.assertIn("Accepted edits: 1", selected)
        self.assertIn("*[8]=1 +[32]=1", selected)

    def test_off_path_narrowing(self):
        args = ("--narrow", DATAPATH, "--top", "parallel_paths",
                "--target", "Verilog::$root.parallel_paths.small_sum",
                "--width", "8")
        default = self.invoke(*args)
        self.assertIn("Unconditional model equivalence: PROVED", default)
        self.assertIn("Rejected: no estimated delay reduction", default)
        self.assertIn("Original retained", default)
        self.assertIn("Original retained",
                      self.invoke(*args, "--objective", "performance"))
        power = self.invoke(*args, "--objective", "power")
        self.assertIn("Accepted edits: 1", power)
        rows = [dict(token.split("=") for token in line.split()[2:])
                for line in power.splitlines() if " FastPPA: " in line]
        original, trial, selected = rows
        self.assertEqual(selected, trial)
        self.assertEqual(original["delay_ps"], trial["delay_ps"])
        for metric in ("area_um2", "power_mw"):
            self.assertLess(float(trial[metric]), float(original[metric]))

    def test_optimisation_errors(self):
        for args in [("--narrow", "--objective", "area"),
                     ("--objective", "power"),
                     ("--narrow", "--objective", "power", "--objective", "performance"),
                     ("--narrow", "--width", "0"),
                     ("--narrow", "--assume", "comb.a == 0"),
                     ("--narrow", "--check"),
                     ("--estimate", "--process", "17nm"),
                     ("--validate", "comb.a"),
                     ("--validate", "comb.a == 0", "--check")]:
            with self.subTest(args=args):
                self.invoke(HERE / "comb.sv", *args, success=False)

    def test_errors(self):
        for args in [
            (), ("--target", "q", *HIERARCHY),
            ("--target", "", *HIERARCHY),
            ("--verbosity", "bad", *HIERARCHY),
            ("--show-trans", "--json", *HIERARCHY),
            ("--top", "missing", HERE / "comb.sv"),
            (HERE / "missing.sv",),
        ]:
            with self.subTest(args=args):
                self.invoke(*args, success=False)


if __name__ == "__main__":
    unittest.main()
