#include "bit_demand.h"

#include <util/arith_tools.h>
#include <util/bitvector_types.h>
#include <util/find_symbols.h>
#include <util/simplify_expr.h>
#include <util/std_expr.h>

#include <verilog/verilog_types.h>

#include "range_search.h"

#include <algorithm>
#include <limits>

namespace vro
{
static std::size_t width(const exprt &e)
{
  if(e.type().id() == ID_bool)
    return 1;
  if(e.type().id() == ID_signedbv || e.type().id() == ID_unsignedbv)
    return to_bitvector_type(e.type()).get_width();
  return std::numeric_limits<std::size_t>::max();
}

bool variable_shift(const exprt &e, const namespacet &ns)
{
  if(e.id() != ID_shl && e.id() != ID_lshr && e.id() != ID_ashr)
    return false;
  const auto &amount = e.operands().at(1);
  return (e.type().id() == ID_unsignedbv || e.type().id() == ID_signedbv) &&
         e.operands()[0].type() == e.type() &&
         amount.type().id() == ID_unsignedbv &&
         !simplify_expr(amount, ns).is_constant();
}

demandt bit_demand(const designt &d)
{
  demandt demand;
  std::map<irep_idt, const exprt *> drivers;
  std::vector<irep_idt> pending;
  for(const auto &eq : d.wire_equations())
    drivers[to_symbol_expr(eq.lhs()).identifier()] = &eq.rhs();
  auto require = [&](const irep_idt &id, std::size_t n)
  {
    auto it = drivers.find(id);
    if(it == drivers.end())
      return;
    n = std::min(n, width(*it->second));
    if(n > demand[id])
    {
      demand[id] = n;
      pending.push_back(id);
    }
  };
  auto walk = [&](auto &self, const exprt &e, std::size_t n) -> void
  {
    if(!n)
      return;
    if(e.id() == ID_symbol)
      require(to_symbol_expr(e).identifier(), n);
    for(std::size_t i = 0; i < e.operands().size(); ++i)
    {
      const auto &arg = e.operands()[i];
      auto need = width(arg);
      if(
        e.id() == ID_plus || e.id() == ID_minus || e.id() == ID_mult ||
        e.id() == ID_bitand || e.id() == ID_bitor || e.id() == ID_bitxor ||
        e.id() == ID_bitnot || e.id() == ID_zero_extend ||
        (e.id() == ID_if && i > 0) ||
        (e.id() == ID_typecast && e.type().id() != ID_bool &&
         width(e) != std::numeric_limits<std::size_t>::max()))
        need = std::min(need, n);
      if((e.id() == ID_extractbits || e.id() == ID_extractbit) && i == 0)
      {
        const auto start = numeric_cast<std::size_t>(e.operands()[1]);
        if(start && *start <= need && n <= need - *start)
          need = *start + n;
      }
      self(self, arg, need);
    }
  };
  for(const auto &port : to_module_type(d.system.main_symbol->type).ports())
    if(port.output())
      require(port.identifier(), std::numeric_limits<std::size_t>::max());
  for(const auto &state : d.system.state_variables())
    if(auto rhs = d.update(state))
      walk(walk, *rhs, width(*rhs));
  // Conservatively retain symbols used outside whole-wire assignments.
  auto extra = [&](auto &self, const exprt &e) -> void
  {
    if(e.id() == ID_and)
      for(const auto &op : e.operands())
        self(self, op);
    else if(e.id() != ID_equal || e.operands()[0].id() != ID_symbol)
      walk(walk, e, width(e));
  };
  extra(extra, d.system.trans_expr.invar());
  walk(walk, d.system.trans_expr.init(), 1);
  while(!pending.empty())
  {
    auto id = pending.back();
    pending.pop_back();
    walk(walk, *drivers.at(id), demand.at(id));
  }
  return demand;
}

void discover_demand(
  const designt &d,
  const target_filtert &selected,
  std::vector<proposalt> &out)
{
  auto demand = bit_demand(d);
  std::optional<observabilityt> boundary;
  for(const auto &eq : d.wire_equations())
  {
    const auto &v = to_symbol_expr(eq.lhs());
    const auto id = v.identifier();
    const auto n = demand[id];
    if(
      !n || !selected(id) || d.ns.lookup(v).is_input ||
      (v.type().id() != ID_unsignedbv && v.type().id() != ID_signedbv) ||
      n >= width(v))
      continue;
    auto type = v.type();
    to_bitvector_type(type).set_width(n);
    bool changed = false;
    auto projected = project_arithmetic(eq.rhs(), type, changed);
    if(!changed)
      continue;
    const typecast_exprt replacement(projected, v.type());
    if(!boundary)
      boundary.emplace(d);
    observationt info;
    auto claim = boundary->condition(id, replacement, info);
    if(claim)
      out.push_back(
        {"result-precision",
         id,
         width(v),
         n,
         eq.rhs(),
         replacement,
         *claim,
         false});
  }
}
} // namespace vro
