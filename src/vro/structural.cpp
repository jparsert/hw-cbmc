/*******************************************************************\

Module: VRO structural edits

\*******************************************************************/

#include "structural.h"

#include <util/arith_tools.h>
#include <util/bitvector_types.h>
#include <util/replace_expr.h>

#include <ebmc/ebmc_error.h>
#include <trans-word-level/next_symbol.h>

#include "variant.h"

namespace vro
{
template <class E>
static void locate(E &expr, const irep_idt &id, E *&result)
{
  if(expr.id() == ID_and)
    for(auto &op : expr.operands())
      locate(op, id, result);
  if(
    expr.id() == ID_equal && to_equal_expr(expr).lhs().get(ID_identifier) == id)
  {
    if(result)
      throw ebmc_errort() << "Multiple equations for " << id;
    result = &expr;
  }
}

bool constant_initialiser(const transition_systemt &system, const irep_idt &id)
{
  const exprt *init = nullptr;
  locate(system.trans_expr.init(), id, init);
  return init && to_equal_expr(*init).rhs().id() == ID_constant;
}

void resize_definition(
  transition_systemt &system,
  const irep_idt &id,
  const exprt &rhs)
{
  auto &table = system.symbol_table;
  const auto original = table.lookup_ref(id);
  const auto wide = original.symbol_expr();
  if(
    original.is_input || original.type.id() != rhs.type().id() ||
    (rhs.type().id() != ID_unsignedbv && rhs.type().id() != ID_signedbv) ||
    to_bitvector_type(rhs.type()).get_width() >=
      to_bitvector_type(original.type).get_width())
    throw ebmc_errort() << "Expected a narrower, equally signed definition for "
                        << id;

  symbolt storage{"vro::narrow::" + id2string(id), rhs.type(), original.mode};
  storage.base_name = storage.pretty_name = storage.name;
  storage.module = original.module;
  storage.is_state_var = original.is_state_var;
  storage.location = original.location;
  const auto narrow = storage.symbol_expr();
  const typecast_exprt extend(narrow, wide.type());
  auto relation = system.trans_expr;
  exprt *equation = nullptr;
  locate(
    original.is_state_var ? relation.trans() : relation.invar(), id, equation);
  if(!equation)
    throw ebmc_errort() << "Missing definition for " << id;
  if(original.is_state_var)
  {
    exprt *init = nullptr;
    locate(relation.init(), id, init);
    if(!init || to_equal_expr(*init).rhs().id() != ID_constant)
      throw ebmc_errort() << "Expected constant initialisation for " << id;
    const auto value =
      numeric_cast_v<mp_integer>(to_constant_expr(to_equal_expr(*init).rhs()));
    auto constant = from_integer(value, rhs.type());
    if(numeric_cast_v<mp_integer>(constant) != value)
      throw ebmc_errort() << "Initial value does not fit " << id;
    *init = equal_exprt(narrow, constant);
    equal_exprt update(next_symbol_exprt(narrow), rhs);
    const auto &event = equation->find("#verilog_event_control");
    if(event.is_not_nil())
      update.set("#verilog_event_control", event);
    const auto &origin = equation->get("#vro_state_origin");
    update.set("#vro_state_origin", origin.empty() ? id : origin);
    *equation = std::move(update);
  }
  else
    *equation = equal_exprt(narrow, rhs);

  if(table.add(storage))
    throw ebmc_errort() << "Duplicate narrow signal " << storage.name;
  table.get_writeable_ref(id).is_state_var = false;
  relation.invar() = and_exprt(relation.invar(), equal_exprt(wide, extend));
  set_relation(system, std::move(relation));
}

// Defer removal until all edits have been applied. A later proposal can
// reference the original wire even if its producer has already changed.
void inline_wire(transition_systemt &system, const irep_idt &id)
{
  auto &table = system.symbol_table;
  const auto symbol = table.lookup_ref(id);
  if(symbol.is_input || symbol.is_output || symbol.is_state_var)
    throw ebmc_errort() << "Cannot remove port or state " << id;
  auto relation = system.trans_expr;
  exprt *equation = nullptr;
  locate(relation.invar(), id, equation);
  if(!equation)
    throw ebmc_errort() << "Missing wire " << id;
  const auto rhs = to_equal_expr(*equation).rhs();
  *equation = true_exprt();
  const auto wire = symbol.symbol_expr();
  replace_expr(wire, rhs, relation);
  for(const auto &entry : table.symbols)
    if(entry.second.is_property && entry.second.module == symbol.module)
      replace_expr(wire, rhs, table.get_writeable_ref(entry.first).value);
  table.remove(id);
  set_relation(system, std::move(relation));
}
} // namespace vro
