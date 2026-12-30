/*******************************************************************\

Module: VRO specialisation using proved interface properties

\*******************************************************************/

#include "contracts.h"
#include "optimization.h"
#include "operand_specialization.h"

#include <util/bitvector_types.h>
#include <util/find_symbols.h>
#include <util/std_expr.h>

#include <ebmc/ebmc_error.h>

#include <algorithm>
#include <set>

namespace vro
{
namespace
{
class property_optimizert final : public optimizert
{
public:
  property_optimizert(
    const contract_checkert &checker,
    const componentt &component,
    const contractt &facts,
    std::vector<obligationt> &checks,
    std::vector<trialt> &filtered,
    branch_statst &branches, unsigned limit, bool observe, bool sequential, bool cegis)
    : checker(checker), facts(facts), checks(checks), filtered(filtered),
      branches(branches), limit(limit), observe(observe), sequential(sequential), cegis(cegis)
  {
    for(const auto &port : component.ports)
      if(port.direction == ID_input)
        inputs.insert(port.signal.identifier());
    for(const auto &fact : facts)
      for(const auto &id : find_symbol_identifiers(fact.predicate))
        constrained.insert(id);
  }

  std::vector<proposalt> discover(
    const designt &,
    const target_filtert &,
    std::optional<unsigned>,
    const range_findert &) const override;

private:
  const contract_checkert &checker;
  const contractt &facts;
  std::vector<obligationt> &checks;
  std::vector<trialt> &filtered;
  branch_statst &branches;
  unsigned limit;
  bool observe, sequential, cegis;
  std::set<irep_idt> inputs, constrained;

  bool relevant(const exprt &expr) const
  {
    for(const auto &id : find_symbol_identifiers(expr))
      if(constrained.count(id))
        return true;
    return false;
  }

