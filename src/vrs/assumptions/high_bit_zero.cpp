/*******************************************************************\

Module: Reference-state bound for a recognized narrowing edit

\*******************************************************************/
#include "../narrowing.h"
namespace
{
vrs::proposalst<vrs::contractt> high_bit_zero(const vrs::discoveryt &input)
{
  for(const auto &site : vrs::narrowing_sites(input.reference))
    if(
      input.reference.emitter.render(
        site.apply(input.reference, site.high).items) == input.candidate)
    {
      verilog_bit_select_exprt bit(
        verilog_identifier_exprt(site.name), vrs::literal(site.high), typet{});
      auto zero = vrs::literal(0);
      zero.set(ID_value, "1'b0");
      return {{{vrs::emit_expr(vrs::equal(bit, zero))}}, {}};
    }
  return {};
}
const vrs::assumptiont module("high_bit_zero", high_bit_zero);
} // namespace
