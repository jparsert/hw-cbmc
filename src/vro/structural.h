/*******************************************************************\

Module: VRO structural edits

\*******************************************************************/

#ifndef CPROVER_VRO_STRUCTURAL_H
#define CPROVER_VRO_STRUCTURAL_H

#include <ebmc/transition_system.h>

namespace vro
{
bool constant_initialiser(const transition_systemt &, const irep_idt &);

void inline_wire(transition_systemt &, const irep_idt &);

/// Introduce a private signal with the type of the new RHS. Keep the
/// original name as a widening adapter for state or interface signals.
void resize_definition(transition_systemt &, const irep_idt &, const exprt &);
} // namespace vro
#endif
