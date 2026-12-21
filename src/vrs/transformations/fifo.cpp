#include "specialization.h"

#include <charconv>
#include <set>

#include "../narrowing.h"

namespace vrs
{
using namespace std;
// Identify the unpacked storage, write/read indices, pointer increments
// and full test in EBMC's module items. Confirm storage widths on the
// elaborated implementation before suggesting a smaller ring.
vector<ringt> rings(const itemst &items)
{
  vector<ringt> result;
  for(size_t i = 0; i < items.size(); ++i)
  {
    auto &item = items[i];
    if(item.id() != ID_decl || item.operands().size() != 1)
      continue;
    auto &mem = item.operands()[0];
    if(mem.type().id() != ID_verilog_unpacked_array)
      continue;
    auto &bounds = mem.type().find(ID_range).get_sub();
    if(
      bounds.size() != 2 || bounds[0].get(ID_value) != "0" ||
      bounds[1].id() != ID_constant)
      continue;
    const auto &digits = id2string(bounds[1].get(ID_value));
    unsigned last = 0;
    auto end = digits.data() + digits.size();
    auto parsed = from_chars(digits.data(), end, last);
    if(
      parsed.ec != errc{} || parsed.ptr != end || last < 3 || last > 65535 ||
      (last & (last + 1)))
      continue;
    ringt ring{i, last + 1, id2string(mem.get(ID_base_name)), {}, {}, {}};
    set<string> indices, steps;
    auto access = [&](const exprt &e)
    {
      return e.id() == ID_verilog_bit_select &&
             identifier(e.operands()[0]) == ring.memory;
    };
    for(auto &node : items)
    {
      auto rhs = assignment(node);
      if(
        rhs && rhs->id() == ID_verilog_logical_equality &&
        id2string(rhs->operands()[1].get(ID_value)) == to_string(ring.depth))
        ring.count = identifier(rhs->operands()[0]);
      node.visit_pre(
        [&](const exprt &e)
        {
          if(access(e))
            indices.insert(identifier(e.operands()[1]));
          if(e.id() != ID_verilog_non_blocking_assign)
            return;
          auto &lhs = e.operands()[0], &value = e.operands()[1];
          if(access(lhs))
            ring.wr = identifier(lhs.operands()[1]);
          if(
            value.id() == ID_plus &&
            identifier(lhs) == identifier(value.operands()[0]))
          {
            auto k = value.operands()[1].get(ID_value);
            if(k == "1" || k == "1'b1")
              steps.insert(identifier(lhs));
          }
        });
    }
    if(indices.size() != 2 || !indices.erase(ring.wr))
      continue;
    ring.rd = *indices.begin();
    if(
      !ring.count.empty() && !ring.rd.empty() && !ring.wr.empty() &&
      steps.count(ring.rd) && steps.count(ring.wr))
      result.push_back(ring);
  }
  return result;
}
} // namespace vrs

namespace
{
void fifo(const vrs::contextt &c, const vrs::emitt &emit)
{
  auto sites = vrs::narrowing_sites(c);
  auto &items = c.module.module_items();
  for(auto &ring : vrs::rings(items))
  {
    if(!c.emitter.mapped(ring.item))
      continue;
    std::vector<size_t> pointers;
    bool counter = false;
    for(auto &s : sites)
    {
      if(s.name == ring.count)
        counter = true;
      if(
        (s.name == ring.rd || s.name == ring.wr) && s.high < 30 &&
        (1u << (s.high + 1)) == ring.depth)
        pointers.push_back(s.item);
    }
    if(!counter || pointers.size() != 2)
      continue;
    for(unsigned bits = 1; (1u << bits) < ring.depth; ++bits)
    {
      unsigned capacity = 1u << bits;
      auto mem = items[ring.item];
      mem.operands()[0].type().add(ID_range).get_sub().at(1) =
        vrs::literal(capacity - 1);
      vrs::edits_t changes{{ring.item, mem}};
      for(auto id : pointers)
        changes[id] = vrs::resized(items[id], bits);
      emit({"", std::move(changes)}, vrs::upper_bound(ring.count, capacity));
    }
  }
}
const vrs::specialization_modulet<fifo> module("fifo", "occupancy");
} // namespace
