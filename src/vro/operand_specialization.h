/*******************************************************************\

Module: VRO conditional arithmetic operand specialisation

\*******************************************************************/

#ifndef CPROVER_VRO_OPERAND_SPECIALIZATION_H
#define CPROVER_VRO_OPERAND_SPECIALIZATION_H

#include "operand_query.h"

namespace vro
{
exprt specialize_operands(const exprt &, const operand_queryt &);
} // namespace vro

#endif
