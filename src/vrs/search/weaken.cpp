#include "coordinator.h"

namespace native
{
// Try dropping one synthesized clause. A verified result on the stronger
// contract gives no authority to accept the weaker one.
std::vector<specializationt> weaken_contract(const search_contextt &context)
{
  const auto &fact = context.current;
  const auto *eq = fact.find("conditional");
  std::vector<specializationt> next;
  if(!eq || eq->status != "PROVED")
    return next;
  if(
    context.problem.strategy == "context" &&
    fact.candidate.guards.size() == 1 && context.problem.guards.empty() &&
    fact.find("unconditional") &&
    fact.find("unconditional")->status == "REFUTED")
    return next;
  for(size_t i = context.problem.guards.size();
      i < fact.candidate.guards.size();
      ++i)
  {
    auto proposal = fact.candidate;
    proposal.guards.erase(proposal.guards.begin() + i);
    proposal.origin = "weaken";
    next.push_back(std::move(proposal));
  }
  return next;
}
} // namespace native
