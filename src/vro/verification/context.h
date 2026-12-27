/*******************************************************************\

Module: VRO context validation

\*******************************************************************/

#ifndef CPROVER_VRO_CONTEXT_H
#define CPROVER_VRO_CONTEXT_H

#include "equivalence.h"

namespace vro
{
/// Prove a conjecture on the unmodified model. It is never assumed.
ebmc_propertiest::propertyt validate_context(
  const transition_systemt &,
  const exprt &,
  std::size_t,
  const ebmc_solver_factoryt &,
  message_handlert &);

enum class viabilityt
{
  INCONSISTENT,
  REALIZABLE,
  UNREALIZABLE,
  INTERNAL_CHOICES,
  UNKNOWN
};

/// Under full state observation and control of the top-level inputs.
/// Check the condition independently of whether it is context-guaranteed.
viabilityt viability(
  const transition_systemt &,
  const exprt &,
  std::size_t,
  const ebmc_solver_factoryt &,
  message_handlert &);

bool feasible_prefix(
  const transition_systemt &,
  const exprt &,
  const ebmc_solver_factoryt &,
  message_handlert &,
  std::size_t frames = 1,
  const exprt &initial = true_exprt());
} // namespace vro
#endif
