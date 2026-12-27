/*******************************************************************\

Module: Owned VRO design variants

\*******************************************************************/

#include "variant.h"

transition_systemt vro::clone_design(const transition_systemt &source)
{
  transition_systemt result;
  result.symbol_table = source.symbol_table;
  result.main_symbol =
    &result.symbol_table.lookup_ref(source.main_symbol->name);
  set_relation(result, source.trans_expr);
  return result;
}

void vro::set_relation(transition_systemt &system, transt relation)
{
  system.trans_expr = std::move(relation);
  auto &root = system.symbol_table.get_writeable_ref(system.main_symbol->name);
  root.value = system.trans_expr;
  system.main_symbol = &root;
}
