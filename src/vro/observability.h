#ifndef CPROVER_VRO_OBSERVABILITY_H
#define CPROVER_VRO_OBSERVABILITY_H

#include "design.h"
#include <map>
#include <optional>
#include <set>

namespace vro
{
struct observationt
{
  std::string status, reasoning;
  std::vector<irep_idt> outputs, updates;
  std::size_t wires = 0;
  double seconds = 0;
  std::optional<std::size_t> failing_frame, discovery_index;
};

/// Forward dependency index on a validated, acyclic, elaborated parent.
/// The observed boundary is every primary output and every state update.
class observabilityt
{
public:
  explicit observabilityt(const designt &);
  bool payload(const irep_idt &) const;
  std::optional<exprt> condition(
    const irep_idt &target, const exprt &replacement, observationt &) const;

private:
  using ids = std::set<irep_idt>;
  std::map<irep_idt, ids> users;
  std::map<irep_idt, const equal_exprt *> drivers;
  ids outputs, updates, blocked;
  void index(const exprt &, bool);
};
} // namespace vro
#endif
