#ifndef VRS_SPECIALIZATION_H
#define VRS_SPECIALIZATION_H
#include <ebmc/ebmc_error.h>

#include <functional>

#include "../ast.h"

namespace vrs
{
// Generate the candidate and a sufficient-condition hypothesis together.
// Discovery re-matches the complete replacement, so unrelated RTL never
// inherits an edit's guard. Neither output bypasses the verifier.
using emitt = std::function<void(candidatet, exprt)>;
using generatort = void (*)(const contextt &, const emitt &);
template <generatort generate>
struct specialization_modulet
{
  transformationt transform;
  assumptiont assume;
  specialization_modulet(const std::string &name, const std::string &guard)
    : transform(name, propose_edits), assume(guard, discover)
  {
  }
  static void check(const contextt &c)
  {
    if(c.sources.empty() || c.top != c.target)
      throw ebmc_errort{} << "Specialization requires a top-level target";
  }
  static proposalst<candidatet> propose_edits(const contextt &c)
  {
    check(c);
    proposalst<candidatet> result;
    generate(
      c,
      [&](candidatet edit, exprt)
      { result.proposals.push_back(std::move(edit)); });
    return result;
  }
  static proposalst<contractt> discover(const discoveryt &input)
  {
    check(input.reference);
    proposalst<contractt> result;
    generate(
      input.reference,
      [&](candidatet edit, exprt guard)
      {
        if(input.reference.emitter.render(edit.items) == input.candidate)
          result.proposals.push_back({emit_expr(guard)});
      });
    return result;
  }
};

} // namespace vrs
#endif
