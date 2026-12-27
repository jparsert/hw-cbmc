/*******************************************************************\

Module: In-memory VRO equivalence checking

\*******************************************************************/

#ifndef CPROVER_VRO_EQUIVALENCE_H
#define CPROVER_VRO_EQUIVALENCE_H

#include "product.h"

#include <ebmc/ebmc_properties.h>
#include <ebmc/ebmc_solver_factory.h>

namespace vro
{
/// The returned output obligation retains EBMC's typed witness if available.
ebmc_propertiest::propertyt check_equivalence(
  const productt &,
  std::size_t,
  const ebmc_solver_factoryt &,
  message_handlert &);
} // namespace vro

#endif
