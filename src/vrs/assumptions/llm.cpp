/*******************************************************************\

Module: Model-generated assumption proposals

\*******************************************************************/
#include "../proposals.h"

namespace
{
vrs::proposalst<vrs::contractt> discover(const vrs::discoveryt &input)
{
  auto reply = input.reference.model.request(
    "Suggest a weak, nonvacuous safety assumption sufficient for cycle "
    "equivalence. Use only inputs and past reference observations. Return "
    "one SystemVerilog predicate without an assume wrapper or Markdown.\n" +
    vrs::design_prompt(input.reference) + "\nCandidate\n" + input.candidate +
    "\nCounterexample if available\n" + input.counterexample);
  if(reply.pending)
    return {{}, reply.text};
  return {{{reply.text}}, {}};
}
const vrs::assumptiont module("llm", discover);
} // namespace
