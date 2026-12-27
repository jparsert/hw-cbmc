/*******************************************************************\

Module: VRO conditional arithmetic operand specialisation

\*******************************************************************/

#include "operand_specialization.h"

#include <util/arith_tools.h>
#include <util/bitvector_types.h>

namespace vro
{
static exprt extend_path(const exprt &path, const exprt &guard)
{
  return path.is_true() ? guard : and_exprt(path, guard);
}

// Share the accumulator in a conditional add/subtract. Negating the
// constant at the width of the operation preserves wraparound, including
// the extra overflow bit when the operand was widened by the frontend.
static std::optional<exprt> share_adder(
  const if_exprt &choice,
  const exprt &path,
  const operand_queryt &query)
{
  const auto &type = choice.type();
  if(type.id() != ID_unsignedbv && type.id() != ID_signedbv)
    return {};
  const bool subtract_first = choice.true_case().id() == ID_minus;
  const auto &sub = subtract_first ? choice.true_case() : choice.false_case();
  const auto &add = subtract_first ? choice.false_case() : choice.true_case();
  if(
    sub.id() != ID_minus || add.id() != ID_plus || add.operands().size() != 2 ||
    sub.type() != type || add.type() != type)
    return {};

  const auto &base = to_minus_expr(sub).lhs();
  const auto &delta = to_minus_expr(sub).rhs();
  const auto &terms = add.operands();
  if(
    base.type() != type || delta.type() != type ||
    (terms[0] != base && terms[1] != base))
    return {};
  const auto &increment = terms[0] == base ? terms[1] : terms[0];
  if(increment.type() != type)
    return {};

  // A direct input or a lossless, same-signedness extension of one.
  const auto &source =
    delta.id() == ID_typecast ? to_typecast_expr(delta).op() : delta;
  if(
    source.id() != ID_symbol || source.type().id() != type.id() ||
    to_bitvector_type(source.type()).get_width() >
      to_bitvector_type(type).get_width())
    return {};
  const auto guard = subtract_first ? choice.cond() : not_exprt(choice.cond());
  const auto value = query(extend_path(path, guard), to_symbol_expr(source));
  if(!value)
    return {};
  exprt negative;
  if(const auto *constant = std::get_if<constant_exprt>(&*value))
    negative = from_integer(-numeric_cast_v<mp_integer>(*constant), type);
  else
  {
    const auto &narrow = std::get<typet>(*value);
    const auto width = to_bitvector_type(narrow).get_width();
    if(width + 1 >= to_bitvector_type(type).get_width())
      return {};
    // The negative of a k-bit unsigned value or the most negative
    // signed value can require k+1 signed bits. Extend before negation.
    const signedbv_typet step_type(width + 1);
    const auto magnitude =
      typecast_exprt(typecast_exprt(source, narrow), step_type);
    negative =
      typecast_exprt(minus_exprt(from_integer(0, step_type), magnitude), type);
  }
  const auto step = subtract_first
                      ? if_exprt(choice.cond(), negative, increment)
                      : if_exprt(choice.cond(), increment, negative);
  return plus_exprt(base, step, type);
}

static exprt
specialize(const exprt &expr, const exprt &path, const operand_queryt &query)
{
  if(expr.id() != ID_if)
    return expr;
  const auto &choice = to_if_expr(expr);
  if(auto shared = share_adder(choice, path, query))
    return *shared;
  auto result = choice;
  result.true_case() =
    specialize(choice.true_case(), extend_path(path, choice.cond()), query);
  result.false_case() = specialize(
    choice.false_case(), extend_path(path, not_exprt(choice.cond())), query);
  return result;
}

exprt specialize_operands(const exprt &expr, const operand_queryt &query)
{
  return specialize(expr, true_exprt(), query);
}
} // namespace vro
