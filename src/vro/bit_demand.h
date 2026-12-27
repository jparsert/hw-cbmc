#ifndef CPROVER_VRO_BIT_DEMAND_H
#define CPROVER_VRO_BIT_DEMAND_H
#include "design.h"

#include <map>

namespace vro
{
// Highest potentially needed bit plus one. Zero denotes no observed use.
using demandt = std::map<irep_idt, std::size_t>;
demandt bit_demand(const designt &);
bool variable_shift(const exprt &, const namespacet &);
} // namespace vro
#endif
