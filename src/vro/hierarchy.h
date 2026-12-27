#ifndef CPROVER_VRO_HIERARCHY_H
#define CPROVER_VRO_HIERARCHY_H

#include <ebmc/transition_system.h>

namespace vro
{
struct instancet
{
  irep_idt id, path, module, parent;
  bool contains(const irep_idt &) const;
};

std::vector<instancet> hierarchy(const transition_systemt &);
instancet resolve_instance(const transition_systemt &, const irep_idt &);
void print_instances(const transition_systemt &, std::ostream &);
} // namespace vro
#endif
