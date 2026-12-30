# VRO · Verified RTL Optimisation

VRO is a standalone driver in hw-cbmc. It inspects Verilog and
SystemVerilog, specialises control logic and arithmetic datapaths in memory and checks model
equivalence through EBMC's native solver and joint induction APIs.

## Build and run

From the hw-cbmc root with CBMC checked out under lib/cbmc and the usual
C++17, GNU Make, Flex and Bison prerequisites installed, run

```sh
make -C src -j4 vro.dir
make -C src/vro test
src/vro/vro --help
src/vro/vro --top comb regression/vro/comb.sv
src/vro/vro --json --top top -I regression/vro/include -D LARGE=16 \
  regression/vro/leaf.sv regression/vro/top.sv
```

VRO now links native solver objects and requires the EBMC build
dependencies. For a fresh checkout, initialise the CBMC submodule and
run `make -C lib/cbmc/src minisat2-download` if the default MiniSat
sources are missing. The tests include a C++ ownership and edit test
and Python end-to-end checks that execute VRO with an empty PATH.

## Narrow an arithmetic datapath

Run from the hw-cbmc root. Both parents instantiate the same multiply-add
block. One feeds it zero-extended four-bit values. The other supplies
unrestricted 32-bit operands.

```sh
v=src/vro/vro
f=regression/vro/datapath.sv
"$v" --estimate --top bounded "$f" --process 45nm
"$v" --narrow --top bounded "$f" --width 8 --show-trans
"$v" --narrow --top unrestricted "$f" --width 8 --trace
"$v" --narrow --top adaptive "$f"
```

### Instance scope and induction

```sh
v=hw-cbmc/src/vro/vro
f=hw-cbmc/regression/vro/datapath.sv
"$v" --instances --top siblings "$f"
"$v" --narrow --top siblings --target-instance siblings.u --objective power "$f"
"$v" --narrow --top siblings --target-instance siblings.u2.dut --trace "$f"
```

- `--instances` prints JSON from EBMC's elaborated instance symbols. Each
  record contains the module, internal ID, instance path and nearest parent
  path. The root has a null parent. Use the exact `path` for `--target-instance`.
  Candidate discovery and acceptance are limited to that subtree. The whole
  top remains in context validation, output equivalence and cost estimation.
  Unknown paths fail. A valid instance may have no eligible sites.
- Narrowing tries joint induction at 1, 2, 4 and 8 for each unresolved
  obligation independently. `--depth K` alone fixes the depth. Add
  `--max-depth N` to double from K up to N, including a non-power-of-two cap.
  Check and validate default to fixed depth 1 unless a maximum is supplied.
  Each attempt reports the goal, depth and result. A refutation stops retries
  for that obligation. Adaptive narrowing can then try a wider width.
  `--trace` prints available reachable witnesses. An unresolved obligation
  cannot authorize an edit.
- The loaded top is the integration context. Include the parent and its
  dependencies. Use --target with the exact ID of a state or wire to limit
  discovery while retaining that context. In guided mode these selectors may be combined
  if the definition is in the selected subtree.
- --narrow tries signed and unsigned addition, subtraction and multiplication
  through expression trees and conditional branches. It can also reduce
  storage for constant-initialised registers. Other registers keep their
  original storage width. Interfaces retain their types.
- With no --width, VRO starts at half width rounded up and tries progressively
  wider widths when a trial fails. Automatic trials skip single-bit savings.
  The first verified width per signal that strictly improves the objective wins. This is a
  greedy policy and need not find a global minimum.
- Each proposed range must hold on the original model. VRO then proves
  all-output equivalence for the entire accumulated edit set with no new
  input assumptions. --assume is unavailable in this mode. --show-trans
  displays the selected model, including the original if no trial succeeded.
  Exit 0 means the search completed. Read the accepted count. Exit 11 means
  there were open obligations and no accepted edit.
- --estimate also works with --check. It compares both designs even on a
  failed check. Output includes estimated area, register bits, core delay,
  energy, operator count and a width histogram such as `*[8]=1`. The latter
  counts expression occurrences before cost heuristics. The default process
  is 45nm. Validate estimates with synthesis and workload measurements.
- `--narrow --objective performance` (default) minimizes core critical-path
  delay in ps, excluding the standalone driver's wire delay adjustment.
  `--narrow --objective power` minimizes estimated total mW including
  dynamic, clock tree and leakage power. Both models use the same fixed
  1 GHz reference clock and 10% base toggle rate scaled by RTL activity
  for power estimates. The reference clock does not imply timing closure.
  Area contributes to modeled leakage but never breaks an objective tie.

## Optimise from proved properties

Run from the hw-cbmc root. Both instances in the first two commands use the
same module. Only the first parent connection makes the multiply branch
unreachable. Select power because the other instance still sets the delay.

```sh
v=src/vro/vro
f=regression/vro/contracts.sv
"$v" --optimise --top modes --target-instance modes.restricted --objective power --show-trans "$f"
"$v" --optimise --top modes --target-instance modes.general --objective power "$f"
"$v" --optimise --top bounded --target-instance bounded.dut --width 8 regression/vro/datapath.sv
```

1. VRO runs the interface discovery checks below on the original parent.
   Only proved clauses enter the conjunction. An inconsistent conjunction
   stops the search. No contract is imposed on the parent.
