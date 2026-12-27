/*******************************************************************\

Module: Owned VRO design variants

\*******************************************************************/

#ifndef CPROVER_VRO_VARIANT_H
#define CPROVER_VRO_VARIANT_H

#include <ebmc/transition_system.h>

namespace vro
{
/// Copy the symbols and rebind the root. Do not copy a transition_systemt
/// directly, as its main_symbol points into the source symbol table.
transition_systemt clone_design(const transition_systemt &);

/// Publish a modified relation to both EBMC representations of the root.
void set_relation(transition_systemt &, transt);
} // namespace vro

#endif
