#ifndef CPROVER_VRO_RANGE_SEARCH_H
#define CPROVER_VRO_RANGE_SEARCH_H

#include "optimization.h"

namespace vro
{
// A request is scoped to one original transition system. For storage,
// both the current value and its update must fit.
struct range_requestt
{
  symbol_exprt target;
  exprt value, guard;
  bool storage;
  std::optional<std::size_t> operand_site = {};
  std::string side = {};
};

exprt range_requirement(const range_requestt &, std::size_t);
exprt project_arithmetic(const exprt &, const typet &, bool &);
std::vector<proposalt> search_ranges(
  const designt &,
  const target_filtert &,
  const optimization_optionst &,
  const ebmc_solver_factoryt &,
  message_handlert &,
  std::vector<range_eventt> &,
  std::vector<operand_sitet> &);
} // namespace vro
#endif