2. VRO simplifies conditionals and Boolean conjunctions and disjunctions
   in wire definitions and state updates. SAT checks each branch under its
   path condition. For a Boolean term, it considers the assignments where
   the other terms allow it to affect the result. Matched add/subtract
   operations can request extra conditional facts. The separate arithmetic
   narrowing module uses `--width` to limit whole-datapath width trials.
3. For each edit, SAT must show that the facts imply the complete rewrite
   condition with other signals free. Each `Uses:` line identifies a clause
   remaining after deletion of redundant clauses. An empty subset drops the
   proposal. This search can miss edits that need facts about internal wires
   or state. Use `--narrow` for direct parent proofs of arithmetic proposals.
4. VRO independently proves the condition on the original parent and then
   proves all parent outputs equivalent for the cumulative edits without
   assuming the clauses. It keeps only strict improvements under the selected
   FastPPA objective. For each signal, VRO tries operand specialisation
   before its control-only fallback. Whole-datapath narrowing follows.
   The first accepted edit per signal wins. `--show-trans` prints the selected in-memory
   model. Use `--export-dir NEWDIR` to write the checked RTL pair described below.

Use `--target-instance` to choose one subtree. The input bindings of the
selected instance stay fixed. The depth schedule and objectives match
`--narrow`. An unknown discovery result cannot justify an edit. If any proof
remains open and no edit was accepted, the exit code is 11. Use `--discover`
for the initial interface checks and `--optimise --result-file FILE` for the
additional properties requested by transformations.

### Conditional operand specialisation

An enabled update such as `en ? (down ? q - delta : q + step) : q` gives
VRO a reason to ask what values `delta` takes when `en && down` holds.
The optimiser recognises either branch order and either ordering of the
addends. It walks conditional wire definitions and state updates. The guard
must use only inputs of the selected instance. The subtracted operand must
be a signed or unsigned input, optionally widened without changing signedness.

1. VRO checks whether the subtraction path is always inactive. A reachable
   counterexample gives an operand sample and a zero-based `activation_frame`.
   No sample means no operand specialisation.
2. It proves or refutes the conditional equality to the sample on the
   original parent. If refuted, a binary search asks which narrower signed
   or unsigned representation preserves the operand on that path. Unknown
   results never justify an edit.
3. For a proved constant C, VRO proposes `en ? q + (down ? -C : step) : q`.
   For a proved k-bit range it negates the operand in k+1 signed bits, then
   extends it to the original width. This keeps the enable and overflow
   semantics. The full edit must still pass SAT sufficiency, parent validation,
   unconditional equivalence and cost checks.

Run the two regression examples from the hw-cbmc root.

```sh
src/vro/vro --optimise --top guarded_steps --target-instance guarded_steps.restricted \
  --objective power --result-file constant.json regression/vro/operand.sv
src/vro/vro --optimise --top limited_step --target-instance limited_step.u \
  --objective power --result-file range.json regression/vro/operand.sv
```

Look for `conditional-constant` and `conditional-bound` in the discovery
array, and `operand-specialisation` in the trials array. Each trial lists
the proved clauses used. A power improvement may increase delay.

## Demand-driven range search

Use `--range-search` with `--narrow` or `--optimise`. From the hw-cbmc root,
try a child whose active addition fits in five bits even though its bypass
needs sixteen.

```sh
src/vro/vro --optimise --top guarded_range --target-instance guarded_range.u \
  --objective power --range-search cached --result-file guarded.json \
  regression/vro/ranges.sv
```

| Mode | Width policy |
|---|---|
| `baseline` (default) | Preserve the original search, including interface-fact filtering in guided mode |
| `direct` | Check half width and back off toward full width using the baseline schedule |
| `adaptive` | Search for the smallest proved width using reachable counterexamples to raise the lower bound |
| `cached` | Use adaptive search with proof and counterexample reuse within this original model |

All three new modes replace the arithmetic part of the search. They query
the original parent directly, even when interface facts alone are insufficient.
The existing operand and control passes remain enabled in guided mode.
`--width K` fixes the requested width. The direct automatic schedule excludes
one-bit savings. Adaptive search can test all narrower widths.

For a signed or unsigned result, VRO proves equality after truncation and
extension. For resized storage the current state must also fit. For arithmetic
on a mux branch, VRO first requests a reachable activation of its path and
then checks the conditional result bound. The replacement preserves the other
branches at full precision. This search does not independently resize each
multiplier input. A proved width still needs a context recheck, unconditional
parent equivalence and strict cost improvement before selection.

A refutation eliminates the tested width and narrower ones. At a failing
base-case frame, evaluable values can further raise the lower bound.
An inconclusive result eliminates nothing. VRO tries other widths and
can return a proved width without establishing minimality. The cache matches
typed expressions, guard and storage identity in one search. A proved bound
can justify a wider representation. A reachable violation can refute a tighter
bound. Unknown answers are never reused.

The JSON `range_queries` array records the target, expression, guard, width,
signedness, proof attempts, source and available witness information.
`inactive` queries test the negated guard, so a refutation with a failing
frame establishes activation. `minimum_required` is a lower bound, not an
exact minimum. `range_jumps` counts solver witnesses giving more than one
bit of lower-bound progress, even in direct mode where the schedule is fixed.
`range_seconds` is included in discovery time. `range_attempts` counts
induction depth attempts. Cache hits count avoided queries, not individual
SAT calls. Only proved requests generate range proposals. Thus compare
`range_queries` and trial outcomes separately across strategies.

