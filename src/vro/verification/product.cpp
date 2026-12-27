/*******************************************************************\

Module: VRO synchronous equivalence product

\*******************************************************************/

#include "product.h"

#include <util/find_symbols.h>
#include <util/std_expr.h>

#include <ebmc/ebmc_error.h>
#include <temporal-logic/temporal_logic.h>
#include <verilog/verilog_types.h>
#include <verilog/verilog_bits.h>

#include "../variant.h"

#include <map>
#include <set>

namespace vro
{
using idst = std::set<irep_idt>;
using renamingt = std::map<irep_idt, irep_idt>;

static void rename(exprt &expr, const renamingt &map)
{
  if(expr.id() == ID_symbol || expr.id() == ID_next_symbol)
    expr.set(ID_identifier, map.at(expr.get(ID_identifier)));
  for(auto &op : expr.operands())
    rename(op, map);
}

// EBMC's word-level instantiator gives each named choice its own namespace
// and timeframe. Keep its identifier unchanged in rename(), even when it
// also names a wire. The product quantifies over every shared choice stream.
using choicest = std::map<irep_idt, typet>;

// Admit only total networks given the inputs and choices. A cyclic candidate could
// otherwise eliminate the precise inputs on which it disagrees.
static void check_expression(
  const exprt &expr,
  const symbol_tablet &symbols,
  const idst &allowed,
  choicest *choices = nullptr)
{
  if(expr.id() == ID_symbol)
  {
    auto id = to_symbol_expr(expr).identifier();
    if(!allowed.count(id) || expr.type() != symbols.lookup_ref(id).type)
      throw ebmc_errort() << "Unexpected or mistyped signal " << id;
  }
  else if(expr.id() == ID_nondet_symbol)
  {
    const auto id = expr.get(ID_identifier);
    if(
      !choices || id.empty() || !expr.operands().empty() ||
      choices->emplace(id, expr.type()).first->second != expr.type())
      throw ebmc_errort() << "Invalid or conflicting nondeterministic choice "
                          << id;
  }
  else if(
    expr.id() == ID_next_symbol || expr.id() == ID_constraint_select_one ||
    expr.id() == ID_function_call || expr.id() == ID_verilog_past ||
    is_temporal_operator(expr))
    throw ebmc_errort() << "Unsupported expression in equivalence check: "
                        << expr.id();
  for(const auto &op : expr.operands())
    check_expression(op, symbols, allowed, choices);
}

struct drivert
{
  const exprt &lhs, &rhs;
};
using definitionst = std::map<irep_idt, drivert>;

// A concatenated port connection drives every leaf from the same RHS.
// Preserve EBMC's bit ordering in the original equation. Index dependencies
// conservatively on the complete RHS for each destination.
static void collect_driver(
  const exprt &lhs,
  const exprt &rhs,
  const irep_idt &kind,
  definitionst &defs,
  bool allow_concat)
{
  if(allow_concat && lhs.id() == ID_concatenation)
  {
    mp_integer width = 0;
    for(const auto &part : lhs.operands())
    {
      const auto bits = verilog_bits_opt(part.type());
      if(!bits || *bits <= 0)
        throw ebmc_errort() << "Invalid concatenation destination width";
      width += *bits;
      collect_driver(part, rhs, kind, defs, true);
    }
    if(width == 0 || verilog_bits_opt(lhs.type()) != width)
      throw ebmc_errort() << "Inconsistent concatenation width";
    return;
  }
  if(lhs.id() != kind)
    throw ebmc_errort() << "Unsupported equation destination " << lhs.id();
  const auto id = lhs.get(ID_identifier);
  if(!defs.emplace(id, drivert{lhs, rhs}).second)
    throw ebmc_errort() << "Multiple drivers of " << id;
}

static void collect(
  const exprt &expr,
  const irep_idt &kind,
  definitionst &defs,
  bool allow_concat = false)
{
  if(expr.is_true())
    return;
  if(expr.id() == ID_and)
  {
    for(const auto &op : expr.operands())
      collect(op, kind, defs, allow_concat);
    return;
  }
  if(expr.id() != ID_equal)
    throw ebmc_errort() << "Expected an equation for equivalence";
  const auto &eq = to_equal_expr(expr);
  if(eq.lhs().type() != eq.rhs().type())
    throw ebmc_errort() << "Incompatible equation types";
  collect_driver(eq.lhs(), eq.rhs(), kind, defs, allow_concat);
}

static void visit_wire(
  const irep_idt &id,
  const definitionst &wires,
  idst &active,
  idst &done)
{
  auto it = wires.find(id);
  if(it == wires.end() || done.count(id))
    return;
  if(!active.insert(id).second)
    throw ebmc_errort() << "Combinational cycle at " << id;
  for(const auto &dep : find_symbol_identifiers(it->second.rhs))
    visit_wire(dep, wires, active, done);
  active.erase(id);
  done.insert(id);
}

static idst validate(
  const transition_systemt &system,
  const idst &inputs,
  const idst &outputs,
  choicest &choices)
{
  const auto &table = system.symbol_table;
  for(const auto &entry : table.symbols)
  {
    const auto &symbol = entry.second;
    if(
      symbol.module == system.main_symbol->name && symbol.is_property &&
      symbol.value.id() == ID_sva_assume)
      throw ebmc_errort() << "Embedded assumptions are unsupported for --check";
  }
  const auto &rel = system.trans_expr;
  definitionst wires, updates;
  collect(rel.invar(), ID_symbol, wires, true);
  collect(rel.trans(), ID_next_symbol, updates);
  idst states, signals = inputs;
  for(const auto &state : system.state_variables())
  {
    states.insert(state.identifier());
    signals.insert(state.identifier());
  }
  // Restrict initialisation to the common state layout. Edits must not
  // constrain the initial inputs through changed combinational logic.
  check_expression(rel.init(), table, states);
  if(states.size() != updates.size())
    throw ebmc_errort() << "Incomplete state update relation";
  for(const auto &wire : wires)
    if(!signals.insert(wire.first).second)
      throw ebmc_errort() << "Wire drives input or state " << wire.first;
  for(const auto &output : outputs)
    if(!signals.count(output))
      throw ebmc_errort() << "Undriven output " << output;
  for(const auto *defs : {&wires, &updates})
    for(const auto &entry : *defs)
    {
      const auto &id = entry.first;
      auto symbol = table.lookup(id);
      if(
        !symbol || symbol->type != entry.second.lhs.type() ||
        (defs == &updates && !states.count(id)))
        throw ebmc_errort() << "Invalid definition of " << id;
      check_expression(entry.second.rhs, table, signals, &choices);
    }
  idst active, done;
  for(const auto &wire : wires)
    visit_wire(wire.first, wires, active, done);
  return signals;
}

static void
ports(const transition_systemt &reference, idst &inputs, idst &outputs)
{
  for(const auto &port : to_module_type(reference.main_symbol->type).ports())
  {
    if(port.input() == port.output())
      throw ebmc_errort() << "Unsupported port direction for "
                          << port.identifier();
    (port.input() ? inputs : outputs).insert(port.identifier());
  }
}

void validate_predicate(const transition_systemt &system, const exprt &claim)
{
  idst inputs, outputs;
  ports(system, inputs, outputs);
  if(claim.type().id() != ID_bool)
    throw ebmc_errort() << "Context condition must be Boolean";
  choicest choices;
  const auto signals = validate(system, inputs, outputs, choices);
  auto known = choices;
  check_expression(claim, system.symbol_table, signals, &known);
  if(known != choices)
    throw ebmc_errort() << "Context introduced a nondeterministic choice";
}

// For different state layouts require independent constant initialisers.
// Uninitialised bits must have an exact counterpart. Never constrain a
// changed register to agree at time zero simply to make the proof pass.
static idst free_states(const transition_systemt &system)
{
  definitionst initial;
  collect(system.trans_expr.init(), ID_symbol, initial);
  for(const auto &entry : initial)
    if(entry.second.rhs.id() != ID_constant)
      throw ebmc_errort() << "Structural edits require constant initial values";
  idst result;
  for(const auto &state : system.state_variables())
    if(!initial.count(state.identifier()))
      result.insert(state.identifier());
  return result;
}

productt build_product(
  const transition_systemt &reference,
  const transition_systemt &candidate,
  const exprt &condition,
  const std::set<irep_idt> &divergent)
{
  if(reference.main_symbol->type != candidate.main_symbol->type)
    throw ebmc_errort() << "Equivalence requires matching ports";
  idst inputs, outputs;
  ports(reference, inputs, outputs);
  if(outputs.empty())
    throw ebmc_errort() << "No top-level outputs to compare";
  if(condition.type().id() != ID_bool)
    throw ebmc_errort() << "Input condition must be Boolean";
  check_expression(condition, reference.symbol_table, inputs);
  choicest choices;
  const auto originals = validate(reference, inputs, outputs, choices);
  auto known = choices;
  const auto signals = validate(candidate, inputs, outputs, known);
  if(known != choices)
    throw ebmc_errort() << "Candidate introduced a nondeterministic choice";
  idst left, right;
  for(const auto &state : reference.state_variables())
    left.insert(state.identifier());
  for(const auto &state : candidate.state_variables())
    right.insert(state.identifier());
  const bool same =
    left == right && reference.trans_expr.init() == candidate.trans_expr.init();
  auto paired = same ? left : free_states(reference);
  if(!same && paired != free_states(candidate))
    throw ebmc_errort() << "Unmatched uninitialised state";

  productt product;
  product.system = clone_design(reference);
  auto &table = product.system.symbol_table;
  renamingt map;
  exprt::operandst state_eq, output_eq, initial_eq;
  for(const auto &id : signals)
  {
    auto copy = candidate.symbol_table.lookup_ref(id);
    const auto *original =
      originals.count(id) ? reference.symbol_table.lookup(id) : nullptr;
    if(
      (inputs.count(id) || outputs.count(id) || paired.count(id)) &&
      (!original || original->type != copy.type))
      throw ebmc_errort() << "Incompatible shared signal " << id;
    if(inputs.count(id))
    {
      map.emplace(id, id);
      continue;
    }
    copy.name = "vro::candidate::" + id2string(id);
    copy.pretty_name = copy.name;
    copy.base_name = copy.name;
    copy.module = reference.main_symbol->name;
    copy.is_input = copy.is_output = false;
    copy.value.make_nil();
    map.emplace(id, copy.name);
    if(original && original->type == copy.type)
    {
      const equal_exprt equal(original->symbol_expr(), copy.symbol_expr());
      if(original->is_state_var && !divergent.count(id))
        state_eq.push_back(equal);
      if(paired.count(id))
        initial_eq.push_back(equal);
      if(outputs.count(id))
        output_eq.push_back(equal);
    }
    if(table.add(copy))
      throw ebmc_errort() << "Product symbol collision: " << copy.name;
  }
  product.output_agreement = conjunction(output_eq);
  product.state_agreement = conjunction(state_eq);
  auto rhs = candidate.trans_expr;
  rename(rhs, map);
  auto relation = reference.trans_expr;
  relation.init() =
    conjunction({relation.init(), rhs.init(), conjunction(initial_eq)});
  relation.invar() = conjunction({relation.invar(), rhs.invar(), condition});
  relation.trans() = and_exprt(relation.trans(), rhs.trans());
  set_relation(product.system, std::move(relation));
  return product;
}
} // namespace vro
