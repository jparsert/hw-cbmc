#include "specialization.h"
namespace
{
void mux(const vrs::contextt &c, const vrs::emitt &emit)
{
  auto &items = c.module.module_items();
  for(size_t i = 0; i < items.size(); ++i)
  {
    auto rhs = vrs::assignment(items[i]);
    if(!c.emitter.mapped(i) || !rhs || rhs->id() != ID_if)
      continue;
    auto &ops = rhs->operands();
    auto sel = vrs::identifier(ops.at(0));
    if(
      sel.empty() || !vrs::simple_arm(ops.at(1)) ||
      !vrs::simple_arm(ops.at(2)) || ops[1] == ops[2])
      continue;
    for(unsigned arm : {1u, 2u})
    {
      auto item = items[i];
      item.operands()[0].operands()[1] = ops[arm];
      emit(
        {"", {{i, item}}},
        arm == 1 ? ops[0] : unary_exprt(ID_not, ops[0], typet{}));
    }
  }
}
const vrs::specialization_modulet<mux> module("mux", "select_branch");
} // namespace