## Narrow arithmetic operands independently

Use `--arithmetic operands` with `--narrow` for a whole design or with
`--optimise --target-instance PATH` for contextual optimisation. Guided
mode retains its existing operand-sharing and control passes. The new
pass is named `operand-narrowing` in trial records. From the hw-cbmc root
run

```sh
src/vro/vro --optimise --top bounded_ops --target-instance bounded_ops.u \
  --arithmetic operands --objective power --result-file ops.json \
  regression/vro/operand_width.sv
```

| Selection | Arithmetic passes | Default range search |
|---|---|---|
| `--arithmetic results` (default) | Existing result narrowing | baseline |
| `--arithmetic operands` | Independent input widths | cached |
| `--arithmetic both` | Operands first, then result alternatives | cached |

Select `--range-search direct`, `adaptive` or `cached` to hold the proof
strategy fixed. Explicit baseline search is incompatible with operand
narrowing. A fixed `--width K` requests K bits independently on each side.
An unproved operand keeps its original width. A rewrite requires at least
one proved reduction.

The pass recursively visits binary add, subtract and multiply nodes in
wire equations and state updates. It handles equal, elaborated operand
and result types in the signed and unsigned bit-vector domains. The guard
is the conjunction of enclosing mux choices along the expression path.
A conditional proof requires a reachable active frame. Other forms of
observability are outside this pass.

For widths L and R, multiplication uses L + R bits and addition and
subtraction use max(L, R) + 1 bits, capped at the original operation
width. A narrowed unsigned difference is sign-extended to preserve borrow
modulo the original width. The rewrite leaves the declared result type
and register layout intact. Fully constant expressions (including elaborated generate-loop indices)
and changes to only literal operands at unchanged operation width are
counted in `operand_literal_only` and skipped. VRO retries alternatives on a target until the first
acceptance. It does not combine several edits within one RHS.

VRO checks the required ranges on the original design, then proves the
reference-side bounds together with unconditional output agreement in
the product. The bounds are proof goals. No additional environmental
assumptions enter the product. Only strictly profitable proved variants
are retained.

The `operand_sites` array records operator, target, zero-based operand path
from the definition root, guard, signedness and widths. The original
width is the elaborated operation width. Each input is cast down to its
proved width and extended to the shared intermediate width used by EBMC.
The zero-based `operand_site` index links proposals and range queries,
with `side` identifying the operand. The statistics separate sites,
guarded sites, literal-only skips, proposals, narrower intermediates and
accepted edits. FastPPA uses the intermediate operator width and can miss
savings from unequal input widths.

## Save an optimisation result

Pass `--result-file FILE` with `--optimise` or `--narrow` to write a JSON
report alongside the usual terminal output. Choose a writable output path.
The file is replaced on completion. From the hw-cbmc root, run

```sh
src/vro/vro --optimise --top controls --target-instance controls.u \
  --objective power --result-file controls.json regression/vro/contracts.sv
```

The `vro.optimisation.v1` report records the top, scope, objective, process,
depth schedule, elapsed wall time in seconds, status, accepted count and
original and final FastPPA estimates. Property-guided runs include individual
discovery predicates, verdicts and depths. Each entry in `trials` includes
the target, method, width change, supporting clauses and acceptance decision.
The `context` and `equivalence` arrays record the depth, solver verdict and
elapsed seconds of each induction attempt. An empty array means the stage was
skipped. Trial costs are available after successful equivalence checks.

The additive v1 fields separate pre-verification decisions in `filtered`
from attempted edits in `trials`. Each records a method, target, root IR
operation, distinct operators in the original RHS, diagnostic condition
and outcome. These descriptions are for inspection only. A costed trial
includes `before` (the incumbent) and `cost` (the proposed composition).
The `statistics` object records opportunity, filter, trial and outcome
counts, discovery time including interface checks, context and equivalence
attempt times, and cost estimation including the baseline. All times are
wall seconds. These phases exclude some setup and reporting overhead.

A completed search writes a report on exit 0 or 11. A process killed by a
timeout can leave no report or an incomplete one. Check the exit status
before consuming the file. The report contains proof outcomes and estimates.
It does not contain a standalone proof certificate or exported RTL.

## Interface contracts

Use these commands from the hw-cbmc root. They return JSON on stdout.
The instance path selects a component inside the original top. Input
expressions are parsed by EBMC in the component's scope.

```sh
v=src/vro/vro
f=regression/vro/datapath.sv
"$v" --catalogue --top bounded "$f"
"$v" --discover --top bounded --target-instance bounded.dut "$f"
"$v" --audit 'a < 64' --audit 'a < 16' --goal 'a < 32' \
    --top bounded --target-instance bounded.dut "$f"
"$v" --discover --target 'Verilog::$root.bounded.dut.product' --width 8 \
    --top bounded --target-instance bounded.dut "$f"
```

- `--catalogue` lists the elaborated hierarchy, module source locations,
  direct constant macros (including value parameters and localparams) and
  typed port IDs. Use `--json` separately to inspect internal signal IDs.
