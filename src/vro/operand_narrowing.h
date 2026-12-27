#ifndef CPROVER_VRO_OPERAND_NARROWING_H
#define CPROVER_VRO_OPERAND_NARROWING_H

#include "range_search.h"

namespace vro
{
using width_queryt =
  std::function<std::optional<std::size_t>(const range_requestt &)>;

void discover_operand_narrowing(
  const symbol_exprt &,
  const exprt &,
  const width_queryt &,
  std::vector<operand_sitet> &,
  std::vector<proposalt> &);
} // namespace vro
#endif
