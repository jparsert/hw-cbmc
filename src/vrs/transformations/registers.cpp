#include "specialization.h"

#include "../narrowing.h"

namespace
{
bool drives(const exprt &s, const std::string &name)
{
  return s.id() == ID_verilog_non_blocking_assign &&
         vrs::identifier(s.operands().at(0)) == name;
}

void registers(const vrs::contextt &c, const vrs::emitt &emit)
{
  auto sites = vrs::narrowing_sites(c);
  const auto &items = c.module.module_items();
  for(auto &remove : sites)
    for(size_t id = 0; id < items.size(); ++id)
    {
      const auto &item = items[id];
      if(
        !c.emitter.mapped(id) ||
        (item.id() != ID_verilog_always && item.id() != ID_verilog_always_ff))
        continue;
      auto &guard = item.operands().at(0);
      if(guard.id() != ID_event_guard)
        continue;
      auto &s = guard.operands().at(1);
      if(
        !drives(s, remove.name) &&
        !(s.id() == ID_if && s.operands().size() == 3 &&
          drives(s.operands()[1], remove.name) &&
          drives(s.operands()[2], remove.name)))
        continue;
      for(auto &keep : sites)
      {
        if(keep.item >= remove.item || keep.high != remove.high)
          continue;
        auto decl = items[remove.item];
        decl.set(ID_class, ID_wire);
        decl.operands()[0].set(ID_value, verilog_identifier_exprt(keep.name));
        emit(
          {"",
           {{remove.item, vrs::resized(decl, keep.high + 1)},
            {id, nil_exprt()}}},
          vrs::equal(
            verilog_identifier_exprt(remove.name),
            verilog_identifier_exprt(keep.name)));
      }
    }
}
const vrs::specialization_modulet<registers>
  module("register_merge", "register_equal");
} // namespace