- `--audit` checks a conjunction of user-supplied Boolean expressions.
  Clauses describe inputs at each sampled step. Internal signals and outputs
  are rejected. Embedded SVA assumptions remain unsupported. The consistency
  check uses free interface inputs. The parent proof checks the conjunction
  without assuming it. A separate viability diagnostic uses full observation
  and control of the top inputs as in `--validate`. The irredundant subset
  preserves the conjunction over free interface inputs.
- `--discover` proposes Boolean constants, pairwise mutual exclusion and
  implications on Boolean inputs, plus signed and unsigned width bounds.
  Binary search stops on an unresolved width. Each obligation records its
  status and depth. Only proved clauses enter the contract. An empty set
  means true. An implication can hold vacuously, so inspect the constant
  checks for its antecedent.
- `--goal E` asks for a subset sufficient for a Boolean input property.
  VRO checks the goal in the parent and uses SAT to test sufficiency with
  free inputs. It deletes clauses while preserving sufficiency. The subset
  depends on deletion order and need not be globally weakest. A failed
  audit may suggest a repair using only independently proved clauses.
  The original audit still fails.
- Alternatively use `--target ID --width K` for one arithmetic proposal.
  SAT checks whether the contract implies the proposal's range condition
  even with internal signals unconstrained. This can miss sequential facts.
  The parent must prove the condition. VRO then checks all outputs of the
  full modified parent without adding the contract as an assumption.
  Inspect `integrated_equivalence` before using the result. This diagnostic
  neither selects an edit by cost nor establishes equivalence in another
  parent. Recheck any transferred clauses with `--audit`.
- Contract queries default to k=1. Use `--max-depth` for retries. Exit 0
  means the requested check completed successfully, including discovery
  with no useful clauses. Exit 10 reports inconsistency or refutation.
  Exit 11 includes unresolved proofs and insufficient templates. Other
  failures are errors. Use `--validate` with a fully qualified predicate and
  `--trace` to replay a refutation.

## Validate a proposed condition

```sh
"$v" --top bounded "$f" --validate 'bounded.dut.a < 16' --validate 'bounded.dut.b < 16'
"$v" --top unrestricted "$f" --validate 'unrestricted.dut.a < 16' --trace
"$v" --top autonomous "$f" --validate 'autonomous.count != 3' --depth 3
```

Repeated predicates form a conjunction. The unchanged context is checked
without assuming the claim. Exit 0 means GUARANTEED, 10 means REFUTED,
and 11 means UNKNOWN. An induction-step failure alone supplies no reachable
counterexample. This differs from --check --assume, which restricts the
comparison to a supplied input condition.

A separate viability diagnostic assumes full state observation and control
of every external input. INCONSISTENT means no legal initial sample.
UNREALIZABLE means no strategy can maintain the condition from every legal
initial state under that model. A satisfiable input-only predicate can
repeat its witness indefinitely. For deterministic Boolean and bit-vector
systems with at most six state bits, VRO checks every legal start for a safe
prefix longer than the number of states. A repeated state admits an infinite
continuation. Larger state-dependent cases can remain UNKNOWN. A positive
viability result never overrides a failed context check. Partial observation
and adversarial input ownership require a separate game model.

## Check a candidate

```sh
v=src/vro/vro
f=regression/vro/comb.sv
id='Verilog::$root.comb.product'
"$v" --check "$f"
"$v" --check "$f" --target "$id" --replace "16'd0" --assume 'comb.a == 0'
"$v" --check "$f" --target "$id" --replace "16'd0" --trace
```

The first invocation proves identity on an independent copy. The second
proves a conditional replacement. The last intentionally refutes it and
returns 10. The condition here illustrates the API. No parent guarantee
or practical benefit is established.

- Use the exact state or wire ID from inspection. The CLI replaces one
  complete right-hand side. On a register this includes any reset and enable
  logic. Specify a Verilog expression using elaborated names such as
  `top.d[7:0]`. EBMC parses the expression in the root scope. The expected
  type must match exactly, so size literals explicitly. There is no implicit
  assignment conversion or source rewriting.
- The model shares external inputs, pairs corresponding initial state values
  and checks every output at every sampled step. State agreement is an
  auxiliary induction goal. The optional Boolean input condition holds
  at every step. VRO checks initial satisfiability and rejects embedded
  assumptions, detected wire cycles and unsupported equation shapes.
- The product compares variants of a single elaboration. Named EBMC
  nondeterministic choices in definitions are shared by identifier and type
  across the two copies and refreshed each frame. The proof covers every
  such stream. Different identifiers remain independent. New choices,
  conflicting types and nondeterminism in initial conditions or assumption
  guards are rejected. This is a lockstep comparison, stronger than equality
  of the sets of possible output traces. It does not justify pairing choices
  from unrelated designs. If a context check fails, the separate viability
  diagnostic conservatively returns UNKNOWN for internal choices after
  checking initial feasibility.
- A child output may drive a concatenation of distinct whole wires. VRO
  preserves the original EBMC equation and checks all destinations for width,
  type, duplicate drivers and cycles. Each destination conservatively depends
  on the complete RHS. Individual slices and arbitrary relational constraints
  remain unsupported as destinations. The concatenated connection itself
  is outside the set of individually editable whole-signal definitions.
