// Joint controller and datapath search over the original parent transition system.
#include <util/arith_tools.h>
#include <util/bitvector_expr.h>
#include <util/find_symbols.h>

#include <verilog/expr2verilog.h>

#include "optimization.h"

#include <algorithm>
#include <map>
#include <set>

namespace vro
{
namespace
{
struct sitet
{
  irep_idt id;
  exprt rhs, guard, op;
  unsigned arm;
};

exprt select_value(const exprt &c, const exprt &a, const exprt &b)
{
  if(c.is_true() || a == b)
    return a;
  if(c.is_false())
    return b;
  return if_exprt(c, a, b);
}

exprt twice(const exprt &v)
{
  return shl_exprt(v, from_integer(1, unsignedbv_typet(32)));
}

std::vector<exprt> controllers(const exprt &g, const exprt &h)
{
  std::vector<exprt> result;
  auto add = [&](const exprt &e)
  {
    if(std::find(result.begin(), result.end(), e) == result.end())
      result.push_back(e);
  };
  add(true_exprt());
  add(false_exprt());
  add(g);
  add(not_exprt(h));
  add(h);
  add(not_exprt(g));
  for(const auto &guard : {g, h})
    for(const auto &e : guard.operands())
      if(e.type().id() == ID_bool && result.size() < 12)
      {
        add(e);
        add(not_exprt(e));
      }
  const auto atoms = result;
  for(std::size_t i = 2; i < atoms.size(); ++i)
    for(std::size_t j = 2; j < i; ++j)
    {
      add(and_exprt(atoms[i], atoms[j]));
      add(or_exprt(atoms[i], atoms[j]));
    }
  return result;
}

// Pack the six mode conditions and every controller into ONE model query.
// Two separate solver calls could give different violating traces.
std::optional<std::vector<bool>> sample(
  const contract_checkert &checker,
  const exprt &claim,
  std::size_t frame,
  const std::vector<exprt> &tests)
{
  exprt::operandst bits;
  for(auto it = tests.rbegin(); it != tests.rend(); ++it)
    bits.push_back(typecast_exprt(*it, unsignedbv_typet(1)));
  const auto value = checker.sample_outside(
    concatenation_exprt(bits, unsignedbv_typet(bits.size())), claim, frame);
  if(!value)
    return {};
  auto n = numeric_cast<mp_integer>(*value);
  if(!n)
    return {};
  std::vector<bool> row;
  for(std::size_t i = 0; i < bits.size(); ++i)
  {
    row.push_back(*n % 2 != 0);
    *n /= 2;
  }
  return row;
}

void search_pair(
  const designt &design,
  const sitet &x,
  const sitet &y,
  const contract_checkert &checker,
  std::vector<obligationt> &checks,
  branch_statst &stats,
  unsigned limit,
  std::vector<proposalt> &out)
{
  ++stats.pairs;
  const auto &p = x.op;
  const auto &q = y.op;
  const auto width = to_bitvector_type(p.type()).get_width();
  const auto controls = controllers(x.guard, y.guard);
  std::vector<exprt> tests;
  const std::string names[] = {"direct", "double-second", "double-first"};
  for(unsigned a = 0; a < 3; ++a)
  {
    // When computing p, only the guarded q arm needs reconstruction.
    tests.push_back(
      or_exprt(not_exprt(y.guard), equal_exprt(q, a == 1 ? twice(p) : p)));
    tests.push_back(
      or_exprt(not_exprt(x.guard), equal_exprt(p, a == 2 ? twice(q) : q)));
  }
  const auto offset = tests.size();
  tests.insert(tests.end(), controls.begin(), controls.end());
  std::vector<std::vector<bool>> rows;
  for(unsigned a = 0; a < 3; ++a)
    for(std::size_t i = 0; i < controls.size(); ++i)
    {
      const auto m = 2 * a;
      if(
        std::any_of(
          rows.begin(),
          rows.end(),
          [&](const auto &r) { return !r[m] && !r[m + 1]; }))
      {
        ++stats.impossible;
        break;
      }
      if(
        std::any_of(
          rows.begin(),
          rows.end(),
          [&](const auto &r) { return !r[m + (r[offset + i] ? 0 : 1)]; }))
      {
        ++stats.pruned;
        continue;
      }
      if(stats.guesses >= limit)
        return;
      ++stats.guesses;
      const auto &c = controls[i];
      const auto claim = select_value(c, tests[m], tests[m + 1]);
      checks.push_back(checker.prove_candidate(
        {"share-guard", expr2verilog(claim, design.ns), claim}));
      const auto &check = checks.back();
      if(check.status != "PROVED")
      {
        if(check.status == "REFUTED" && check.failing_frame)
          if(auto row = sample(checker, claim, *check.failing_frame, tests))
          {
            rows.push_back(std::move(*row));
            ++stats.samples;
          }
        continue;
      }

      auto unit = p;
      for(unsigned j = 0; j < 2; ++j)
        unit.operands()[j] = select_value(c, p.operands()[j], q.operands()[j]);
      const symbol_exprt wire("vro::shared::" + id2string(x.id), p.type());
      auto left = x.rhs;
      auto right = y.rhs;
      left.operands()[x.arm] =
        a == 2 ? select_value(c, wire, twice(wire)) : exprt(wire);
      right.operands()[y.arm] =
        a == 1 ? select_value(c, twice(wire), wire) : exprt(wire);
      proposalt edit{
        "relational-share",
        x.id,
        width,
        width,
        x.rhs,
        left,
        claim,
        false,
        {names[a]}};
      edit.sharing =
        sharingt{y.id, wire.identifier(), y.rhs, right, unit, c, names[a]};
      out.push_back(std::move(edit));
      if(a == 0)
        return;
      break;
    }
}
} // namespace

std::vector<proposalt> discover_sharing(
  const designt &design,
  const target_filtert &selected,
  const contract_checkert &checker,
  std::vector<obligationt> &checks,
  branch_statst &stats,
  unsigned limit)
{
  std::vector<sitet> sites;
  std::map<irep_idt, const exprt *> drivers;
  for(const auto &eq : design.wire_equations())
  {
    const auto id = to_symbol_expr(eq.lhs()).identifier();
    drivers[id] = &eq.rhs();
    if(!selected(id) || eq.rhs().id() != ID_if)
      continue;
    const auto &mux = to_if_expr(eq.rhs());
    for(unsigned arm : {1u, 2u})
    {
      const auto &op = mux.operands()[arm];
      if(
        (op.id() == ID_mult || op.id() == ID_plus || op.id() == ID_minus) &&
        op.operands().size() == 2 && op.type().id() == ID_unsignedbv)
        sites.push_back(
          {id,
           mux,
           arm == 1 ? mux.cond() : exprt(not_exprt(mux.cond())),
           op,
           arm});
    }
  }
  // An input mux must never introduce a combinational feedback path.
  auto depends = [&](const sitet &s, const irep_idt &target)
  {
    std::set<irep_idt> seen;
    auto visit = [&](auto &self, const exprt &e) -> bool
    {
      for(const auto &id : find_symbol_identifiers(e))
      {
        if(id == target)
          return true;
        auto it = drivers.find(id);
        if(
          it != drivers.end() && seen.insert(id).second &&
          self(self, *it->second))
          return true;
      }
      return false;
    };
    return visit(visit, s.rhs);
  };
  std::stable_sort(
    sites.begin(),
    sites.end(),
    [](const sitet &a, const sitet &b)
    {
      return to_bitvector_type(a.op.type()).get_width() >
             to_bitvector_type(b.op.type()).get_width();
    });
  std::vector<proposalt> out;
  for(const auto &x : sites)
    for(const auto &y : sites)
    {
      if(stats.guesses >= limit || stats.pairs >= 8)
        return out;
      if(
        id2string(x.id) >= id2string(y.id) || x.op.id() != y.op.id() ||
        x.op.type() != y.op.type() || x.op == y.op ||
        x.op.operands()[0].type() != y.op.operands()[0].type() ||
        x.op.operands()[1].type() != y.op.operands()[1].type() ||
        depends(x, y.id) || depends(y, x.id))
        continue;
      search_pair(design, x, y, checker, checks, stats, limit, out);
    }
  return out;
}
} // namespace vro
