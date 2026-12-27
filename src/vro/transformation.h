/*******************************************************************\

Module: Typed VRO expression edits

\*******************************************************************/

#ifndef CPROVER_VRO_TRANSFORMATION_H
#define CPROVER_VRO_TRANSFORMATION_H

#include <ebmc/transition_system.h>

namespace vro
{
/// Operand indices are relative to the RHS of a single wire or state update.
/// The expected expression prevents a stale edit from matching by path alone.
struct replacementt
{
  irep_idt target;
  std::vector<std::size_t> path;
  exprt expected;
  exprt replacement;
};

/// Return an independent variant. An empty path replaces the whole RHS.
transition_systemt
apply_replacement(const transition_systemt &, const replacementt &);
const exprt &definition(const transition_systemt &, const irep_idt &);
} // namespace vro

#endif