- `--depth K` sets joint induction depth, default 1. Exit 0 requires an
  unbounded output proof. Exit 10 reports a refutation. Exit 11 leaves
  the obligation open. Other nonzero codes indicate errors. `--trace`
  prints a reachable witness when available. A failed induction step alone
  does not supply one. JSON is currently for inspection only.
- This is equivalence in the loaded EBMC model. It assumes an unchanged
  interface, state layout and initialisation. It does not establish physical
  clock behaviour, independent power-up states, satisfaction of design
  assertions, contextual validity of a guard, realizability or PPA gains.
  No replacement RTL is emitted.

## Inspect a signal

Use the identifier printed in the inventory. Quote it to protect the
literal dollar sign in the Verilog root scope.

```sh
src/vro/vro --top top -I regression/vro/include -D LARGE=16 \
  --target 'Verilog::$root.top.right.q' \
  regression/vro/leaf.sv regression/vro/top.sv
```

The two instances have separate identities and widths. The target filter
selects rows only. Counts and known state bits refer to the full design.
Use --show-modules, --show-module-hierarchy, --show-rtl or --show-trans
individually to inspect EBMC's other representations.

## Report semantics

- Inspection is the default. Use --json for one JSON object on stdout.
  Diagnostics go to stderr. Check the exit code before reading results.
- State rows describe EBMC state variables. Wire rows describe whole-symbol
  equalities with non-state left sides in the invariant. They need not
  enumerate every RTL net. Other constraints remain in the original model.
- Each row gives the exact symbol ID, lowered type, bit width, root operator
  of the update and sorted direct symbol references. A null width or update
  denotes unavailable information. Dependencies are syntactic and stop at
  intermediate wires. They do not establish reachability or influence.
- State bits exclude unavailable widths and include array storage where
  sized. They are not a physical area estimate. Successful inspection
  establishes neither correctness nor the suitability of the clock model.

## C++ interfaces

- [Optimisation interface](optimization.h) defines typed proposals, an
  optimiser discovery interface and the selected in-memory model.
  [Arithmetic narrowing](narrowing.cpp) generates width trials.
  [Operand specialisation](operand_specialization.cpp) requests properties
  through a [typed query](operand_query.h) implemented in [discovery](discovery.cpp).
  [Property optimisation](property_optimization.cpp) adds control edits and
  filters all three families through the contract checker.
  [The coordinator](optimization.cpp) checks context, composes proposals,
  verifies and scores each trial.
- [Structural edits](structural.cpp) introduce narrower storage or
  wire definitions, extend interface values and inline obsolete wires.
  When the layout changes, initialised registers use their own constants.
  Free initial state must still match. Only proved output equality counts.
- [Context validation](verification/context.h) exposes proof and viability
  queries. [Cost evaluation](cost.cpp) runs on the model without proof logic.


- [clone_design](variant.h) copies the symbol table and rebinds its root.
  Use this helper for every independent copy. A plain transition system copy
  retains a pointer into the old symbol table.
- [apply_replacement](transformation.h) takes a signal ID, an operand path
  relative to its definition, the expected subexpression and its replacement.
  It rejects stale sites and mismatched types. Rebuild any borrowed design
  view from the resulting variant.
- [build_product](verification/product.h) builds the two relations and
  output and state predicates. [check_equivalence](verification/equivalence.h)
  returns the typed output property, including available witness information.

## Extension boundary

The driver owns the transition system for the duration of a run.
The non-copyable designt borrows it and owns its namespace and update index.
Analysis consumes a const view. inspect returns typed rows and only print
serialises them. Keep future candidate edits and proof obligations in memory.
The original system must remain available for contextual and equivalence
checks. Do not feed reports back into the engine or reconstruct RTL from
the text display.

### Checked RTL export

Add `--export-dir NEWDIR` to an optimisation or narrowing run. For stateful
models also specify `--export-clock clk_i`, replacing clk_i with the single
positive-edge sampling input. Check this choice against the original design.
EBMC retains the elaborated event controls for each register. Export supports
one positive-edge clock and optional active-low or active-high asynchronous
reset to a constant per register. Clock and reset can pass through direct
port aliases. A synchronous reset remains in the data function. Gated,
mixed or conflicting clocks and unsupported reset forms fail export.
The exporter preserves constant-count replication at the native bit width.

The directory contains `original.v`, `optimized.v` and `export.json`.
Both files use the flattened top `vro_top`. The exporter emits typed nets
from native expressions. VRO re-elaborates each file and checks initial
conditions, output functions and next-state functions with shared inputs
and corresponding state using SAT. VRO separately compares event controls,
including asynchronous reset polarity and values, across the transformation
and after reimport. The original controls appear in export.json. This check
does not extend the sampled proof to arbitrary inter-edge waveforms,
metastability or recovery/removal timing. Unsupported constructs or an unsuccessful
proof fail the export. Keep the files together and unchanged. The metadata
records a result and is not a certificate for edited files.

Initial-state export folds native constant expressions such as slices of
concatenated initial assignments. Constant memory-word initialisers and
guarded single-port writes are supported. Unspecified words and registers
remain unconstrained. Symbolic initialisers that cannot be represented as
constant assignments are rejected. The SAT round trip includes the complete
initial predicate.

### Optimisation-directed mux elimination

