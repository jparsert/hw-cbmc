/*******************************************************************\

Module: Typed VRO inspection results

\*******************************************************************/

#ifndef CPROVER_VRO_INSPECT_H
#define CPROVER_VRO_INSPECT_H

#include "design.h"

#include <util/mp_arith.h>

namespace vro
{
void opportunities(const designt &, std::ostream &);
struct signal_infot
{
  symbol_exprt symbol;
  std::optional<mp_integer> bits;
  std::optional<exprt> update;
  std::vector<irep_idt> dependencies;
};

struct inspectiont
{
  std::vector<signal_infot> states;
  std::vector<signal_infot> wires;
  std::size_t total_states = 0;
  std::size_t total_wires = 0;
  mp_integer known_state_bits = 0;
  std::size_t unknown_widths = 0;
};

inspectiont inspect(const designt &, const irep_idt &target);
void print(const inspectiont &, bool json, std::ostream &);
} // namespace vro

#endif
