#include "narrowing.h"

#include <util/symbol_table.h>

#include <ebmc/ebmc_error.h>
#include <verilog/verilog_rtl.h>
#include <verilog/verilog_typecheck_base.h>

namespace vrs
{
std::vector<narrowingt> narrowing_sites(const contextt &context)
{
  if(context.sources.empty() || context.target != context.top)
    throw ebmc_errort{} << "Narrowing requires a top-level target";
  const auto prefix =
    id2string(verilog_root_module_identifier()) + "." + context.top + ".";
  std::vector<narrowingt> sites;
  auto &items = context.module.module_items();
  for(size_t i = 0; i < items.size(); ++i)
  {
    auto &decl = items[i];
    if(
      !context.emitter.mapped(i) || decl.id() != ID_decl ||
      decl.operands().size() != 1 ||
      decl.type().id() != ID_verilog_packed_array ||
      decl.type().get_sub().size() != 1)
      continue;
    auto kind = decl.type().get_sub().front().id();
    if(kind != ID_reg && kind != ID_verilog_logic)
      continue;
    auto &range = decl.type().find(ID_range).get_sub();
    if(range.size() != 2 || range[1].get(ID_value) != "0")
      continue;
    auto &d = decl.operands()[0];
    if(d.type().is_not_nil() || d.find(ID_value).is_not_nil())
      continue;
    auto name = id2string(d.get(ID_base_name));
    auto id = prefix + name;
    auto *symbol = context.symbols.lookup(id);
    auto it = context.rtl.identifier_map.find(id);
    if(
      !symbol || symbol->is_input || symbol->is_output ||
      symbol->location.get_line() != d.source_location().get_line() ||
      it == context.rtl.identifier_map.end() || it->second.size() != 1)
      continue;
    auto &slice = *it->second.begin();
    if(
      !slice.second.is_state_holding() || slice.first.lower != 0 ||
      slice.first.higher < 1 || slice.first.higher > 65535)
      continue;
    sites.push_back(
      {i, static_cast<unsigned>(slice.first.higher.to_ulong()), name});
  }
  return sites;
}
} // namespace vrs
