/*******************************************************************\

Module: VRO property requests for arithmetic operands

\*******************************************************************/

#ifndef CPROVER_VRO_OPERAND_QUERY_H
#define CPROVER_VRO_OPERAND_QUERY_H

#include <util/std_expr.h>

#include <functional>
#include <optional>
#include <variant>

namespace vro
{
// A proved constant or a lossless narrower type, valid only under guard.
using operand_factt = std::variant<constant_exprt, typet>;
using operand_queryt = std::function<std::optional<operand_factt>(
  const exprt &guard,
  const symbol_exprt &operand)>;
} // namespace vro
#endif
