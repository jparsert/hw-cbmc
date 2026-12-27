// Derive sufficient invariants from mux replacements in the elaborated model.
#include "optimization.h"

#include <util/bitvector_types.h>
#include <util/arith_tools.h>
#include <util/bitvector_expr.h>
#include <util/replace_symbol.h>
#include <util/simplify_expr.h>
#include <util/expr_util.h>
#include <util/find_symbols.h>
#include <set>
#include <util/std_expr.h>
#include <verilog/expr2verilog.h>

#include <algorithm>
#include <chrono>
#include <map>

namespace vro
{
namespace
{
struct candidatet
{
  irep_idt target;
  exprt rhs, path;
  std::vector<std::size_t> location;
  bool keep_true;
  std::size_t removed;
};

std::size_t nodes(const exprt &e)
{
  std::size_t n = 0;
  e.visit_pre([&](const exprt &) { ++n; });
  return n;
}

// The enclosing mux path is sufficient even below arbitrary pure operators.
// Keep operand positions so a repeated expression is changed only at this site.
void collect(
  const irep_idt &target, const exprt &rhs, const exprt &e, const exprt &path,
  std::vector<std::size_t> &location, std::vector<candidatet> &out)
{
  if(e.id() == ID_if && (e.type().id() == ID_bool ||
     e.type().id() == ID_unsignedbv || e.type().id() == ID_signedbv))
  {
    const auto &mux = to_if_expr(e);
    const auto overhead = 1 + nodes(mux.cond());
    for(bool yes : {true, false})
      out.push_back({target, rhs, path, location, yes,
        overhead + nodes(yes ? mux.false_case() : mux.true_case())});
  }
  for(std::size_t i = 0; i < e.operands().size(); ++i)
  {
    auto active = path;
    if(e.id() == ID_if && i != 0)
    {
      const auto &guard = to_if_expr(e).cond();
      const exprt selected = i == 1 ? guard : not_exprt(guard);
      active = path.is_true() ? selected : exprt(and_exprt(path, selected));
    }
    location.push_back(i);
    collect(target, rhs, e.operands()[i], active, location, out);
    location.pop_back();
  }
}
// Follow parent bindings as well as local wires. Stop at register outputs:
// these are structural dependencies, not semantic essential-support claims.
using wire_mapt = std::map<irep_idt, const exprt *>;

void profile(
  branch_queryt &query, const exprt &goal, const if_exprt &mux, bool keep_true,
  const wire_mapt &wires, const designt &design)
{
  query.mux_width = mux.type().id() == ID_bool
    ? 1 : to_bitvector_type(mux.type()).get_width();
  const auto &discarded = keep_true ? mux.false_case() : mux.true_case();
  discarded.visit_pre([&](const exprt &e) {
    query.discarded_multipliers += e.id() == ID_mult;
    query.discarded_adders += e.id() == ID_plus || e.id() == ID_minus;
  });
  std::set<irep_idt> seen;
  std::vector<const exprt *> pending{&goal};
  while(!pending.empty())
  {
    const auto &expr = *pending.back();
    pending.pop_back();
    expr.visit_pre([&](const exprt &e) {
      const auto &id = e.id();
      query.arithmetic += id == ID_plus || id == ID_minus || id == ID_mult ||
                          id == ID_div || id == ID_mod;
      query.comparisons += id == ID_lt || id == ID_le || id == ID_gt ||
                           id == ID_ge || id == ID_equal || id == ID_notequal;
      if(id == ID_nondet_symbol)
        query.unresolved.push_back(e.get(ID_identifier));
    });
    for(const auto &id : find_symbol_identifiers(expr))
    {
      if(!seen.insert(id).second)
        continue;
      const auto wire = wires.find(id);
      if(wire != wires.end())
        pending.push_back(wire->second);
      else if(design.ns.lookup(id).is_state_var)
        query.states.push_back(id);
      else if(design.ns.lookup(id).is_input)
        query.inputs.push_back(id);
      else
        query.unresolved.push_back(id);
    }
  }
}
// Repair the discarded arithmetic arm while retaining the selector. A
// reachable counterexample eliminates every incompatible grammar term.
void synthesize(
  const candidatet &candidate, const if_exprt &mux, const designt &design,
  const exprt &local_model,
  const contract_checkert &checker, std::vector<obligationt> &checks,
  branch_statst &stats, std::vector<proposalt> &out)
{
  const auto &arm = candidate.keep_true ? mux.false_case() : mux.true_case();
  if(arm.type().id() != ID_unsignedbv && arm.type().id() != ID_signedbv)
    return;
  auto &query = stats.queries.back();
  std::vector<exprt> grammar;
  auto add = [&](const exprt &term)
  {
    if(term != arm && term.type() == arm.type() &&
       std::find(grammar.begin(), grammar.end(), term) == grammar.end())
      grammar.push_back(term);
  };
  arm.visit_pre([&](const exprt &e) {
    if(grammar.size() < 16 && (e.id() == ID_symbol || e.is_constant()))
      add(e);
  });
  const auto leaves = grammar;
  for(const auto &term : leaves)
    if(!term.is_constant())
      for(unsigned k = 1; k <= 3 && k < to_bitvector_type(term.type()).get_width(); ++k)
        add(shl_exprt(term, from_integer(k, unsignedbv_typet(2))));

  const exprt active = candidate.keep_true ? not_exprt(mux.cond()) : mux.cond();
  const and_exprt enabled(candidate.path, active);
  std::vector<replace_symbolt> samples;
  // The verifier may return a partial trace. Only concrete mismatches prune.
  for(std::size_t i = 0; i < grammar.size() && query.guesses < 6; ++i)
  {
    const auto term = grammar[i];
    const equal_exprt equal(arm, term);
    if(std::any_of(samples.begin(), samples.end(), [&](const auto &values) {
      exprt test = equal;
      values(test);
      return simplify_expr(test, design.ns).is_false();
    }))
    {
      ++query.pruned;
      continue;
    }
    const implies_exprt claim(enabled, equal);
    if(checker.sufficient({}, implies_exprt(local_model, claim)))
      continue;
    std::optional<trans_tracet> witness;
    ++query.guesses;
    checks.push_back(checker.prove_candidate(
      {"cegis-arm", expr2verilog(claim, design.ns), claim}, &witness));
    const auto &result = checks.back();
    if(result.status == "PROVED")
    {
      auto rhs = candidate.rhs;
      auto *site = &rhs;
      for(auto index : candidate.location)
        site = &site->operands()[index];
      site->operands()[candidate.keep_true ? 2 : 1] = term;
      const auto &type = rhs.type();
      const auto width = type.id() == ID_bool ? 1 : to_bitvector_type(type).get_width();
      out.push_back({"cegis-arm", candidate.target, width, width, candidate.rhs,
        rhs, equal_exprt(candidate.rhs, rhs), false, {result.clause.description}});
      out.back().branch_query = stats.queries.size() - 1;
      return;
    }
    if(!result.failing_frame || !witness)
      continue;
    auto &values = samples.emplace_back();
    for(const auto &a : witness->states.at(*result.failing_frame).assignments)
      if(a.lhs.id() == ID_symbol && a.rhs.is_constant() && a.rhs.type() == a.lhs.type())
        values.insert(to_symbol_expr(a.lhs), a.rhs);
    ++query.samples;
    auto value = arm;
    values(value);
    value = simplify_expr(value, design.ns);
    if(value.is_constant())
      add(value);
  }
}

} // namespace

void discover_branches(
  const designt &design, const target_filtert &selected,
  const contract_checkert &checker, unsigned limit, bool observe, bool sequential, bool cegis,
  branch_statst &stats,
  std::vector<obligationt> &checks, std::vector<proposalt> &proposals)
{
  std::vector<candidatet> candidates;
  exprt::operandst local;
  wire_mapt wires;
  auto visit = [&](const symbol_exprt &v, const exprt &rhs)
  {
    if(!selected(v.identifier()) || design.ns.lookup(v).is_input)
      return;
    if(rhs.type().id() != ID_bool && rhs.type().id() != ID_unsignedbv &&
       rhs.type().id() != ID_signedbv)
      return;
    std::vector<std::size_t> location;
    collect(v.identifier(), rhs, rhs, true_exprt(), location, candidates);
  };
  for(const auto &eq : design.wire_equations())
  {
    const auto &v = to_symbol_expr(eq.lhs());
    wires.emplace(v.identifier(), &eq.rhs());
    if(selected(v.identifier()) && !design.ns.lookup(v).is_input)
      local.push_back(eq);
    visit(v, eq.rhs());
  }
  for(const auto &v : design.system.state_variables())
    if(const auto *rhs = design.update(v))
      visit(v, *rhs);
  stats.sites = candidates.size() / 2;
  std::stable_sort(candidates.begin(), candidates.end(),
    [](const auto &a, const auto &b) { return a.removed > b.removed; });
  const auto local_model = conjunction(local);
  std::map<exprt, obligationt> cache;
  std::optional<observabilityt> fanout;
  std::vector<proposalt> recovered;
  if(observe || sequential)
    fanout.emplace(design);
  for(const auto &candidate : candidates)
  {
    if(stats.queries.size() >= limit)
    {
      ++stats.skipped;
      continue;
    }
    auto replacement = candidate.rhs;
    auto *site = &replacement;
    for(auto i : candidate.location)
      site = &site->operands()[i];
    const auto mux = to_if_expr(*site);
    const auto yes = candidate.keep_true;
    *site = yes ? mux.true_case() : mux.false_case();
    if(std::any_of(proposals.begin(), proposals.end(), [&](const auto &edit)
         { return edit.target == candidate.target && edit.replacement == replacement; }))
      continue;

    // First ask if the discarded branch is dead. If both branches can run,
    // equality is needed only on the path where their choice would change.
    const exprt guard = yes ? mux.cond() : not_exprt(mux.cond());
    const exprt dead = candidate.path.is_true() ? guard :
      exprt(or_exprt(not_exprt(candidate.path), guard));
    const or_exprt same(dead, equal_exprt(mux.true_case(), mux.false_case()));
    for(bool equality : {false, true})
    {
      if(stats.queries.size() >= limit)
      {
        ++stats.skipped;
        break;
      }
      const exprt &goal = equality ? static_cast<const exprt &>(same) : dead;
      const auto start = std::chrono::steady_clock::now();
      const std::string kind = equality ? "branch-equality" :
        candidate.path.is_true() ? "branch-guard" : "branch-implication";
      const auto description = expr2verilog(goal, design.ns);
      branch_queryt query{id2string(candidate.target), yes ? "true" : "false",
        description, kind, "", "", candidate.removed, 0, 0};
      query.path = candidate.location;
      profile(query, goal, mux, yes, wires, design);
      if(checker.sufficient({}, implies_exprt(local_model, goal)))
      {
        query.status = "LOCAL";
        query.reasoning = "local_combinational";
      }
      else
      {
        auto found = cache.find(goal);
        query.cached = found != cache.end();
        if(!query.cached)
        {
          checks.push_back(checker.prove_candidate({kind, description, goal}));
          found = cache.emplace(goal, checks.back()).first;
        }
        query.status = found->second.status;
        query.depth = found->second.depth;
        query.failing_frame = found->second.failing_frame;
        if(!query.cached)
          query.attempts = found->second.attempts;
        if(query.status == "PROVED")
        {
          query.reasoning = checker.sufficient(
            {}, implies_exprt(design.system.trans_expr.invar(), goal))
            ? "parent_combinational" : "sequential";
          const auto &type = candidate.rhs.type();
          const auto bits = type.id() == ID_bool ? 1 : to_bitvector_type(type).get_width();
          proposals.push_back({"branch-elimination", candidate.target, bits, bits,
            candidate.rhs, replacement, equal_exprt(candidate.rhs, replacement),
            false, {description}});
          proposals.back().branch_query = stats.queries.size();
          ++stats.proposed;
        }
      }
      query.seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start).count();
      stats.queries.push_back(query);
      if(query.status == "PROVED" || query.status == "LOCAL")
        break;
      // Preserve the local query list and ordering for paired ablations.
      // Only after both sufficient local tests fail, check the exact effect
      // at every affected parent output and next-state function.
      if(equality && sequential && fanout->payload(candidate.target))
      {
        const auto &type = candidate.rhs.type();
        const auto bits = type.id() == ID_bool ? 1 : to_bitvector_type(type).get_width();
        recovered.push_back({"sequential-branch", candidate.target, bits, bits,
          candidate.rhs, replacement, true_exprt(), false});
        recovered.back().branch_query = stats.queries.size() - 1;
      }
      if(equality && cegis && query.status == "REFUTED" &&
         (query.discarded_adders || query.discarded_multipliers))
        synthesize(candidate, mux, design, local_model, checker, checks, stats, recovered);
      if(equality && observe && !design.ns.lookup(candidate.target).is_state_var)
      {
        const auto started = std::chrono::steady_clock::now();
        auto &info = stats.queries.back().observation.emplace();
        const auto agreement =
          fanout->condition(candidate.target, replacement, info);
        if(agreement)
        {
          const auto label = expr2verilog(*agreement, design.ns);
          const bool combinational = checker.sufficient(
            {}, implies_exprt(design.system.trans_expr.invar(), *agreement));
          const clauset claim{"observable-agreement", label, *agreement};
          info.discovery_index = checks.size();
          if(combinational)
          {
            info.status = "PROVED";
            info.reasoning = "parent_combinational";
            checks.push_back({claim, "PROVED", 0});
          }
          else
          {
            checks.push_back(checker.prove_candidate(claim));
            info.status = checks.back().status;
            info.failing_frame = checks.back().failing_frame;
            info.reasoning = info.status == "PROVED" ? "sequential" :
              info.status == "REFUTED" ? "reachable_difference" : "inconclusive";
          }
          if(info.status == "PROVED")
          {
            const auto &type = candidate.rhs.type();
            const auto bits = type.id() == ID_bool ?
              1 : to_bitvector_type(type).get_width();
            recovered.push_back({"observable-branch", candidate.target,
              bits, bits, candidate.rhs, replacement, *agreement, false, {label}});
            recovered.back().branch_query = stats.queries.size() - 1;
          }
        }
        info.seconds = std::chrono::duration<double>(
          std::chrono::steady_clock::now() - started).count();
      }
    }
  }
  for(auto &edit : recovered)
    proposals.push_back(std::move(edit));
}
} // namespace vro
