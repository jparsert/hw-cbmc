/*******************************************************************\

Module: VRO viability of safety predicates under full input control

\*******************************************************************/

#include "context.h"

#include <util/arith_tools.h>
#include <util/bitvector_types.h>
#include <util/find_symbols.h>
#include <util/expr_iterator.h>

namespace vro
{
viabilityt viability(
  const transition_systemt &system,
  const exprt &claim,
  std::size_t depth,
  const ebmc_solver_factoryt &factory,
  message_handlert &ui)
{
  validate_predicate(system, claim);
  if(!feasible_prefix(system, claim, factory, ui))
    return viabilityt::INCONSISTENT;

  // The environment controls only primary inputs. A satisfiable path
  // may depend on favourable internal choices, not a winning strategy.
  for(auto it = system.trans_expr.depth_begin();
      it != system.trans_expr.depth_end();
      ++it)
    if(it->id() == ID_nondet_symbol)
      return viabilityt::INTERNAL_CHOICES;

  auto dependencies = find_symbol_identifiers(claim);
  for(const auto &input : system.inputs())
    dependencies.erase(input.identifier());
  // A satisfying input valuation can be repeated at every sample.
  if(dependencies.empty())
    return viabilityt::REALIZABLE;
  if(!feasible_prefix(system, claim, factory, ui, depth + 1))
    return viabilityt::UNREALIZABLE;

  // Exhaust small systems. For N possible states a safe prefix of N+1
  // samples repeats a state. With all inputs controllable the intervening
  // input sequence can be repeated forever. Check every legal initial
  // state, since the environment does not choose the initial state.
  const auto states = system.state_variables();
  constexpr unsigned max_bits = 6;
  std::size_t bits = 0;
  for(const auto &state : states)
  {
    const auto &type = state.type();
    if(type.id() == ID_bool)
      ++bits;
    else if(type.id() == ID_unsignedbv || type.id() == ID_signedbv)
      bits += to_bitvector_type(type).get_width();
    else
      return viabilityt::UNKNOWN;
    if(bits > max_bits)
      return viabilityt::UNKNOWN;
  }

  const unsigned count = 1u << bits;
  for(unsigned i = 0; i < count; ++i)
  {
    unsigned code = i;
    exprt::operandst assignment;
    for(const auto &state : states)
    {
      const auto &type = state.type();
      const auto width =
        type.id() == ID_bool ? 1 : to_bitvector_type(type).get_width();
      const auto value = code & ((1u << width) - 1);
      assignment.push_back(equal_exprt(state, from_integer(value, type)));
      code >>= width;
    }
    const auto initial = conjunction(assignment);
    if(
      feasible_prefix(system, true_exprt(), factory, ui, 1, initial) &&
      !feasible_prefix(system, claim, factory, ui, count + 1, initial))
      return viabilityt::UNREALIZABLE;
  }
  return viabilityt::REALIZABLE;
}
} // namespace vro
