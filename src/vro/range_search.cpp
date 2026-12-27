#include "range_search.h"

#include <util/arith_tools.h>
#include <util/bitvector_types.h>
#include <util/replace_symbol.h>
#include <util/simplify_expr.h>

#include <verilog/expr2verilog.h>

#include "operand_narrowing.h"
#include "structural.h"

#include <set>
#include <sstream>

namespace vro
{
namespace
{
typet narrowed(const exprt &value, std::size_t width)
{
  return value.type().id() == ID_signedbv ? typet(signedbv_typet(width))
                                          : typet(unsignedbv_typet(width));
}

} // namespace

exprt range_requirement(const range_requestt &r, std::size_t width)
{
  const auto fits = [&](const exprt &v)
  {
    return equal_exprt(
      v, typecast_exprt(typecast_exprt(v, narrowed(v, width)), v.type()));
  };
  exprt claim = fits(r.value);
  if(r.storage)
    claim = and_exprt(claim, fits(r.target));
  if(!r.guard.is_true())
    claim = implies_exprt(r.guard, claim);
  return claim;
}

namespace
{
// Evaluate the original typed expression only at a failing base-case frame.
// Missing values cannot strengthen the lower bound.
std::size_t witness_width(
  const range_requestt &r,
  const trans_tracet::statet &state,
  const namespacet &ns)
{
  replace_symbolt values;
  for(const auto &a : state.assignments)
    if(
      a.lhs.id() == ID_symbol && a.rhs.is_constant() &&
      a.rhs.type() == a.lhs.type())
      values.insert(to_symbol_expr(a.lhs), a.rhs);
  auto bits = [&](exprt expr) -> std::size_t
  {
    values(expr);
    const auto value = numeric_cast<mp_integer>(simplify_expr(expr, ns));
    if(!value)
      return 0;
    const bool sign = expr.type().id() == ID_signedbv;
    mp_integer magnitude = *value < 0 ? -*value - 1 : *value;
    std::size_t width = sign ? 1 : 0;
    while(magnitude > 0)
    {
      magnitude /= 2;
      ++width;
    }
    return std::max<std::size_t>(1, width);
  };
  return std::max(bits(r.value), r.storage ? bits(r.target) : std::size_t(0));
}

struct evidencet
{
  range_requestt request;
  range_eventt event;
};

class searcht
{
public:
  const designt &design;
  const optimization_optionst &options;
  const ebmc_solver_factoryt &factory;
  message_handlert &ui;
  std::vector<range_eventt> &events;
  std::vector<operand_sitet> &sites;
  std::vector<evidencet> cache;
  std::vector<proposalt> edits;

  // Width zero asks whether the branch can ever be active.
  range_eventt query(const range_requestt &r, std::size_t width)
  {
    range_eventt e;
    e.target = r.target.identifier();
    e.operand_site = r.operand_site;
    e.side = r.side;
    e.guard = expr2verilog(r.guard, design.ns);
    e.expression = expr2verilog(r.value, design.ns);
    e.width = width;
    e.signed_value = r.value.type().id() == ID_signedbv;
    e.storage = r.storage;
    for(const auto &entry : cache)
    {
      const auto &key = entry.request;
      const auto &old = entry.event;
      if(key.guard != r.guard || bool(width) != bool(old.width))
        continue;
      if(
        width && (key.value != r.value || key.storage != r.storage ||
                  (r.storage && r.target != key.target)))
        continue;
      if(old.status == "PROVED" && old.width <= width)
        e.source = old.width == width ? "exact" : "weaker_bound";
      else if(old.status == "REFUTED" && (!width || width < old.required))
        e.source = "counterexample";
      else
        continue;
      e.status = old.status;
      e.required = old.required;
      e.frame = old.frame;
      events.push_back(e);
      return e;
    }
    e.source = "solver";
    const exprt claim =
      width ? range_requirement(r, width) : exprt(not_exprt(r.guard));
    std::ostringstream log;
    auto proof = options.induction.run(
      "range",
      log,
      [&](auto k)
      { return validate_context(design.system, claim, k, factory, ui); },
      &e.attempts);
    e.status = proof.is_proved() ? "PROVED"
               : proof.is_refuted() || proof.is_refuted_with_bound()
                 ? "REFUTED"
                 : "UNKNOWN";
    if(e.status == "REFUTED")
    {
      if(proof.witness_trace)
        e.frame = proof.witness_trace->get_min_failing_timeframe();
      if(width)
      {
        e.required = width + 1;
        if(e.frame)
          e.required = std::max(
            e.required,
            witness_width(r, proof.witness_trace->states[*e.frame], design.ns));
      }
      if(options.trace)
        show_witness(proof, design.system, ui);
    }
    if(options.range_search == "cached" && e.status != "UNKNOWN")
      cache.push_back({r, e});
    events.push_back(e);
    return e;
  }

