/*******************************************************************\

Module: Arithmetic datapath narrowing

\*******************************************************************/

#include "range_search.h"

#include <util/bitvector_types.h>

#include <algorithm>

#include "structural.h"

namespace vro
{
// Addition, subtraction and multiplication commute with projection onto
// the low k bits. Stop at other operations and preserve their semantics.
exprt project_arithmetic(const exprt &expr, const typet &type, bool &changed)
{
  if(
    expr.type().id() != type.id() ||
    to_bitvector_type(expr.type()).get_width() <=
      to_bitvector_type(type).get_width())
    return typecast_exprt::conditional_cast(expr, type);
  const bool arithmetic =
    expr.id() == ID_plus || expr.id() == ID_minus || expr.id() == ID_mult;
  if(!arithmetic && expr.id() != ID_if)
    return typecast_exprt(expr, type);
  exprt result = expr;
  result.type() = type;
  changed |= arithmetic;
  for(std::size_t i = arithmetic ? 0 : 1; i < expr.operands().size(); ++i)
    result.operands()[i] = project_arithmetic(expr.operands()[i], type, changed);
  return result;
}

std::vector<proposalt> arithmetic_narrowingt::discover(
  const designt &design,
  const target_filtert &selected,
  std::optional<unsigned> width,
  const range_findert &find_ranges) const
{
  if(find_ranges)
    return find_ranges(selected);
  std::vector<proposalt> proposals;
  auto visit = [&](const symbol_exprt &signal, const exprt &rhs)
  {
    auto id = signal.identifier();
    if(!selected(id))
      return;
    auto &symbol = design.ns.lookup(signal);
    if(
      symbol.is_input ||
      (rhs.type().id() != ID_unsignedbv && rhs.type().id() != ID_signedbv))
      return;
    const auto bits = to_bitvector_type(rhs.type()).get_width();
    if(bits < 3)
      return;
    const bool storage =
      symbol.is_state_var && constant_initialiser(design.system, id);
    // Try a half-width datapath first and back off if the context refutes it.
    for(std::size_t k = width ? *width : (bits + 1) / 2; k < bits;
        k += (bits - k + 1) / 2)
    {
      if(!width && k + 1 == bits)
        break;
      typet type = rhs.type().id() == ID_signedbv ? typet(signedbv_typet(k))
                                                  : typet(unsignedbv_typet(k));
      bool arithmetic = false;
      auto narrow = project_arithmetic(rhs, type, arithmetic);
      if(!arithmetic && !storage)
        break;
      auto restored = typecast_exprt(narrow, rhs.type());
      // The discarded bits must be redundant on the original reachable
      // executions. For storage this includes the initial observed value.
      const auto fits = [&](const exprt &value)
      {
        return equal_exprt(
          value, typecast_exprt(typecast_exprt(value, type), value.type()));
      };
      exprt condition = fits(rhs);
      if(storage)
        condition = and_exprt(condition, fits(signal));
      const bool resize = storage || !symbol.is_state_var;
      proposals.push_back(
        {"arithmetic-narrowing",
         id,
         bits,
         k,
         rhs,
         resize ? narrow : exprt(restored),
         condition,
         resize});
      if(width)
        break;
    }
  };
  for(const auto &eq : design.wire_equations())
    visit(to_symbol_expr(eq.lhs()), eq.rhs());
  for(const auto &state : design.system.state_variables())
    if(const auto *update = design.update(state))
      visit(state, *update);
  // Keep the greedy composition order stable across symbol table layouts.
  std::stable_sort(
    proposals.begin(),
    proposals.end(),
    [](const auto &a, const auto &b)
    { return id2string(a.target) < id2string(b.target); });
  return proposals;
}
} // namespace vro
