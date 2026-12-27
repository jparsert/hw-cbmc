#include <util/bitvector_types.h>
#include <util/expr_iterator.h>
#include <util/replace_symbol.h>
#include <util/std_expr.h>

#include <verilog/expr2verilog.h>

#include "contracts.h"

namespace vro
{
static std::optional<typet> search_width(
  const symbol_exprt &x,
  const std::string &name,
  const std::function<std::string(const exprt &, const std::string &)> &test)
{
  std::optional<typet> best;
  const bool sign = x.type().id() == ID_signedbv;
  const auto width = to_bitvector_type(x.type()).get_width();
  // Search for the smallest lossless representation. A reachable
  // counterexample rules out all tighter widths. Unknown rules out none.
  std::size_t lo = 1, hi = width;
  while(lo < hi)
  {
    const auto k = lo + (hi - lo) / 2;
    typet narrow = sign ? typet(signedbv_typet(k)) : typet(unsignedbv_typet(k));
    const auto restored = typecast_exprt(typecast_exprt(x, narrow), x.type());
    // Sized shifts express truncation and extension without assuming
    // any particular declared index range on a packed input.
    const auto amount = std::to_string(width - k);
    const auto label = "((" + name + " << " + amount + ") " +
                       (sign ? ">>>" : ">>") + " " + amount + ") == " + name;
    const auto status = test(equal_exprt(x, restored), label);
    if(status == "PROVED")
    {
      best = narrow;
      hi = k;
    }
    else if(status == "REFUTED")
      lo = k + 1;
    else
      break;
  }
  return best;
}

// One reachable activation determines the only possible constant. A
// counterexample to its universal obligation rules out every constant.
std::optional<operand_factt> contract_checkert::infer_operand(
  const exprt &guard,
  const symbol_exprt &operand,
  std::vector<obligationt> &checks) const
{
  replace_symbolt local;
  for(const auto &port : component.ports)
    if(port.direction == ID_input)
      local.insert(port.signal, symbol_exprt(port.name, port.signal.type()));
  if(!local.replaces_symbol(operand.identifier()))
    return {};
  for(auto it = guard.depth_begin(); it != guard.depth_end(); ++it)
    if(
      it->id() == ID_nondet_symbol ||
      (it->id() == ID_symbol &&
       !local.replaces_symbol(to_symbol_expr(*it).identifier())))
      return {};
  const auto describe = [&](exprt expr)
  {
    local(expr);
    return expr2verilog(expr, namespacet(system.symbol_table));
  };

  // Only the base-case witness is a reachable path. An induction-step
  // counterexample cannot supply a value, nor can a vacuous implication.
  std::optional<trans_tracet> witness;
  const auto inactive = not_exprt(guard);
  auto activation = check({"inactive", describe(inactive), inactive}, &witness);
  const auto frame =
    witness ? witness->get_min_failing_timeframe() : std::nullopt;
  if(activation.status != "REFUTED" || !frame)
  {
    checks.push_back(std::move(activation));
    return {};
  }
  for(const auto &assignment : witness->states[*frame].assignments)
  {
    if(
      assignment.lhs != operand || !assignment.rhs.is_constant() ||
      assignment.rhs.type() != operand.type())
      continue;
    const auto &value = to_constant_expr(assignment.rhs);
    const auto predicate = or_exprt(inactive, equal_exprt(operand, value));
    auto result =
      check({"conditional-constant", describe(predicate), predicate});
    result.activation_frame = frame;
    checks.push_back(std::move(result));
    if(checks.back().status == "PROVED")
      return value;
    if(checks.back().status != "REFUTED")
      return {};

    // A second reachable value rules out constant specialisation. Ask
    // instead how many bits are needed on this same active path.
    auto width = search_width(
      operand,
      describe(operand),
      [&](const exprt &fits, const std::string &label)
      {
        auto bound = check(
          {"conditional-bound",
           describe(inactive) + " || " + label,
           or_exprt(inactive, fits)});
        bound.activation_frame = frame;
        checks.push_back(std::move(bound));
        return checks.back().status;
      });
    if(width)
      return *width;
    return {};
  }
  return {};
}

std::vector<obligationt> contract_checkert::discover() const
{
  std::vector<obligationt> checks;
  std::vector<port_bindingt> flags;
  for(const auto &port : component.ports)
  {
    if(port.direction != ID_input)
      continue;
    const auto &name = id2string(port.name);
    const auto &x = port.signal;
    if(x.type().id() == ID_bool)
    {
      flags.push_back(port);
      checks.push_back(check({"constant", name, x}));
      checks.push_back(check({"constant", "!" + name, not_exprt(x)}));
      continue;
    }
    if(x.type().id() == ID_signedbv || x.type().id() == ID_unsignedbv)
      search_width(
        x,
        name,
        [&](const exprt &fits, const std::string &label)
        {
          checks.push_back(check({"bound", label, fits}));
          return checks.back().status;
        });
  }
  for(std::size_t i = 0; i < flags.size(); ++i)
    for(std::size_t j = 0; j < i; ++j)
    {
      const auto &a = flags[j], &b = flags[i];
      const auto &x = id2string(a.name), &y = id2string(b.name);
      checks.push_back(check(
        {"mutex",
         "!(" + x + " && " + y + ")",
         not_exprt(and_exprt(a.signal, b.signal))}));
      checks.push_back(check(
        {"implication",
         "!" + x + " || " + y,
         implies_exprt(a.signal, b.signal)}));
      checks.push_back(check(
        {"implication",
         "!" + y + " || " + x,
         implies_exprt(b.signal, a.signal)}));
    }
  return checks;
}
} // namespace vro
