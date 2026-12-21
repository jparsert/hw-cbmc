# Verified RTL specialization

From the hw-cbmc checkout, initialize CBMC, build the standalone inspector and run the smoke test.

```sh
git submodule update --init --recursive
make -C src -j6 vrs.dir
make -C src/vrs test
src/vrs/vrs --help
```

From the enclosing research repository, inspect the offline calibration case.

```sh
hw-cbmc/src/vrs/vrs inspect --top example benchmarks/designs/four_key/merge.sv
```

## Current interface

Use `--top example --target example.first` to inspect one instance and its
descendants. The full path must start with the top. Omit `--target` for the
whole design. Both proposal modes keep the full RTL, pass the target path to
modules and report it in JSON. Edit locality is currently unchecked.

Supply one top module and ordered Verilog or SystemVerilog files. Use repeated
`-I DIR` and `-D NAME[=VALUE]` options for preprocessing. Use `--systemverilog`
to override file extension detection.

VRS elaborates the hierarchy with EBMC and traverses `verilog_rtlt`. It prints
each state-holding slice with its hierarchical identifier and zero-based bit
range, the slice count and the combined assertion, assumption and cover count.
Use `--dump-rtl` for definitions and next-state expressions. The counts include
any harness logic in the selected hierarchy. Exit zero means inspection succeeded.
No properties are checked by this command.

## Planned specialization interface

The algorithm will also need a reference design boundary, clock and reset
semantics, observable signals, a base protocol, candidate edits, a contract
grammar and search budgets. A real parent is required to check deployment.

For each candidate, retain the edit and replacement RTL, the inferred contract,
implication results against competing contracts, proof outcomes for conditional
equivalence and parent compliance, and any counterexamples. Keep proof failures
distinct from unresolved checks. Report hardware cost separately from correctness.

## Proposal modules

Run `vrs modules` to list transformations and assumption discovery methods.
Add one C++ file under `transformations/` or `assumptions/` and register a
function as in `identity.cpp` or `unrestricted.cpp`. Rebuild with Make.
New files are picked up automatically. After removing a module, run
`make clean && make` in this directory to relink. Tests use Python 3.

Native transformations receive an EBMC parse tree, elaborated RTL, symbol
table and ordered source files. They return replacements for module items.
The CLI serializes each proposal as a complete primary file and records its
item identifiers in the edits array. The identity baseline returns the primary file. Each discovery method also
receives a candidate and optional counterexample text and returns predicates.
The unrestricted baseline returns true. Choose methods independently.

```sh
vrs propose --transform llm --top counter counter.sv > request.json
vrs propose --transform llm --top counter counter.sv --response edit.sv
vrs propose --assume llm --candidate edit.sv --trace trace.txt --top counter counter.sv
vrs propose --assume llm --candidate edit.sv --top counter counter.sv --response guard.txt
```

The two LLM modules share the `modelt::request` interface in `proposals.h`.
The offline provider emits a pending JSON prompt or reads a raw response from
a file. It sends nothing online. Prompts contain source text and paths, plus
any supplied candidate and trace. Include files and compilation flags are
not expanded into the prompt. Protect these artifacts like the design itself.

A future online provider can implement the same interface and return a
completed reply. Select it explicitly at the provider construction site in
`proposals.cpp`. Keep credentials, timeouts, retries and request logging there.

Proposal mode elaborates only the reference. Treat replies as untrusted text.
The Linux build requires Boost.JSON, OpenSSL libcrypto and the full EBMC
dependencies. Verification and search run in C++. The regression suite uses
Python and the standalone EBMC build as an additional reference.

```sh
make -C src/vrs formal-test
src/vrs/vrs optimize --transform narrow --top counter \
  --parent src/vrs/tests/controller.sv src/vrs/tests/counter.sv
src/vrs/vrs verify --help
```

The driver under verification/ builds synchronous products, calls the linked
EBMC property checker in isolated forked workers and solves small explicit safety games over EBMC
AIGER exports. Only strict cost improvements with every mandatory
check proved enter the winner set. A result without a parent is conditional
on the environment. The enclosing repository documents semantics, supported
inputs, limits and replay in docs/VRS.md.

