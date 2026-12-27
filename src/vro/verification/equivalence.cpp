/*******************************************************************\

Module: In-memory VRO equivalence checking

\*******************************************************************/

#include "context.h"

#include <ebmc/ebmc_error.h>
#include <ebmc/joint_induction.h>
#include <temporal-logic/normalize_property.h>
#include <trans-word-level/unwind.h>
#include <verilog/sva_expr.h>

bool vro::feasible_prefix(
  const transition_systemt &system,
  const exprt &condition,
  const ebmc_solver_factoryt &factory,
  message_handlert &messages,
  std::size_t frames,
  const exprt &initial)
{
  const namespacet ns(system.symbol_table);
  auto solver = factory(ns, messages);
  auto &decision = solver.decision_procedure();
  auto relation = system.trans_expr;
  relation.init() = and_exprt(relation.init(), initial);
  relation.invar() = and_exprt(relation.invar(), condition);
  unwind(relation, messages, decision, frames, ns);
  const auto status = decision();
  if(status == decision_proceduret::resultt::D_UNSATISFIABLE)
    return false;
  if(status != decision_proceduret::resultt::D_SATISFIABLE)
    throw ebmc_errort() << "Cannot establish initial feasibility";
  return true;
}

static ebmc_propertiest::propertyt prove(
  const transition_systemt &system,
  const irep_idt &goal,
  const exprt &claim,
  const exprt &lemma,
  std::size_t depth,
  const ebmc_solver_factoryt &factory,
  message_handlert &messages)
{
  if(depth == 0)
    throw ebmc_errort() << "Expected positive induction depth";
  if(!vro::feasible_prefix(system, true_exprt(), factory, messages))
    throw ebmc_errort() << "Inconsistent initial states or input condition";
  ebmc_propertiest obligations;
  auto add = [&](const irep_idt &name, const exprt &predicate)
  {
    ebmc_propertiest::propertyt p;
    p.number = obligations.properties.size();
    p.name = p.identifier = name;
    p.mode = system.main_symbol->mode;
    p.original_expr = sva_always_exprt(predicate);
    p.normalized_expr = normalize_property(p.original_expr);
    obligations.properties.push_back(std::move(p));
  };
  add(goal, claim);
  // A lemma to prove jointly, never an assumption on subsequent states.
  if(!lemma.is_true())
    add("vro.state", lemma);
  auto result =
    joint_induction(depth, false, system, obligations, factory, messages);
  if(result.status == property_checker_resultt::statust::VERIFICATION_RESULT)
    for(auto &p : result.properties)
      if(p.identifier == goal)
        return std::move(p);
  throw ebmc_errort() << "Missing verification result";
}

ebmc_propertiest::propertyt vro::check_equivalence(
  const productt &product,
  std::size_t depth,
  const ebmc_solver_factoryt &factory,
  message_handlert &messages)
{
  return prove(
    product.system,
    "vro.outputs",
    product.output_agreement,
    product.state_agreement,
    depth,
    factory,
    messages);
}

ebmc_propertiest::propertyt vro::validate_context(
  const transition_systemt &system,
  const exprt &claim,
  std::size_t depth,
  const ebmc_solver_factoryt &factory,
  message_handlert &messages)
{
  validate_predicate(system, claim);
  return prove(
    system, "vro.context", claim, true_exprt(), depth, factory, messages);
}
