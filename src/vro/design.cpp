/*******************************************************************\

Module: Word-level state updates for VRO analysis

\*******************************************************************/

#include "design.h"

#include <ebmc/ebmc_error.h>

vro::designt::designt(const transition_systemt &system)
  : system(system), ns(system.symbol_table), functions(ns)
{
  index_equations(system.trans_expr.invar());
  if(system.trans_expr.trans().is_true())
    return;
  try
  {
    functions.read_trans(system.trans_expr);
  }
  catch(const std::string &reason)
  {
    throw ebmc_errort() << "Cannot index state updates: " << reason;
  }
}

const exprt *vro::designt::update(const symbol_exprt &state) const
{
  const auto &map = functions.next_state_functions;
  const auto it = map.find(state.identifier());
  return it == map.end() ? nullptr : &it->second;
}

void vro::designt::index_equations(const exprt &expr)
{
  if(expr.id() == ID_and)
  {
    for(const auto &operand : expr.operands())
      index_equations(operand);
  }
  else if(expr.id() == ID_equal)
  {
    const auto &eq = to_equal_expr(expr);
    if(
      eq.lhs().id() == ID_symbol &&
      !ns.lookup(to_symbol_expr(eq.lhs())).is_state_var)
      wires.push_back(eq);
  }
}
