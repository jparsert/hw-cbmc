/*******************************************************************\

Module: VRS interface and structural cost extraction

\*******************************************************************/
#include "interface.h"
#include "ast.h"

#include <util/json.h>
#include <util/symbol_table.h>

#include <ebmc/ebmc_error.h>
#include <verilog/verilog_bits.h>
#include <verilog/verilog_rtl.h>
#include <verilog/verilog_typecheck_base.h>
#include <verilog/verilog_types.h>

#include <iostream>

void vrs::interface(
  const std::string &top,
  const symbol_tablet &symbols,
  const verilog_rtlt &rtl,
  const verilog_module_sourcet &source)
{
  const auto *module = symbols.lookup(verilog_module_symbol(top));
  CHECK_RETURN(module);
  json_objectt out;
  auto &ports = out["ports"].make_object();
  for(const auto &port : to_module_type(module->type).ports())
  {
    auto &info = ports[id2string(port.base_name())].make_object();
    info["direction"] = json_stringt(port.direction());
    info["type"] = json_stringt(port.type().id());
    info["width"] = json_numbert(integer2string(verilog_bits(port.type())));
    info["offset"] = json_stringt(port.type().get(ID_C_offset));
    info["increasing"] = json_stringt(port.type().get(ID_C_increasing));
  }
  auto &queues = out["rings"].make_array();
  for(auto &r : rings(source.module_items()))
  {
    json_objectt meta;
    meta["memory"] = json_stringt(r.memory);
    meta["rd"] = json_stringt(r.rd);
    meta["wr"] = json_stringt(r.wr);
    meta["count"] = json_stringt(r.count);
    meta["depth"] = json_numbert(std::to_string(r.depth));
    queues.push_back(std::move(meta));
  }
  auto &edges = out["edges"].make_array();
  for(auto &item : source.module_items())
    item.visit_pre(
      [&](const exprt &node)
      {
        if(node.id() == ID_posedge || node.id() == ID_negedge)
        {
          json_objectt edge;
          edge["rising"] = jsont::json_boolean(node.id() == ID_posedge);
          edge["signal"] = json_stringt(identifier(node.operands().at(0)));
          edges.push_back(std::move(edge));
        }
      });
  mp_integer bits = 0;
  bool cyclic = false;
  auto &state = out["state"].make_object();
  const auto prefix =
    id2string(verilog_root_module_identifier()) + "." + top + ".";
  auto &instances = out["instances"].make_object();
  for(auto &entry : symbols.symbols)
  {
    const auto &id = id2string(entry.first);
    if(
      entry.second.type.id() == ID_verilog_module_instance &&
      entry.second.value.id() == ID_verilog_module_instance &&
      id.find(prefix) == 0)
      instances[id.substr(prefix.size())] = json_stringt(
        symbols.lookup_ref(entry.second.value.get(ID_module)).base_name);
  }
  for(const auto &entry : rtl.identifier_map)
    for(const auto &slice : entry.second)
    {
      cyclic |= !slice.second.cyclic_slices.empty();
      if(slice.second.is_state_holding())
      {
        bits += slice.first.width();
        const auto &id = id2string(entry.first);
        if(id.find(prefix) == 0)
          state[id.substr(prefix.size())] = json_numbert(
            integer2string(verilog_bits(symbols.lookup_ref(entry.first).type)));
      }
    }
  out["cyclic"] = jsont::json_boolean(cyclic);
  auto &initialized = out["initialized"].make_array();
  for(const auto &entry : rtl.initial_values)
    if(id2string(entry.first).find(prefix) == 0)
      initialized.push_back(
        json_stringt(id2string(entry.first).substr(prefix.size())));
  out["register_bits"] = json_numbert(integer2string(bits));
  std::size_t assumptions = 0;
  for(auto &property : rtl.properties)
    assumptions += property.kind == verilog_rtl_propertyt::kindt::ASSUME;
  out["assumptions"] = json_numbert(std::to_string(assumptions));
  out["properties"] = json_numbert(std::to_string(rtl.properties.size()));
  out["constraints"] = json_numbert(std::to_string(rtl.constraints.size()));
  std::cout << out << '\n';
}
