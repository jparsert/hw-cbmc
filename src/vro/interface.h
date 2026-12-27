#ifndef CPROVER_VRO_INTERFACE_H
#define CPROVER_VRO_INTERFACE_H

#include <util/json.h>

#include "hierarchy.h"

namespace vro
{
struct port_bindingt
{
  irep_idt name, direction;
  symbol_exprt signal;
};

struct componentt
{
  instancet instance;
  std::vector<port_bindingt> ports;
};

componentt bind_component(const transition_systemt &, const instancet &);
json_arrayt catalogue(const transition_systemt &);
} // namespace vro
#endif