  exprt simplify_control(const exprt &, const exprt &path) const;
};

// Treat every symbol outside the contract as free. A replacement inside
// a branch need only hold while that branch contributes to the result.
exprt property_optimizert::simplify_control(
  const exprt &expr,
  const exprt &path) const
{
  if(!relevant(expr))
    return expr;
  if(expr.type().id() == ID_bool)
  {
    if(checker.sufficient(facts, implies_exprt(path, expr)))
      return true_exprt();
    if(checker.sufficient(facts, implies_exprt(path, not_exprt(expr))))
      return false_exprt();
  }
  if(expr.id() == ID_if)
  {
    const auto &choice = to_if_expr(expr);
    auto guard = simplify_control(choice.cond(), path);
    if(guard.is_true() || guard.is_false())
      return simplify_control(
        guard.is_true() ? choice.true_case() : choice.false_case(), path);
    auto yes = simplify_control(choice.true_case(), and_exprt(path, guard));
    auto no =
      simplify_control(choice.false_case(), and_exprt(path, not_exprt(guard)));
    return yes == no ? yes : if_exprt(guard, yes, no);
  }
  if(expr.id() == ID_and || expr.id() == ID_or)
  {
    const bool all = expr.id() == ID_and;
    // A term only matters when every other term has the neutral value.
    // Use updated siblings after each edit so two equivalent terms cannot
    // justify deleting each other. This also handles reversed operand order.
    auto terms = expr.operands();
    for(auto it = terms.begin(); it != terms.end();)
    {
      exprt::operandst active{path};
      for(auto other = terms.begin(); other != terms.end(); ++other)
        if(other != it)
          active.push_back(all ? *other : not_exprt(*other));
      auto term = simplify_control(*it, conjunction(active));
      if(all ? term.is_false() : term.is_true())
        return term;
      if(all ? term.is_true() : term.is_false())
        it = terms.erase(it);
      else
        *it++ = std::move(term);
    }
    return all ? conjunction(terms) : disjunction(terms);
  }
  auto result = expr;
  for(auto &op : result.operands())
    op = simplify_control(op, path);
  return result;
}

std::vector<proposalt> property_optimizert::discover(
  const designt &design,
  const target_filtert &selected,
  std::optional<unsigned> width,
  const range_findert &find_ranges) const
{
  std::vector<proposalt> proposals;
  const target_filtert local = [&](const irep_idt &id)
  { return selected(id) && !inputs.count(id); };
  if(branches.share)
    return discover_sharing(design, local, checker, checks, branches, limit);
  auto propose = [&](proposalt edit, const contractt &supporting_facts)
  {
    if(!checker.sufficient(supporting_facts, edit.condition))
    {
      filtered.emplace_back(edit).outcome = "insufficient_support";
      return;
    }
    // Keep only edits that depend on the context. Recheck the actual
    // rewrite condition in the parent independently of this explanation.
    const auto support = checker.minimize(supporting_facts, edit.condition);
    if(support.empty())
    {
      filtered.emplace_back(edit).outcome = "context_independent";
      return;
    }
    for(const auto &clause : support)
      edit.support.push_back(clause.description);
    proposals.push_back(std::move(edit));
  };
  auto visit = [&](const symbol_exprt &signal, const exprt &rhs)
  {
    if(!local(signal.identifier()) || design.ns.lookup(signal).is_input)
      return;
    const auto &type = rhs.type();
    if(
      type.id() != ID_bool && type.id() != ID_signedbv &&
      type.id() != ID_unsignedbv)
      return;
    const auto control = simplify_control(rhs, true_exprt());
    const auto bits =
      type.id() == ID_bool ? 1 : to_bitvector_type(type).get_width();
    auto rewrite =
      [&](
        const char *method, const exprt &replacement, const contractt &support)
    {
      if(replacement != rhs && replacement.type() == type)
        propose(
          {method,
           signal.identifier(),
           bits,
           bits,
           rhs,
           replacement,
           equal_exprt(rhs, replacement),
           false},
          support);
    };

    // Ask only about operands of matched operations. Keep inferred facts
    // local to this definition so traversal order cannot change later sites.
    const auto first = checks.size();
    const auto shared = specialize_operands(
      control,
      [&](const exprt &guard, const symbol_exprt &operand)
      { return checker.infer_operand(guard, operand, checks); });
    if(shared != control)
    {
      auto support = facts;
      for(auto i = first; i < checks.size(); ++i)
        if(checks[i].status == "PROVED")
          support.push_back(checks[i].clause);
      if(checker.sufficient(support, false_exprt()))
        throw ebmc_errort() << "Inconsistent operand facts";
      rewrite("operand-specialisation", shared, support);
    }
    // Fall back to the control-only edit if sharing fails proof or cost.
    rewrite("control-simplification", control, facts);
  };
  for(const auto &eq : design.wire_equations())
    visit(to_symbol_expr(eq.lhs()), eq.rhs());
  for(const auto &state : design.system.state_variables())
    if(const auto *update = design.update(state))
      visit(state, *update);
  discover_demand(design, local, proposals);
  discover_products(design, local, checker, branches, checks, proposals);
  if(limit)
    discover_branches(design, local, checker, limit, observe, sequential, cegis, branches, checks, proposals);
  std::stable_sort(
    proposals.begin(),
    proposals.end(),
    [](const auto &a, const auto &b)
    { return id2string(a.target) < id2string(b.target); });
  if(find_ranges)
  {
    for(auto &edit : find_ranges(local))
      proposals.push_back(std::move(edit));
    return proposals;
  }
  // Count unsupported narrowing opportunities even when no facts were proved.
  for(auto &edit : arithmetic_narrowingt{}.discover(design, local, width))
    if(relevant(edit.condition))
      propose(std::move(edit), facts);
    else
      filtered.emplace_back(edit).outcome = "no_relevant_fact";
  return proposals;
}
} // namespace

optimization_resultt optimize_properties(
  const transition_systemt &original,
  const optimization_optionst &options,
  const ebmc_solver_factoryt &factory,
  const technology_dbt &tech,
  message_handlert &ui,
  std::ostream &out)
{
  const auto start = std::chrono::steady_clock::now();
  const auto component =
    bind_component(original, resolve_instance(original, options.instance));
  const contract_checkert checker(
    original, component, options.induction, factory, ui);
  contractt facts;
  auto checks = options.share ? std::vector<obligationt>{} : checker.discover();
  for(const auto &check : checks)
    if(check.status == "PROVED")
      facts.push_back(check.clause);
  if(checker.sufficient(facts, false_exprt()))
    throw ebmc_errort() << "Inconsistent interface facts";
  std::vector<trialt> filtered;
  branch_statst branches;
  branches.share = options.share;
  branches.domain_limit = options.domain_limit;
  const property_optimizert optimizer(
    checker, component, facts, checks, filtered, branches, options.branch_limit,
    options.observability, options.sequential, options.cegis);
  const std::chrono::duration<double> setup =
    std::chrono::steady_clock::now() - start;
  auto result = optimize(original, optimizer, options, factory, tech, ui, out);

  result.discovery_seconds += setup.count();
  for(auto &entry : filtered)
    result.filtered.push_back(std::move(entry));

  std::size_t proved = 0, unknown = 0, refuted = 0, deepest = 0;
  for(const auto &check : checks)
  {
    deepest = std::max(deepest, check.depth);
    if(check.status == "PROVED")
      ++proved;
    else if(check.status == "REFUTED")
      ++refuted;
    else
      ++unknown;
  }
  out << "Discovery: proved=" << proved << " refuted=" << refuted
      << " unknown=" << unknown << " deepest_k=" << deepest << '\n';
  out << "Mux sites: " << branches.sites << " queries=" << branches.queries.size()
      << " proposed=" << branches.proposed << " skipped=" << branches.skipped << '\n';
  result.branches = std::move(branches);
  result.discovery = std::move(checks);
  result.inconclusive |= unknown != 0;
  return result;
}
} // namespace vro
