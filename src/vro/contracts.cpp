#include "contracts.h"

#include <util/expr_iterator.h>
#include <util/find_symbols.h>
#include <util/std_expr.h>

#include <ebmc/ebmc_error.h>
#include <verilog/verilog_language.h>

#include "optimization.h"

#include <algorithm>
#include <sstream>

namespace vro
{
static exprt formula(const contractt &contract)
{
  exprt::operandst predicates;
  for(const auto &clause : contract)
    predicates.push_back(clause.predicate);
  return conjunction(predicates);
}

clauset contract_checkert::parse(const std::string &text) const
{
  verilog_languaget language;
  const namespacet ns(system.symbol_table);
  exprt predicate;
  if(
    language.to_expr(
      text, id2string(component.instance.id), predicate, ns, ui) ||
    predicate.type().id() != ID_bool)
    throw ebmc_errort() << "Expected a Boolean Verilog interface predicate: "
                        << text;
  for(const auto &id : find_symbol_identifiers(predicate))
  {
    const auto &ports = component.ports;
    if(
      std::none_of(
        ports.begin(),
        ports.end(),
        [&](const auto &port)
        {
          return port.direction == ID_input && port.signal.identifier() == id;
        }))
      throw ebmc_errort() << "Expected an input of " << component.instance.path
                          << ": " << id;
  }
  for(auto it = predicate.depth_begin(); it != predicate.depth_end(); ++it)
    if(it->id() == ID_nondet_symbol)
      throw ebmc_errort() << "Nondeterministic contract expression";
  validate_predicate(system, predicate);
  return {"user", text, std::move(predicate)};
}

obligationt contract_checkert::check(
  const clauset &clause,
  std::optional<trans_tracet> *witness) const
{
  std::size_t depth = 0;
  std::ostringstream log;
  std::vector<attemptt> attempts;
  auto result = induction.run(
    "contract",
    log,
    [&](auto k)
    {
      depth = k;
      return validate_context(system, clause.predicate, k, factory, ui);
    }, &attempts);
  // Only base-case counterexamples give a reachable failing frame.
  const auto frame = result.witness_trace &&
      (result.is_refuted() || result.is_refuted_with_bound())
    ? result.witness_trace->get_min_failing_timeframe() : std::nullopt;
  if(witness)
    *witness = std::move(result.witness_trace);
  return {
    clause,
    result.is_proved()                                      ? "PROVED"
    : result.is_refuted() || result.is_refuted_with_bound() ? "REFUTED"
                                                            : "UNKNOWN",
    depth, {}, frame, std::move(attempts)};
}

// No transition relation here. Treat interface inputs as independent to
// avoid proving a circular implication through the surrounding design.
bool contract_checkert::satisfiable(const exprt &predicate) const
{
  const namespacet ns(system.symbol_table);
  auto solver = factory(ns, ui);
  auto &decision = solver.decision_procedure();
  decision.set_to_true(predicate);
  const auto result = decision();
  if(result == decision_proceduret::resultt::D_ERROR)
    throw ebmc_errort() << "Interface SAT check failed";
  return result == decision_proceduret::resultt::D_SATISFIABLE;
}

bool contract_checkert::sufficient(const contractt &contract, const exprt &goal)
  const
{
  return !satisfiable(and_exprt(formula(contract), not_exprt(goal)));
}

// Deletion preserves sufficiency. Prefer dropping the tighter numeric
// bounds first, so that a weaker proved threshold can survive.
contractt
contract_checkert::minimize(contractt clauses, const exprt &goal) const
{
  for(std::size_t i = clauses.size(); i > 0; --i)
  {
    auto trial = clauses;
    trial.erase(trial.begin() + i - 1);
    if(sufficient(trial, goal))
      clauses = std::move(trial);
  }
  return clauses;
}

static json_arrayt descriptions(const contractt &clauses)
{
  json_arrayt result;
  for(const auto &c : clauses)
    result.push_back(json_stringt(c.description));
  return result;
}

static std::string viability_name(viabilityt result)
{
  switch(result)
  {
  case viabilityt::INCONSISTENT:
    return "INCONSISTENT";
  case viabilityt::REALIZABLE:
    return "REALIZABLE";
  case viabilityt::UNREALIZABLE:
    return "UNREALIZABLE";
  case viabilityt::INTERNAL_CHOICES:
  case viabilityt::UNKNOWN:
    return "UNKNOWN";
  }
  UNREACHABLE;
}

json_objectt obligation_json(const obligationt &obligation)
{
  json_objectt row;
  row["kind"] = json_stringt(obligation.clause.kind);
  row["predicate"] = json_stringt(obligation.clause.description);
  row["status"] = json_stringt(obligation.status);
  row["depth"] = json_numbert(std::to_string(obligation.depth));
  if(obligation.failing_frame)
    row["failing_frame"] = json_numbert(std::to_string(*obligation.failing_frame));
  if(obligation.activation_frame)
    row["activation_frame"] =
      json_numbert(std::to_string(*obligation.activation_frame));
  return row;
}

int contract_checkert::report(
  const std::vector<std::string> &audit,
  const std::string &goal,
  const irep_idt &target,
  unsigned width,
  std::ostream &out) const
{
  const bool discovery = audit.empty();
  exprt requirement = goal.empty() ? true_exprt() : parse(goal).predicate;
  std::optional<proposalt> edit;
  if(!target.empty())
  {
    if(!component.instance.contains(target))
      throw ebmc_errort() << "Target outside selected instance";
    const designt design(system);
    auto proposals = arithmetic_narrowingt{}.discover(
      design, [&](const auto &id) { return id == target; }, width);
    if(proposals.size() != 1)
      throw ebmc_errort()
        << "Expected one eligible arithmetic narrowing target";
    edit = std::move(proposals.front());
    requirement = edit->condition;
  }
  std::vector<obligationt> checks;
  if(discovery)
    checks = discover();
  else
    for(const auto &text : audit)
      checks.push_back(check(parse(text)));

  json_objectt report;
  report["instance"] = json_stringt(id2string(component.instance.path));
  report["module"] = json_stringt(id2string(component.instance.module));
  report["mode"] = json_stringt(discovery ? "discover" : "audit");
  contractt contract;
  json_arrayt rows;
  for(const auto &obligation : checks)
  {
    const auto &c = obligation.clause;
    rows.push_back(obligation_json(obligation));
    if(!discovery || obligation.status == "PROVED")
      contract.push_back(c);
  }
  report["obligations"] = std::move(rows);
  const auto combined = formula(contract);
  const bool consistent = satisfiable(combined);
  report["consistent"] = jsont::json_boolean(consistent);
  report["contract"] = descriptions(contract);
  const auto context = check({"contract", "conjunction", combined});
  report["context"] = json_stringt(context.status);
  report["context_depth"] = json_numbert(std::to_string(context.depth));
  int code = context.status == "PROVED"    ? 0
             : context.status == "REFUTED" ? 10
                                           : 11;
  if(!consistent)
    code = 10;
  if(!discovery)
  {
    if(consistent)
      report["irredundant"] = descriptions(minimize(contract, combined));
    report["full_control_viability"] = json_stringt(
      !consistent ? "INCONSISTENT"
      : context.status == "PROVED"
        ? "REALIZABLE"
        : viability_name(
            viability(system, combined, induction.limit, factory, ui)));
  }

  if(!goal.empty() || edit)
  {
    if(edit)
    {
      report["target"] = json_stringt(id2string(target));
      report["width"] = json_numbert(std::to_string(width));
    }
    else
      report["goal"] = json_stringt(goal);
    const auto goal_check = check({"goal", goal, requirement});
    report["goal_context"] = json_stringt(goal_check.status);
    // For a narrowing condition, even internal signals in the obligation
    // are free in this SAT query. This can miss sequential invariants.
    const bool enough = consistent && sufficient(contract, requirement);
    report["sufficient"] = jsont::json_boolean(enough);
    // A failed audit can still suggest a weaker contract by dropping
    // unproved clauses. Preserve the audit exit status in that case.
    if(!discovery && code != 0 && goal_check.status == "PROVED")
    {
      contractt guaranteed;
      for(const auto &obligation : checks)
        if(obligation.status == "PROVED")
          guaranteed.push_back(obligation.clause);
      if(sufficient(guaranteed, requirement))
        report["suggested_repair"] =
          descriptions(minimize(guaranteed, requirement));
    }
    if(enough && code == 0 && goal_check.status == "PROVED")
    {
      const auto selected = minimize(contract, requirement);
      report["synthesized"] = descriptions(selected);
      if(edit)
      {
        // Never constrain the integrated check by the inferred contract.
        const auto candidate = compose(system, {*edit});
        const auto product = build_product(system, candidate, true_exprt());
        std::ostringstream log;
        const auto proof = induction.run(
          "equivalence",
          log,
          [&](auto k) { return check_equivalence(product, k, factory, ui); });
        report["integrated_equivalence"] =
          json_stringt(proof.status_as_string());
        if(!proof.is_proved())
          code = proof.is_refuted() || proof.is_refuted_with_bound() ? 10 : 11;
      }
    }
    else if(code == 0)
      code = goal_check.status == "REFUTED" ? 10 : 11;
  }
  out << report << std::endl;
  return code;
}
} // namespace vro
