// Counterexample-guided multiplier and shift domains on the original parent.
#include <util/arith_tools.h>
#include <util/bitvector_expr.h>
#include <util/expr_util.h>
#include <util/replace_symbol.h>
#include <util/simplify_expr.h>

#include <trans-word-level/instantiate_word_level.h>
#include <trans-word-level/unwind.h>
#include <verilog/expr2verilog.h>

#include "bit_demand.h"
#include "optimization.h"

#include <algorithm>
#include <map>
#include <set>

namespace vro
{
// A printed trace may omit internal wires. Re-solve the reachable prefix
// and ask for the value of the expression itself in one satisfying model.
std::optional<exprt> contract_checkert::sample_outside(
  const exprt &operand,
  const exprt &claim,
  std::size_t frame) const
{
  const namespacet ns(system.symbol_table);
  auto solver = factory(ns, ui);
  auto &decision = solver.decision_procedure();
  const auto frames = frame + 1;
  unwind(system.trans_expr, ui, decision, frames, ns);
  decision.set_to_false(instantiate(claim, frame, frames));
  const auto value = instantiate(operand, frame, frames);
  std::vector<exprt> bits;
  for(std::size_t bit = 0; bit < to_bitvector_type(operand.type()).get_width();
      ++bit)
    bits.push_back(decision.handle(extractbit_exprt(value, bit)));
  if(decision() != decision_proceduret::resultt::D_SATISFIABLE)
    return {};
  mp_integer n = 0;
  for(auto it = bits.rbegin(); it != bits.rend(); ++it)
  {
    n *= 2;
    const auto bit = decision.get(*it);
    if(bit.is_true())
      ++n;
    else if(!bit.is_false())
      return {};
  }
  return from_integer(n, operand.type());
}

namespace
{
struct sitet
{
  irep_idt id;
  exprt rhs;
  std::vector<std::size_t> path;
  std::size_t width;
  bool shift;
};

struct domaint
{
  std::vector<exprt> values;
  std::string proof;
};

// The zero seed is conservative. A domain is usable only after an
// unbounded proof covering every reachable operand value.
domaint infer(
  const exprt &operand,
  const namespacet &ns,
  const contract_checkert &checker,
  std::vector<obligationt> &checks)
{
  domaint domain{{from_integer(0, operand.type())}, {}};
  for(;;)
  {
    exprt::operandst cases;
    for(const auto &value : domain.values)
      cases.push_back(equal_exprt(operand, value));
    const auto claim = disjunction(cases);
    const auto description = expr2verilog(claim, ns);
    std::optional<trans_tracet> witness;
    checks.push_back(
      checker.prove_candidate({"finite-domain", description, claim}, &witness));
    const auto &result = checks.back();
    if(result.status == "PROVED")
    {
      domain.proof = description;
      return domain;
    }
    if(!result.failing_frame || domain.values.size() >= 5)
      return {};
    auto fresh = [&](const exprt &sample)
    {
      return sample.is_constant() && sample.type() == operand.type() &&
             std::find(domain.values.begin(), domain.values.end(), sample) ==
               domain.values.end();
    };
    auto sample = operand;
    if(witness && *result.failing_frame < witness->states.size())
    {
      replace_symbolt values;
      for(const auto &a : witness->states[*result.failing_frame].assignments)
        if(
          a.lhs.id() == ID_symbol && a.rhs.is_constant() &&
          a.rhs.type() == a.lhs.type())
          values.insert(to_symbol_expr(a.lhs), a.rhs);
      values(sample);
      sample = simplify_expr(sample, ns);
    }
    checks.back().sample_source = "trace";
    if(!fresh(sample))
    {
      auto value =
        checker.sample_outside(operand, claim, *result.failing_frame);
      if(!value || !fresh(*value))
      {
        checks.back().sample_source = "unavailable";
        return {};
      }
      checks.back().sample_source = "solver";
      sample = *value;
    }
    checks.back().sample_value = expr2verilog(sample, ns);
    domain.values.push_back(sample);
  }
}

// A known shift is wiring. Preserve sign fill and saturating distances.
std::optional<exprt> fixed_shift(const exprt &node, const exprt &amount)
{
  const auto distance = numeric_cast<mp_integer>(amount);
  if(!distance || *distance < 0)
    return {};
  const auto &x = node.operands()[0];
  const auto w = to_bitvector_type(x.type()).get_width();
  if(*distance == 0)
    return x;
  if(*distance >= w && node.id() != ID_ashr)
    return from_integer(0, x.type());
  const auto k =
    *distance >= w ? w - 1 : numeric_cast_v<std::size_t>(*distance);
  if(node.id() == ID_shl)
    return concatenation_exprt(
      extractbits_exprt(x, 0, unsignedbv_typet(w - k)),
      from_integer(0, unsignedbv_typet(k)),
      x.type());
  const typet slice = node.id() == ID_ashr ? typet(signedbv_typet(w - k))
                                           : typet(unsignedbv_typet(w - k));
  return typecast_exprt(extractbits_exprt(x, k, slice), x.type());
}

// Fixed-width modular arithmetic. Limit adder growth for dense constants.
std::optional<exprt> scale(const exprt &x, const exprt &value)
{
  auto n = numeric_cast<mp_integer>(value);
  if(!n || *n < 0)
    return {};
  std::optional<exprt> sum;
  unsigned terms = 0;
  for(unsigned bit = 0; *n > 0; ++bit, *n /= 2)
    if(*n % 2 != 0)
    {
      if(++terms > 3)
        return {};
      exprt part = x;
      if(bit)
        part = shl_exprt(x, from_integer(bit, unsignedbv_typet(32)));
      sum = sum ? exprt(plus_exprt(*sum, part)) : part;
    }
  return sum;
}
} // namespace

void discover_products(
  const designt &design,
  const target_filtert &selected,
  const contract_checkert &checker,
  branch_statst &stats,
  std::vector<obligationt> &checks,
  std::vector<proposalt> &proposals)
{
  if(!stats.domain_limit)
    return;
  std::vector<sitet> sites;
  auto visit = [&](const symbol_exprt &v, const exprt &rhs)
  {
    if(
      !selected(v.identifier()) || design.ns.lookup(v).is_input ||
      (rhs.type().id() != ID_unsignedbv && rhs.type().id() != ID_signedbv))
      return;
    std::vector<std::size_t> path;
    auto scan = [&](auto &self, const exprt &e, bool index) -> void
    {
      if(variable_shift(e, design.ns))
      {
        sites.push_back(
          {v.identifier(),
           rhs,
           path,
           to_bitvector_type(e.type()).get_width(),
           true});
        ++stats.shift_sites;
      }
      if(
        !index && e.id() == ID_mult && e.type().id() == ID_unsignedbv &&
        e.operands().size() == 2 && e.operands()[0].type() == e.type() &&
        e.operands()[1].type() == e.type() &&
        !simplify_expr(e.operands()[0], design.ns).is_constant() &&
        !simplify_expr(e.operands()[1], design.ns).is_constant())
      {
        sites.push_back(
          {v.identifier(),
           rhs,
           path,
           to_bitvector_type(e.type()).get_width(),
           false});
        ++stats.multipliers;
      }
      for(std::size_t i = 0; i < e.operands().size(); ++i)
      {
        path.push_back(i);
        self(
          self,
          e.operands()[i],
          index || (i == 1 && (e.id() == ID_index || e.id() == ID_extractbit ||
                               e.id() == ID_extractbits || e.id() == ID_shl ||
                               e.id() == ID_lshr || e.id() == ID_ashr)));
        path.pop_back();
      }
    };
    scan(scan, rhs, false);
  };
  for(const auto &eq : design.wire_equations())
    visit(to_symbol_expr(eq.lhs()), eq.rhs());
  for(const auto &state : design.system.state_variables())
    if(const auto *rhs = design.update(state))
      visit(state, *rhs);

  std::stable_sort(
    sites.begin(),
    sites.end(),
    [](const auto &a, const auto &b) { return a.width > b.width; });
  std::map<exprt, domaint> database, shifts;
  std::set<std::pair<irep_idt, exprt>> seen[2];
  for(const auto &site : sites)
    for(unsigned side : {1u, 0u})
    {
      if(site.shift && side == 0)
        continue;
      auto &cache = site.shift ? shifts : database;
      auto &attempts = site.shift ? stats.shift_domains : stats.domains;
      auto &complete = site.shift ? stats.shift_complete : stats.complete;
      auto rhs = site.rhs;
      auto *node = &rhs;
      for(auto i : site.path)
        node = &node->operands()[i];
      const auto &operand = node->operands()[side];
      if(operand.is_constant())
        continue;
      auto it = cache.find(operand);
      if(it == cache.end())
      {
        if(attempts >= stats.domain_limit)
          continue;
        ++attempts;
        it = cache.emplace(operand, infer(operand, design.ns, checker, checks))
               .first;
        if(!it->second.proof.empty())
          ++complete;
      }
      else if(!site.shift)
        ++stats.reused;
      const auto &domain = it->second;
      if(domain.proof.empty() || !seen[side].emplace(site.id, *node).second)
        continue;
      exprt replacement =
        site.shift ? node->operands()[0] : exprt(from_integer(0, node->type()));
      bool success = true;
      for(std::size_t i = 1; i < domain.values.size(); ++i)
      {
        auto term = site.shift
                      ? fixed_shift(*node, domain.values[i])
                      : scale(node->operands()[1 - side], domain.values[i]);
        if(!term)
        {
          success = false;
          break;
        }
        replacement =
          if_exprt(equal_exprt(operand, domain.values[i]), *term, replacement);
      }
      if(!success)
        continue;
      // Rewrite repeated occurrences together in this definition.
      const auto old = *node;
      auto rewrite = [&](auto &self, exprt &e) -> void
      {
        if(e == old)
          e = replacement;
        else
          for(auto &op : e.operands())
            self(self, op);
      };
      rewrite(rewrite, rhs);
      const auto width = to_bitvector_type(rhs.type()).get_width();
      proposals.push_back(
        {site.shift ? "finite-shift" : "finite-product",
         site.id,
         width,
         width,
         site.rhs,
         rhs,
         equal_exprt(site.rhs, rhs),
         false,
         {domain.proof}});
    }
}
} // namespace vro
