#include <util/symbol_table.h>

#include <verilog/verilog_bits.h>
#include <verilog/verilog_typecheck_base.h>

#include "specialization.h"

namespace
{
using namespace std;
// Enumerate constant products with at most two nonzero binary digits.
// The assignment's original context supplies the expression width.
void arithmetic(const vrs::contextt &c, const vrs::emitt &emit)
{
  auto &items = c.module.module_items();
  auto prefix = id2string(verilog_root_module_identifier()) + "." + c.top + ".";
  for(size_t i = 0; i < items.size(); ++i)
  {
    auto rhs = vrs::assignment(items[i]);
    if(!rhs || rhs->id() != ID_mult || !c.emitter.mapped(i))
      continue;
    for(unsigned side = 0; side < 2; ++side)
    {
      auto &operand = rhs->operands().at(side);
      auto x = vrs::identifier(operand),
           factor = vrs::identifier(rhs->operands().at(1 - side));
      if(x.empty() || factor.empty())
        continue;
      auto *a = c.symbols.lookup(prefix + x),
           *b = c.symbols.lookup(prefix + factor);
      if(!a || !b || !b->is_input || x == factor)
        continue;
      auto unsigned_type = [](const typet &t)
      {
        return t.id() == ID_unsignedbv || t.id() == ID_verilog_unsignedbv ||
               t.id() == ID_bool;
      };
      if(!unsigned_type(a->type) || !unsigned_type(b->type))
        continue;
      auto shifted = [&](unsigned n) -> exprt
      {
        if(!n)
          return operand;
        return binary_exprt(operand, ID_shl, vrs::literal(n), typet{});
      };
      auto propose = [&](uint64_t k, const exprt &expr)
      {
        auto item = items[i];
        item.operands()[0].operands()[1] = expr;
        emit(
          {"", {{i, item}}},
          vrs::equal(verilog_identifier_exprt(factor), vrs::literal(k)));
      };
      propose(0, vrs::literal(0));
      for(unsigned high = 0; high < min(mp_integer(31), verilog_bits(b->type));
          ++high)
      {
        uint64_t base = uint64_t(1) << high;
        propose(base, shifted(high));
        for(unsigned low = 0; low < high; ++low)
          propose(
            base + (uint64_t(1) << low),
            binary_exprt(shifted(high), ID_plus, shifted(low), typet{}));
      }
    }
  }
}
const vrs::specialization_modulet<arithmetic>
  module("arithmetic", "constant_factor");
} // namespace