  std::optional<std::size_t> find_width(const range_requestt &r)
  {
    const auto bits = to_bitvector_type(r.value.type()).get_width();
    if(options.width && *options.width >= bits)
      return {};
    if(!r.guard.is_true())
    {
      const auto active = query(r, 0);
      if(active.status != "REFUTED" || !active.frame)
        return {};
    }
    if(options.width)
    {
      if(query(r, *options.width).status == "PROVED")
        return *options.width;
      return {};
    }
    if(options.range_search == "direct")
    {
      // Same half-width/backoff schedule as the original optimiser.
      for(auto k = (bits + 1) / 2; k + 1 < bits; k += (bits - k + 1) / 2)
        if(query(r, k).status == "PROVED")
          return k;
      return {};
    }
    std::size_t lo = 1, hi = bits;
    std::set<std::size_t> unresolved;
    while(lo < hi)
    {
      auto k = lo + (hi - lo) / 2;
      if(unresolved.count(k))
      {
        // A refutation at the widest remaining width closes this
        // interval even if a tighter induction query was inconclusive.
        k = hi - 1;
        while(k > lo && unresolved.count(k))
          --k;
        if(unresolved.count(k))
          break;
      }
      const auto result = query(r, k);
      if(result.status == "PROVED")
        hi = k;
      else if(result.status == "REFUTED")
        lo = result.required;
      else
        unresolved.insert(k);
    }
    if(hi < bits)
      return hi;
    return {};
  }

  void visit(const symbol_exprt &signal, const exprt &rhs)
  {
    const auto &symbol = design.ns.lookup(signal);
    if(!symbol.is_input && options.arithmetic != "results")
      discover_operand_narrowing(
        signal,
        rhs,
        [&](const range_requestt &r) { return find_width(r); },
        sites,
        edits);
    if(options.arithmetic == "operands")
      return;
    if(
      symbol.is_input ||
      (rhs.type().id() != ID_signedbv && rhs.type().id() != ID_unsignedbv))
      return;
    const auto bits = to_bitvector_type(rhs.type()).get_width();
    if(bits < 3)
      return;
    const bool storage =
      symbol.is_state_var &&
      constant_initialiser(design.system, signal.identifier());
    auto propose = [&](
                     const exprt &value,
                     const exprt &guard,
                     const std::vector<std::size_t> &path)
    {
      const bool whole = path.empty();
      bool arithmetic = false;
      project_arithmetic(value, narrowed(value, 1), arithmetic);
      if(!arithmetic && !(whole && storage))
        return;
      const range_requestt r{signal, value, guard, whole && storage};
      const auto k = find_width(r);
      if(!k)
        return;
      const auto type = narrowed(value, *k);
      auto replacement = project_arithmetic(value, type, arithmetic);
      const bool resize = whole && (storage || !symbol.is_state_var);
      if(!resize)
      {
        exprt updated = rhs;
        exprt *site = &updated;
        for(auto index : path)
          site = &site->operands()[index];
        *site = typecast_exprt(replacement, value.type());
        replacement = std::move(updated);
      }
      edits.push_back(
        {whole ? "arithmetic-narrowing" : "conditional-narrowing",
         signal.identifier(),
         bits,
         *k,
         rhs,
         replacement,
         range_requirement(r, *k),
         resize});
    };
    propose(rhs, true_exprt(), {});
    // Preserve the full result on all other branches. Only descend through
    // typed muxes, where the path is an exact activation condition.
    std::vector<std::size_t> path;
    std::function<void(const exprt &, const exprt &)> branches =
      [&](const exprt &value, const exprt &guard)
    {
      if(value.id() != ID_if)
      {
        if(!path.empty() && value.type() == rhs.type())
          propose(value, guard, path);
        return;
      }
      for(std::size_t i : {1u, 2u})
      {
        exprt active = to_if_expr(value).cond();
        if(i == 2)
          active = not_exprt(active);
        path.push_back(i);
        branches(
          value.operands()[i],
          guard.is_true() ? active : exprt(and_exprt(guard, active)));
        path.pop_back();
      }
    };
    branches(rhs, true_exprt());
  }
};
} // namespace

std::vector<proposalt> search_ranges(
  const designt &design,
  const target_filtert &selected,
  const optimization_optionst &options,
  const ebmc_solver_factoryt &factory,
  message_handlert &ui,
  std::vector<range_eventt> &events,
  std::vector<operand_sitet> &sites)
{
  searcht search{design, options, factory, ui, events, sites, {}, {}};
  for(const auto &eq : design.wire_equations())
  {
    const auto &signal = to_symbol_expr(eq.lhs());
    if(selected(signal.identifier()))
      search.visit(signal, eq.rhs());
  }
  for(const auto &state : design.system.state_variables())
    if(selected(state.identifier()))
      if(const auto *update = design.update(state))
        search.visit(state, *update);
  std::stable_sort(
    search.edits.begin(),
    search.edits.end(),
    [](const auto &a, const auto &b)
    { return id2string(a.target) < id2string(b.target); });
  return std::move(search.edits);
}
} // namespace vro
