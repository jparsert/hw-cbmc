#include "coordinator.h"

#include <algorithm>
#include <optional>

#include "../ast.h"

namespace native
{
// For a prefix-closed upper bound, a trace is admitted exactly when the
// largest sample since the reset edge is within the bound.
std::optional<uint64_t> maximum(const obligationt &o, const std::string &path)
{
  if(o.evidence.empty())
    return {};
  try
  {
    auto result = j::parse(read(o.evidence));
    for(auto &property : result.at("properties").as_array())
    {
      if(
        property.at("identifier").as_string() !=
        ("Verilog::$root.vrs_product." + o.property).c_str())
        continue;
      auto &states = property.at("trace").at("states").as_array();
      if(states.size() < 2)
        return {};
      uint64_t value = 0;
      for(size_t i = 1; i < states.size(); ++i)
      {
        bool found = false;
        for(auto &entry : states[i].as_array())
        {
          if(entry.at("display_name").as_string() != path.c_str())
            continue;
          auto bits = j::value_to<std::string>(entry.at("value"));
          auto pos = bits.find("'b");
          // EBMC prints some vectors as bare decimal numbers (including
          // "10") and others as explicitly sized binary literals.
          const bool binary = pos != std::string::npos;
          if(binary)
            bits.erase(0, pos + 2);
          if(
            bits.empty() || bits.size() > (binary ? 64u : 20u) ||
            bits.find_first_not_of(binary ? "01" : "0123456789") !=
              std::string::npos)
            return {};
          value = std::max<uint64_t>(
            value, std::stoull(bits, nullptr, binary ? 2 : 10));
          found = true;
        }
        if(!found)
          return {};
      }
      return value;
    }
  }
  catch(const std::exception &)
  {
    return {};
  }
  return {};
}

// Learn one unsigned range at a time. Bounds from examples are search
// hints only. The original parent and both equivalence checks remain mandatory.
std::optional<specializationt>
context_range(const search_contextt &ctx, const std::string &name)
{
  if(name.empty())
    return {};
  const auto &current = ctx.current;
  auto proposal = current.candidate;
  uint64_t lo = 0;
  std::optional<uint64_t> hi;
  for(auto &fact : ctx.knowledge)
  {
    if(fact.candidate.rtl != proposal.rtl)
      continue;
    // Only the unguarded trial and this range family constrain the interval.
    if(
      fact.candidate.origin != "trial" &&
      (fact.candidate.origin != "context_range" ||
       fact.candidate.edits != proposal.edits))
      continue;
    auto parent = fact.find("parent_guarantee"), eq = fact.find("conditional");
    if(parent && parent->status == "REFUTED")
    {
      auto positive = maximum(
        *parent,
        ctx.problem.parent_top + "." + ctx.problem.instance + "." + name);
      if(positive)
        lo = std::max(lo, *positive);
    }
    if(eq && eq->status == "REFUTED")
    {
      auto negative = maximum(*eq, ctx.problem.top + "." + name);
      if(negative && (!hi || *negative < *hi))
        hi = negative;
    }
  }
  if(!hi || lo >= *hi)
    return {};
  uint64_t bound = lo + (*hi - lo - 1) / 2;
  if(current.report.at("status") == "PROVED")
    bound = *hi - 1;
  proposal.guards = ctx.problem.guards;
  proposal.guards.push_back(vrs::emit_expr(vrs::upper_bound(name, bound)));
  proposal.origin = "context_range";
  proposal.predecessor = current.directory;
  return proposal;
}
} // namespace native
