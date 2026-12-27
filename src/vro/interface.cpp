#include "interface.h"

#include <util/arith_tools.h>

#include <ebmc/ebmc_error.h>
#include <verilog/verilog_bits.h>
#include <verilog/verilog_types.h>

namespace vro
{
static const symbolt &
module_of(const transition_systemt &system, const instancet &instance)
{
  const auto &table = system.symbol_table;
  const auto &symbol = table.lookup_ref(instance.id);
  return table.lookup_ref(symbol.value.get(ID_module));
}

componentt
bind_component(const transition_systemt &system, const instancet &instance)
{
  componentt component{instance, {}};
  const auto &module = module_of(system, instance);
  if(module.type.id() != ID_module)
    throw ebmc_errort() << "Unsupported instance type for " << instance.path;
  for(const auto &port : to_module_type(module.type).ports())
  {
    const auto *actual = system.symbol_table.lookup(port.identifier());
    if(!actual || !instance.contains(actual->name))
      throw ebmc_errort() << "Unresolved port " << port.identifier() << " in "
                          << instance.path;
    component.ports.push_back(
      {port.base_name(), port.direction(), actual->symbol_expr()});
  }
  return component;
}

json_arrayt catalogue(const transition_systemt &system)
{
  json_arrayt result;
  const auto &table = system.symbol_table;
  std::map<irep_idt, json_objectt> constants;
  for(const auto &pair : table.symbols)
  {
    const auto &symbol = pair.second;
    if(
      !symbol.is_macro || symbol.value.id() != ID_constant ||
      symbol.module != system.main_symbol->name)
      continue;
    const auto &id = id2string(symbol.name);
    const auto split = id.rfind('.');
    if(split == std::string::npos)
      continue;
    auto &entry = constants[id.substr(0, split)];
    const auto value = numeric_cast<mp_integer>(to_constant_expr(symbol.value));
    entry[id2string(symbol.base_name)] = json_stringt(
      value ? integer2string(*value) : id2string(symbol.value.get(ID_value)));
  }
  for(const auto &instance : hierarchy(system))
  {
    const auto &module = module_of(system, instance);
    json_objectt row;
    row["path"] = json_stringt(id2string(instance.path));
    row["parent"] = instance.parent.empty()
                      ? jsont()
                      : json_stringt(id2string(instance.parent));
    row["module"] = json_stringt(id2string(instance.module));
    row["id"] = json_stringt(id2string(instance.id));
    row["source"] = json_stringt(id2string(module.location.get_file()));
    row["line"] = json_stringt(id2string(module.location.get_line()));
    row["constants"] = constants[instance.id];
    json_arrayt ports;
    const auto component = bind_component(system, instance);
    for(const auto &port : component.ports)
    {
      json_objectt p;
      p["name"] = json_stringt(id2string(port.name));
      p["direction"] = json_stringt(id2string(port.direction));
      p["id"] = json_stringt(id2string(port.signal.identifier()));
      p["type"] = json_stringt(port.signal.type().id_string());
      const auto width = verilog_bits_opt(port.signal.type());
      p["bits"] = width ? json_numbert(integer2string(*width)) : jsont();
      ports.push_back(std::move(p));
    }
    row["ports"] = std::move(ports);
    result.push_back(std::move(row));
  }
  return result;
}
} // namespace vro