Run from the hw-cbmc root. The following example retains the selected
instance's operating context and writes an independent JSON log.

```sh
src/vro/vro --optimise --top conditional_equal \
  --target-instance conditional_equal.u --objective power \
  --branch-limit 32 --stats-file stats.json --result-file result.json \
  regression/vro/branches.sv
```

The search visits typed conditional expressions in wire definitions and
register updates. For each mux it considers keeping either arm, ranking
replacements by the number of expression nodes they remove. This count
is a search heuristic. The cost gate uses the existing FastPPA objective.
Existing operand specialisation and control edits retain priority on the
same signal. Whole-design narrowing does not use this search.

Let P denote the enclosing branch path, G the condition selecting the
retained arm and A and B the two arm values. The first proposed invariant
is `!P || G`. If that fails, VRO tries `!P || G || A == B`. This second
condition allows both branches to execute when the arm values agree on
the discarded path. For example, replacing `sel ? a : b` by `a` requires
`sel || a == b`. Nested paths also generate conditional comparisons,
including ordering relations in clamp logic.

VRO checks the predicate against local combinational equations with free
component inputs. Locally sufficient predicates are logged and skipped.
Remaining predicates must be proved on the original parent. A second SAT
check distinguishes proofs that hold with arbitrary current state from
those depending on reachability. This classification does not establish
whether an invariant depends on the parent's history or the child's history.
For these local proposals VRO proves equality of the changed definition in context and
checks the cumulative parent-output product before accepting an edit.
No candidate predicate restricts the environment.

When the local checks cannot prove a mux replacement, VRO can still prove
that the parent cannot observe the difference. For combinational definitions
it substitutes the chosen arm at every use, including reconvergent paths.
It compares every affected top output and next-state function with the
original, sharing current state and inputs. It tries arbitrary-state SAT
first, then induction on the original parent if needed. A successful proof
still requires cumulative parent equivalence and a strict cost improvement.

From the hw-cbmc directory, try a parent that masks the multiply result
whenever the child selects it.

```sh
src/vro/vro --optimise --top masked --target-instance masked.u \
  --objective power --stats-file /tmp/vro-masked.json regression/vro/observable.sv
```

Add `--no-observability` to keep just the original mux checks. The fallback
skips state targets, affected event controls and split drivers, and stops
expansion at a budget of 32,768 expression nodes. It allows no difference
at a register input, even if a later cycle might hide that difference.

Use `--branch-limit 0` for an ablation. The default budget of 32 counts
predicate requests per contextual job, including local and repeated requests.
It excludes the separate proof and cost gates. A single arm can require two
requests. A failed arm comparison can trigger one additional observability
check outside this budget. The budget does not limit initial traversal.

`--stats-file FILE` writes a JSON snapshot after optimisation, before optional
RTL export. It remains available if export fails. `--result-file FILE` uses
the same report format and is written only after any requested export succeeds.
Use separate filenames. Neither file is a streaming timeout log.

* `branch_queries` lists the target, retained arm, condition, query kind,
  status, proof classification, induction depth and elapsed seconds.
* `statistics.branch_*` records sites, queries, arms skipped by the budget,
  local, parent-combinational and sequential counts, refutations, unknowns,
  proposals and accepted edits. Query time is included in discovery time.
* `discovery` contains newly checked parent obligations. Repeated branch
  queries may reuse a previous result. `trials` and `filtered` explain the
  later fate of each proposed edit. Use method `branch-elimination` to
  identify local proposals and `observable-branch` for recovered ones.
  A proof can succeed while the cost gate rejects the edit.
* For fallback checks, compare the original query's `status` with
  `observation_status`. The latter has its own reasoning, time, affected
  outputs and updates, and optional failing frame and discovery index.
  `statistics.branch_observation_*` counts these separately from local checks.

### Predicate and counterexample diagnostics

Each branch query has a zero-based index. Join it to the branch_query field in
trials or filtered. The path is the operand-index path inside the target RHS.
The dependency lists walk whole-symbol parent equations and instance bindings,
stopping at current state, primary inputs and unresolved symbols. A state
dependency is structural. It does not show that sequential reasoning is
necessary. Examine unresolved_dependencies before interpreting an empty list.
Cone arithmetic counts add, subtract, multiply, divide and modulo occurrences.
Comparisons include equality introduced by the query. Discarded multiplier and
adder counts describe syntax in the discarded arm, excluding named producer
wires. Hardware sharing, fanout and mapping can eliminate any predicted saving.

The attempts array gives each induction depth, status and time. Cached query
rows reuse the verdict and frame with no new attempts. failing_frame is the
first failing frame in the returned reachable trace, starting at zero. It need
not be the globally shortest counterexample. An inconclusive induction step
does not supply a reachable counterexample. A missing frame on a refutation is
counted as unlocated. A process killed before completing optimisation may
produce no JSON. Consult the runner status for timeouts.

### Counterexample-guided arithmetic repair and sequential observability

Both searches run by default in `--optimise` within the existing mux search.
Use `--no-cegis` and `--no-sequential` independently. `--no-observability`
controls the combinational fallback only. `--branch-limit 0` disables all
mux searches. The limit counts original predicate requests. Extra solver
calls for repair and product proofs can increase runtime.

