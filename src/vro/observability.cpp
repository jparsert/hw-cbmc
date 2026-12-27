// Transformation-specific one-step observation miter over native EBMC terms.
#include "observability.h"

#include <util/expr_util.h>
#include <util/find_symbols.h>
#include <util/std_expr.h>
#include <verilog/verilog_types.h>

namespace vro
{
observabilityt::observabilityt(const designt &design)
{
  const auto &system = design.system;
  for(const auto &port : to_module_type(system.main_symbol->type).ports())
    if(port.output())
      outputs.insert(port.identifier());
  index(system.trans_expr.invar(), false);
  index(system.trans_expr.trans(), true);
}

void observabilityt::index(const exprt &expr, bool next)
{
  if(expr.is_true())
    return;
  if(expr.id() == ID_and)
  {
    for(const auto &op : expr.operands())
      index(op, next);
    return;
  }
  // validate_predicate has already checked totality and unique drivers.
  const auto &eq = to_equal_expr(expr);
  const auto sources = find_symbol_identifiers(eq.rhs());
  if(eq.lhs().id() == ID_concatenation)
  {
    // A sliced driver would need a bit-accurate split. Never drop a use.
    blocked.insert(sources.begin(), sources.end());
    return;
  }
  const auto id = eq.lhs().get(ID_identifier);
  drivers.emplace(id, &eq);
  if(next)
  {
    updates.insert(id);
    const auto &event = eq.find("#verilog_event_control");
    if(event.is_not_nil())
      for(const auto &key : find_symbol_identifiers(static_cast<const exprt &>(event)))
        blocked.insert(key);
  }
  for(const auto &source : sources)
    users[source].insert(id);
}

bool observabilityt::payload(const irep_idt &id) const
{
  if(!updates.count(id) || outputs.count(id))
    return false;
  const auto &event = drivers.at(id)->find("#verilog_event_control");
  if(event.is_nil() || find_symbol_identifiers(static_cast<const exprt &>(event)).size() != 1)
    return false;
  // Do not allow divergent data to drive an event or an unresolved split.
  ids seen;
  std::vector<irep_idt> pending{id};
  while(!pending.empty())
  {
    auto wire = pending.back();
    pending.pop_back();
    if(!seen.insert(wire).second)
      continue;
    if(blocked.count(wire))
      return false;
    auto it = users.find(wire);
    if(it != users.end())
      for(const auto &dest : it->second)
        if(!updates.count(dest))
          pending.push_back(dest);
  }
  return true;
}

std::optional<exprt> observabilityt::condition(
  const irep_idt &target, const exprt &replacement, observationt &info) const
{
  auto skip = [&](const char *why) -> std::optional<exprt> {
    info.status = "SKIPPED";
    info.reasoning = why;
    return {};
  };
  if(updates.count(target) || !drivers.count(target))
    return skip("not_combinational");

  // Stop before crossing a register. In particular a changed D input
  // cannot be substituted for the current Q signal on another path.
  ids affected{target};
  std::vector<irep_idt> pending{target};
  while(!pending.empty())
  {
    const auto id = pending.back();
    pending.pop_back();
    if(updates.count(id))
    {
      info.updates.push_back(id);
      continue;
    }
    if(blocked.count(id))
      return skip("event_or_split_driver");
    if(outputs.count(id))
      info.outputs.push_back(id);
    ++info.wires;
    auto it = users.find(id);
    if(it != users.end())
      for(const auto &dest : it->second)
        if(affected.insert(dest).second)
          pending.push_back(dest);
  }

  // Materialise the changed cone once, sharing unaffected terms. Bound
  // expanded size as subsequent solvers/printers can traverse it as a tree.
  constexpr std::size_t budget = 32768;
  std::size_t remaining = budget;
  std::map<irep_idt, exprt> changed{{target, replacement}};
  std::map<irep_idt, std::size_t> sizes;
  replacement.visit_pre([&](const exprt &) { ++sizes[target]; });
  auto expand = [&](auto &self, exprt &e) -> bool {
    if(!remaining)
      return false;
    --remaining;
    if(e.id() == ID_symbol)
    {
      const auto id = e.get(ID_identifier);
      if(!affected.count(id) || updates.count(id))
        return true;
      if(!changed.count(id))
      {
        const auto start = remaining;
        auto rhs = drivers.at(id)->rhs();
        if(!self(self, rhs))
          return false;
        sizes[id] = start - remaining;
        changed.emplace(id, std::move(rhs));
      }
      else
      {
        if(sizes.at(id) > remaining)
          return false;
        remaining -= sizes.at(id);
      }
      e = changed.at(id);
      return true;
    }
    for(auto &op : e.operands())
      if(!self(self, op))
        return false;
    return true;
  };

  exprt::operandst same;
  for(const auto *boundary : {&info.outputs, &info.updates})
    for(const auto &id : *boundary)
    {
      const auto &eq = *drivers.at(id);
      const auto &original = updates.count(id) ? eq.rhs() : eq.lhs();
      auto modified = original;
      if(!expand(expand, modified))
        return skip("cone_budget");
      same.push_back(equal_exprt(original, modified));
    }
  return conjunction(same);
}
} // namespace vro
