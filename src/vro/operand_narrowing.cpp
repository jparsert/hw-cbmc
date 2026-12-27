#include "operand_narrowing.h"

#include <util/bitvector_types.h>
#include <util/std_expr.h>

#include <algorithm>

namespace vro
{
namespace
{
typet integer_type(bool sign, std::size_t bits)
{
  return sign ? typet(signedbv_typet(bits)) : typet(unsignedbv_typet(bits));
}

bool literal(const exprt &value)
{
  if(value.is_constant())
    return true;
  if(value.id() == ID_symbol || value.id() == ID_nondet_symbol ||
     value.operands().empty())
    return false;
  return std::all_of(value.operands().begin(), value.operands().end(), literal);
}

struct operand_walkt
{
  const symbol_exprt &target;
  const exprt &rhs;
  const width_queryt &query;
  std::vector<operand_sitet> &sites;
  std::vector<proposalt> &edits;
  std::vector<std::size_t> path;

  void propose(const exprt &op, const exprt &guard)
  {
    const auto &type = op.type();
    if(
      (type.id() != ID_signedbv && type.id() != ID_unsignedbv) ||
      op.operands().size() != 2 || op.operands()[0].type() != type ||
      op.operands()[1].type() != type)
      return;
    const auto bits = to_bitvector_type(type).get_width();
    if(bits < 2)
      return;
    const bool sign = type.id() == ID_signedbv;
    const auto index = sites.size();
    auto &site = sites.emplace_back(
      operand_sitet{
        target.identifier(),
        op.id(),
        guard,
        path,
        bits,
        bits,
        bits,
        bits,
        sign});
    // Elaborated genvar and array-index expressions can still appear
    // as arithmetic trees. Constant folding already handles these.
    if(literal(op.operands()[0]) && literal(op.operands()[1]))
    {
      site.literal_only = true;
      return;
    }
    exprt::operandst conditions;
    auto bound = [&](std::size_t i)
    {
      const range_requestt request{
        target, op.operands()[i], guard, false, index, i ? "right" : "left"};
      const auto width = query(request);
      if(width)
        conditions.push_back(range_requirement(request, *width));
      return width.value_or(bits);
    };
    site.left = bound(0);
    site.right = bound(1);
    if(conditions.empty())
      return;

    // Full product or one carry/borrow bit. Cap at the source operation's
    // modular width. Unsigned subtraction can be negative, so a reduced
    // difference needs sign extension to recover its original residue.
    const auto full = op.id() == ID_mult ? site.left + site.right
                                         : std::max(site.left, site.right) + 1;
    site.intermediate = std::min(bits, full);
    // A literal shortened and then restored to its original width carries
    // exactly the same bits. Avoid building a product for this identity.
    if(
      site.intermediate == bits &&
      (site.left == bits || literal(op.operands()[0])) &&
      (site.right == bits || literal(op.operands()[1])))
    {
      site.literal_only = true;
      return;
    }
    const auto work =
      site.intermediate == bits
        ? type
        : integer_type(sign || op.id() == ID_minus, site.intermediate);
    auto reduced = op;
    reduced.type() = work;
    for(std::size_t i = 0; i < 2; ++i)
    {
      const auto width = i ? site.right : site.left;
      const auto &input = op.operands()[i];
      const auto small =
        width == bits ? input
                      : exprt(typecast_exprt(input, integer_type(sign, width)));
      reduced.operands()[i] = typecast_exprt::conditional_cast(small, work);
    }
    exprt updated = rhs;
    auto *node = &updated;
    for(const auto i : path)
      node = &node->operands()[i];
    *node = typecast_exprt::conditional_cast(reduced, type);
    edits.push_back(
      {"operand-narrowing",
       target.identifier(),
       bits,
       site.intermediate,
       rhs,
       updated,
       conjunction(conditions),
       false,
       {},
       index});
  }

  void visit(const exprt &expr, const exprt &guard)
  {
    if(expr.id() == ID_plus || expr.id() == ID_minus || expr.id() == ID_mult)
      propose(expr, guard);
    for(std::size_t i = 0; i < expr.operands().size(); ++i)
    {
      exprt active = guard;
      if(expr.id() == ID_if && i != 0)
      {
        const auto &cond = to_if_expr(expr).cond();
        active = i == 1 ? cond : exprt(not_exprt(cond));
        if(!guard.is_true())
          active = and_exprt(guard, active);
      }
      path.push_back(i);
      visit(expr.operands()[i], active);
      path.pop_back();
    }
  }
};
} // namespace

void discover_operand_narrowing(
  const symbol_exprt &target,
  const exprt &rhs,
  const width_queryt &query,
  std::vector<operand_sitet> &sites,
  std::vector<proposalt> &edits)
{
  operand_walkt{target, rhs, query, sites, edits, {}}.visit(rhs, true_exprt());
}
} // namespace vro