**Arithmetic repair** (`cegis-arm`) starts when a branch equality fails
and the discarded arm contains a multiply, add or subtract. Keep the
selector and replace just that arm. Seed the search with up to 16 distinct
same-type leaves and their left shifts by one to three bits. A reachable
failing frame supplies a sample. Evaluate the original arm to add a
candidate constant and discard guesses that disagree on any concrete
sample. Partial values cannot eliminate a guess. Skip locally sufficient
claims and try at most six parent proofs per arm. Stop at the first proof.
VRO rechecks the entire edited RHS and then the cumulative product.

**Sequential observability** (`sequential-branch`) tries removing the mux
from a register update. It excludes direct top output registers, missing
or multi-signal events and payloads feeding event controls or split drivers.
In the isolated product, VRO proves output equality and equality of the
remaining paired state together. In the cumulative product it omits the
state equality lemma for every accepted payload edit and the current
payload trial. The two copies retain their own update functions, shared
inputs and the original initial-state pairing. A changed payload may
differ for arbitrarily many cycles. No valid signal is assumed. The actual
parent must hide the difference. This restricted invariant can miss safe
edits that need additional state differences or auxiliary lemmas.

From hw-cbmc, run the two small examples with

```sh
src/vro/vro --optimise --objective power --top twice --target-instance twice.u \
  --stats-file /tmp/twice.json regression/vro/repair.sv
src/vro/vro --optimise --objective power --top bubble --target-instance bubble.u \
  --stats-file /tmp/bubble.json regression/vro/repair.sv
```

The first learns a shift for the active multiply. The second removes a
multiply whose registered result is masked on invalid cycles. Both still
require an improved FastPPA score. The negative controls are `unrestricted`
and `leak` in the same file.

### Finite multiplier domains

In contextual optimisation VRO visits equal-width unsigned binary products
in wire definitions and updates, widest first. `--domain-limit N` permits N
distinct nonliteral operand searches per job (default 8, zero disables).
The per-parent database caches successes and failed searches by typed
operand expression. A domain starts with zero and grows by at most four
distinct nonzero values from reachable counterexamples. A final unbounded
membership proof is mandatory. The domain can overapproximate reachability.
Missing samples, budget exhaustion and inconclusive proofs never justify a
rewrite. See finite-domain records in discovery for individual obligations.

For coefficients with at most three set bits, finite-product builds
fixed-width shift-add expressions and selects among them using the original
coefficient. The default result is zero. The full changed RHS, cumulative
output equivalence and FastPPA checks still apply. The domain search is
independent of the mux search. This implementation uses unconditional
parent invariants and does not infer a separate domain per activation guard.

Use `--target` together with `--target-instance` in guided mode to isolate a
definition inside the instance. For example, from the project root run

```sh
hw-cbmc/src/vro/vro --optimise --top cf_fir_3_8_8 \
  --target-instance cf_fir_3_8_8.s1.s3.s12 \
  --target 'Verilog::$root.cf_fir_3_8_8.s1.s3.s12.n1' \
  --domain-limit 2 --depth 1 --stats-file /tmp/fir.json \
  benchmarks/upstream/vtr-verilog-to-routing/odin_ii/regression_test/benchmark/verilog/full/cf_fir_3_8_8.v
```

For sequential-branch, `--payload-depth K` caps the isolated product
induction depth at K (default 2), including the starting depth. The
cumulative proof retains the ordinary induction settings. This limits
depth only. A single solver call can still consume the job timeout.
Refuted trials record the returned failing frame and a differing signal
where evaluable. Output differences take priority. A state difference
alone refutes the auxiliary relation and leaves output equivalence open.
Partial traces can yield unresolved diagnostics.

## Inventory and target selection

Run these commands from the hw-cbmc directory.

```sh
v=src/vro/vro
f=regression/vro/repair.sv
"$v" --roots "$f"
"$v" --opportunities --json --top twice "$f"
"$v" --optimise --top small_set --objective power "$f"
"$v" --optimise --top small_set --target-instance small_set.u --objective power "$f"
"$v" --optimise --top small_set --target small_set.u.y --objective power "$f"
```

The first command asks the native parser for top modules. The second walks
elaborated whole-wire definitions and register updates. Both produce JSON
without running the verifier. Guided optimisation defaults to the whole
top, including a flat design. A subtree scope also selects the interface
for input fact discovery. Use the full target ID from the inventory or an
unambiguous display name to select a definition. All eligible operations
within that definition may be considered. An operand path identifies an
occurrence for analysis only.

Each row records the enclosing instance paths, innermost module, operand
types, literal constants, direct symbol dependencies, state references,
and syntactic branch guards. Fanout counts distinct consuming definitions
of the target, including self updates. Guards need not be reachable.
Zero width denotes an unknown or empty width. Register rows describe storage
and their RHS dependencies. Other rows describe computation. Split drivers
outside the whole-symbol equation index may be absent.

Method tags are structural hints. Proof, activation, support and cost tests
still determine applicability. FastPPA costs use isolated 45 nm operators.
Dynamic power is an energy proxy at 1 GHz and 10% activity. It excludes
leakage and clock distribution. Delay is local. Sharing, constants and
technology mapping can change all these estimates. Do not sum rows to
estimate chip cost.

### Result precision and finite shifts

