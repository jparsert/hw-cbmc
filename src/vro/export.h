#ifndef CPROVER_VRO_EXPORT_H
#define CPROVER_VRO_EXPORT_H
#include "verification/equivalence.h"

namespace vro
{
void export_pair(
  const transition_systemt &,
  const transition_systemt &,
  const std::string &directory,
  const std::string &clock,
  const ebmc_solver_factoryt &,
  message_handlert &);
}
#endif
