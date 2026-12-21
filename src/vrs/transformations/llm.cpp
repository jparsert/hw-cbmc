/*******************************************************************\

Module: Model-generated RTL candidates

\*******************************************************************/
#include "../proposals.h"

namespace
{
vrs::proposalst<vrs::candidatet> optimize(const vrs::contextt &context)
{
  auto reply = context.model.request(
    "Reduce hardware area. Preserve the top name, ports, cycle timing and "
    "observable behavior. Return only complete replacement SystemVerilog "
    "for the design, without assumptions or Markdown.\n" +
    vrs::design_prompt(context));
  if(reply.pending)
    return {{}, reply.text};
  return {{{reply.text}}, {}};
}
const vrs::transformationt module("llm", optimize);
} // namespace