Guided optimisation now propagates a low-bit prefix requirement backwards
from outputs and register inputs. It combines fanout by taking the maximum
required width. Constant slices translate the prefix by their offset.
Addition, subtraction, multiplication and bitwise operations propagate
the prefix to operands. Unsupported uses request full operands. This is
a conservative search for removable upper bits, without conditional masks
or state resizing. For instance, observing only bit 7 requires keeping
bits 0 through 7 in this analysis.

The result-precision method projects arithmetic on combinational wires
to the demanded width and extends the result to preserve its interface.
The prefix estimate only generates proposals. VRO checks agreement at all
affected output and next-state boundaries, checks cumulative equivalence
and requires an improved cost. The original upper bits may differ.

The finite-shift method enumerates unsigned shift distances under the
original parent. A complete membership proof enables a mux of constant
slices with zero or sign fill, including distances at least the word width.
Repeated copies in one definition are replaced together. The same zero
seed and four additional values as finite-product apply. The two searches
each have their own --domain-limit budget (default eight per kind).
Zero disables both. Inspect shift_sites, shift_domains and shift_complete
in statistics. A complete domain need not yield an accepted replacement.

The opportunity inventory distinguishes constants after local simplification,
constant operands, fixed and variable shifts, and data, index and shift-distance
roles. Widths before explicit widening casts are syntactic hints. Expression
IDs identify typed structures within one elaboration. Simplified IDs identify
structures after EBMC simplification. Neither predicts the number of mapped
cells. demanded_low_bits applies to the enclosing definition, not an individual
nested operand. Method tags describe potential candidates only.

### Local equivalence and trial deadlines

For a refuted finite-domain membership query, VRO first tries to evaluate
the typed operand in the returned trace. If that fails to produce a new
value, it unwinds the original model through the failing frame, asserts
the negated membership predicate there and reads the operand bits from
one satisfying model. This may select a different reachable witness.
The discovery record includes sample_source (trace, solver or unavailable)
and sample_value. A sample only guides search. An unbounded proof remains
mandatory for domain completion.

After proving the candidate's condition in the unmodified parent, VRO can
use RHS congruence for a type-preserving replacement. If the condition is
already exact definition equality, the context proof suffices. For operand
narrowing VRO checks the implication from proved bounds to replacement
equality with free inputs. For identical typed arithmetic operators, equal
operands suffice. Only UNSAT of the negated implication establishes this
step. Depth zero in an rhs-congruence equivalence record denotes a local
deduction, not bounded evidence.

This composes because each modified equation has the same value in the
original reachable valuation. Initialisation is unchanged. Totality and
acyclicity of the changed model are revalidated, giving a unique valuation
for each shared input, choice and state. Thus all outputs and updates agree
simultaneously. The full product is used for storage resizes, observational
edits, inconclusive local checks and any composition with a previously
accepted product-only edit. Pass --no-compositional for a product baseline.

Linux defaults to --candidate-ms 30000. Each trial gets a separate wall
budget for context and equivalence verification combined. A copy-on-write
worker runs the native checks. An interrupted worker cannot commit an edit.
candidate_timeout discards its partial proof and VRO continues. Discovery,
candidate composition before verification, scoring and export remain subject
to the enclosing job limit. Set --candidate-ms 0 for in-process checks
without a per-trial deadline (the default on other platforms).

### Counterexample-guided arithmetic sharing

From the hw-cbmc directory, run the overlapping-products regression with

```sh
src/vro/vro --optimise --share --top overlap --target-instance overlap.u \
  --objective power --stats-file sharing.json --export-dir sharing-rtl \
  regression/vro/sharing.sv
```

The opt-in search replaces ordinary discovery for this invocation. It pairs
independent combinational assignments whose conditional arms directly contain
matching unsigned binary adds, subtracts or multiplies. Either arm may be
active. The other arm remains unchanged. Named intermediate arithmetic wires,
nested arithmetic sites and registered assignments are outside this first search.

A controller selects the operands of one shared operator. Both arms may use
the result directly, or one arm may reconstruct its value by doubling the
other result modulo the word width. For example, when computing the first
product, the second output must be inactive or its product must equal the
value routed to it. VRO proves these conditions in the original enclosing
design without adding environment assumptions.

VRO tries constants, guards, Boolean guard operands, their negations and
pairwise conjunctions and disjunctions. On a refutation it re-solves the
reachable prefix and evaluates both modes of all three architectures and
every controller in one model. A sample can exclude an entire architecture
when neither mode works. An inconclusive proof cannot exclude a controller
by counterexample or authorize a change.

The search considers up to eight pairs, widest first. The global
`--branch-limit` bounds controller proof attempts (default 32). Search stops
at the first proved controller per architecture and skips doubling after a
direct proof. Both replacements and the shared wire form one edit. VRO checks
the full product for equivalence and requires strict objective improvement.
At most one pair is accepted. A power improvement may increase delay.

In the outer repository use `scripts/run_vro.py --optimise --share` or
`scripts/campaign.py --share` with the usual run arguments. The campaign
selects optimise mode. The statistics include `sharing_pairs`,
`sharing_guesses`, `sharing_samples`, `sharing_pruned` (controllers skipped)
and `sharing_impossible` (architectures excluded by an empty mode set).
Trial records include both targets and replacements, the architecture,
controller and shared expression.
