/*******************************************************************\

Module: Typed VRO expression edits

\*******************************************************************/

#include "transformation.h"

#include <ebmc/ebmc_error.h>

#include "variant.h"

#include <type_traits>

namespace vro
{
template <typename Expression>
static void locate(Expression &expr, const irep_idt &target, Expression *&found)
{
  if(expr.id() == ID_and)
  {
    for(auto &op : expr.operands())
      locate(op, target, found);
  }
  else if(expr.id() == ID_equal)
  {
    auto &eq = to_equal_expr(expr);
    if(
      (eq.lhs().id() == ID_symbol || eq.lhs().id() == ID_next_symbol) &&
      eq.lhs().get(ID_identifier) == target)
    {
      if(found)
        throw ebmc_errort() << "Multiple definitions of " << target;
      found = &eq.rhs();
    }
  }
}

template <typename Relation>
static auto &find_rhs(Relation &relation, const irep_idt &target)
{
  using expressiont = std::remove_reference_t<decltype(relation.invar())>;
  expressiont *found = nullptr;
  locate(relation.invar(), target, found);
  locate(relation.trans(), target, found);
  if(!found)
    throw ebmc_errort() << "No wire or state update for " << target;
  return *found;
}

const exprt &
definition(const transition_systemt &system, const irep_idt &target)
{
  return find_rhs(system.trans_expr, target);
}

transition_systemt
apply_replacement(const transition_systemt &source, const replacementt &edit)
{
  auto relation = source.trans_expr;
  auto *site = &find_rhs(relation, edit.target);
  for(auto index : edit.path)
  {
    if(index >= site->operands().size())
      throw ebmc_errort() << "Invalid operand path for " << edit.target;
    site = &site->operands()[index];
  }
  if(*site != edit.expected)
    throw ebmc_errort() << "Stale edit for " << edit.target;
  if(site->type() != edit.replacement.type())
    throw ebmc_errort() << "Replacement type mismatch for " << edit.target;
  *site = edit.replacement;
  auto result = clone_design(source);
  set_relation(result, std::move(relation));
  return result;
}
} // namespace vro
