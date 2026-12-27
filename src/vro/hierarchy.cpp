#include "hierarchy.h"

#include <util/json.h>

#include <ebmc/ebmc_error.h>

#include <map>

namespace vro
{
// EBMC qualifies flattened identifiers by the elaborated scope. Include
// descendants, but never a sibling with a longer name (e.g. u and u2).
bool instancet::contains(const irep_idt &signal) const
{
  const auto &name = id2string(signal);
  const auto &prefix = id2string(id);
  return name.size() > prefix.size() && name[prefix.size()] == '.' &&
         name.compare(0, prefix.size(), prefix) == 0;
}

std::vector<instancet> hierarchy(const transition_systemt &system)
{
  const auto &table = system.symbol_table;
  std::vector<instancet> instances;
  std::map<std::string, irep_idt> paths;
  for(const auto &id : table.sorted_symbol_names())
  {
    const auto &symbol = table.lookup_ref(id);
    if(
      symbol.type.id() != ID_verilog_module_instance ||
      symbol.module != system.main_symbol->name)
      continue;
    const auto module = symbol.value.get(ID_module);
    if(module.empty())
      continue;
    // Generated scopes may separate a child from its enclosing instance.
    // Use the nearest actual instance, even when sibling names sort between
    // a parent and its descendants.
    const auto &name = id2string(id);
    irep_idt parent;
    for(auto end = name.rfind('.'); end != std::string::npos && end > 0;
        end = name.rfind('.', end - 1))
    {
      const auto match = paths.find(name.substr(0, end));
      if(match != paths.end())
      {
        parent = match->second;
        break;
      }
    }
    paths.emplace(name, symbol.display_name());
    instances.push_back(
      {id,
       symbol.display_name(),
       table.lookup_ref(module).pretty_name,
       parent});
  }
  return instances;
}

instancet
resolve_instance(const transition_systemt &system, const irep_idt &path)
{
  for(const auto &instance : hierarchy(system))
    if(instance.path == path)
      return instance;
  throw ebmc_errort() << "Unknown instance " << path << ". See --instances";
}

void print_instances(const transition_systemt &system, std::ostream &out)
{
  json_arrayt rows;
  for(const auto &instance : hierarchy(system))
  {
    json_objectt row;
    row["id"] = json_stringt(id2string(instance.id));
    row["path"] = json_stringt(id2string(instance.path));
    row["module"] = json_stringt(id2string(instance.module));
    row["parent"] = instance.parent.empty()
                      ? jsont()
                      : json_stringt(id2string(instance.parent));
    rows.push_back(std::move(row));
  }
  out << rows << '\n';
}
} // namespace vro
