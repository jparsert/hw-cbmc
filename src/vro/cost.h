/*******************************************************************\

Module: VRO word-level hardware cost

\*******************************************************************/

#ifndef CPROVER_VRO_COST_H
#define CPROVER_VRO_COST_H

#include <ebmc/transition_system.h>
#include <fastppa/estimate.h>

#include <map>

namespace vro
{
struct costt
{
  estimation_resultt estimate;
  power_estimatet power;
  // Syntactic occurrences, independent of FastPPA sharing heuristics.
  std::map<std::pair<std::string, std::size_t>, std::size_t> arithmetic;
};

costt cost(const transition_systemt &, const technology_dbt &);
void print_cost(const char *, const costt &, std::ostream &);
} // namespace vro
#endif