## Native EBMC verification

Reference and candidate elaborate separately with the same top name. The
verification product shares the primary inputs, namespaces candidate state
and builds reset, history, cover and equality expressions on EBMC transition
systems. The game uses a monitored reference system. The solver receives
typed expressions, including the FIFO induction relation. No generated HDL
harness or renamed parent file is required. VRS parses the emitted candidate
again so the checks cover the artifact a designer receives.

Use repeated `--dependency FILE`, `-I DIR` and `-D NAME=VALUE` with
`optimize` or `verify`. Put the editable module in the primary file.
Select a unique nested target with `--parent FILE --instance dut.leaf`.
All copies of the edited module definition would change, so the parent
must contain exactly one instance of that type. See tests/native_product.py.

## Coordinating optimization and assumption synthesis

The run-local search coordinator lives in search/coordinator.cpp.
The driver injects the module dispatcher and the verifier. Both verify
and optimize use the same mandatory proof plan. The coordinator records
a specialization, its parent case, proof outcomes and trace paths in a
knowledge base scoped to this run. A proposal is never a proved fact.

Register source transformations and assumption synthesizers through
proposals.h. Select them with --transform and repeatable --synthesizer.
The coordinator composes edits with disjoint module-item IDs on the same
reference tree. A transformation can change multiple items in one proposal.
The serializer uses EBMC tokens to preserve untouched source and comments.
Declarations without an unambiguous source anchor are skipped. Opaque model
replies cannot participate in AST edit composition. Synthesis receives the
individual edit and, on feedback, the failed product trace when available.
The high_bit_zero recognizer uses the edit itself.

For a refinement that needs proof history or changes both hardware and
contract, implement refinementt from search/coordinator.h and pass it in
the driver's coordinate call. See search/weaken.cpp for a small example.
Keep the user clauses as a prefix and preserve valid edit indices when
reusing the coordinator's undo logic. Every new pair is verified from
scratch. The coordinator deduplicates identical RTL with the same set of
textual conjuncts. It does not infer general semantic equivalence.

## Specialization modules

`optimize` defaults to `multi_width` and removes at least two bits per edited
register. Use `--transform narrow` for exactly one bit or `--transform width`
to consider every smaller positive width.

The width, mux, arithmetic, register_merge and fifo transforms use the paired
adapter in transformations/specialization.h. Each generator emits complete
RTL and a suggested predicate. Discovery matches the proposed RTL against
the generator output. The driver selects the default paired module and
the user can override it. The optional ring-buffer induction obligations
are generated in verification/product.cpp. See tests/optimizations.py for
positive and negative integration examples.

### Guided discovery

Run these examples from `hw-cbmc/src/vrs`.

```sh
./vrs optimize --top choose --parent tests/choose_parent.sv --transform mux tests/choose.sv
printf '%s\n' '{"alternatives":["q < 16"]}' > runs/width-hint.json
./vrs optimize --top wide_counter --parent tests/width_parent.sv --transform width --problem runs/width-hint.json --budget 1 tests/wide_counter.sv
```

* `mux` offers either branch of a simple continuous ternary assignment in a
  single-module file. The paired `select_branch` module suggests the selector
  or its negation. The default objective counts AIG AND nodes.
* `width` recognizes single internal unsigned reg/logic declarations including
  `[W-1:0]`. EBMC supplies the state slice and source location. The edit fixes
  the new width for the elaborated configuration. Reverify other configurations.
* With the default width synthesizer in context or feedback search, decimal
  bounds like `q < 16` or `q <= 13` in guards, baseline or problem alternatives
  prioritize the corresponding four-bit proposal (`range_hint`). Alternatives
  remain hypotheses. Exhaustive search keeps its original order.
* When a parent refutes a single width guard, VRS tries a wider candidate
  that fits the peak value in that parent trace (`parent_width`). Follow
  `predecessor` in the report to inspect the failed case. Unsupported trace
  encodings or missing samples leave normal enumeration in place.

Hints only change which trials run first. A finite search budget may miss
a better candidate. Each candidate must pass the usual verification checks.
