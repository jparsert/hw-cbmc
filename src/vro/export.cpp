#include "export.h"

#include <util/cmdline.h>
#include <util/json.h>
#include <util/replace_symbol.h>

#include <ebmc/ebmc_error.h>
#include <ebmc/rtl_export.h>
#include <verilog/expr2verilog.h>
#include <verilog/verilog_ebmc_language.h>
#include <verilog/verilog_types.h>

#include "design.h"

#include <filesystem>
#include <fstream>

namespace vro
{
namespace fs = std::filesystem;

// Prove equality of the initial predicates and of every observable and
// next-state bit for arbitrary shared present state and primary inputs.
static void verify(
  const transition_systemt &original,
  const rtl_exportt &rtl,
  const fs::path &file,
  const ebmc_solver_factoryt &factory,
  message_handlert &ui)
{
  const auto filename = file.string();
  const char *args[] = {"vro", "--top", "vro_top", filename.c_str()};
  cmdlinet options;
  if(options.parse(4, args, "(top):"))
    throw ebmc_errort() << "Cannot initialise export check";
  verilog_ebmc_languaget frontend(options, ui);
  const auto loaded = frontend.transition_system();
  if(!loaded)
    throw ebmc_errort() << "Cannot reimport " << filename;
  validate_predicate(original, true_exprt());
  validate_predicate(*loaded, true_exprt());
  designt a(original), b(*loaded);
  replace_symbolt map;
  const auto imported = [&](const irep_idt &id)
  {
    if(!rtl.names.count(id))
      throw ebmc_errort() << "Missing exported signal " << id;
    const auto name = "Verilog::$root.vro_top." + rtl.names.at(id);
    const auto *s = loaded->symbol_table.lookup(name);
    if(!s || s->type != a.ns.lookup(id).type)
      throw ebmc_errort() << "Export changed type or identity of " << id;
    return s->symbol_expr();
  };
  if(
    original.state_variables().size() != loaded->state_variables().size() ||
    original.inputs().size() != loaded->inputs().size())
    throw ebmc_errort() << "Export changed state or input count";
  for(const auto &v : original.inputs())
  {
    const auto input = imported(v.identifier());
    if(!b.ns.lookup(input).is_input)
      throw ebmc_errort() << "Missing exported input " << v.identifier();
    map.insert(input, v);
  }
  // Sampled equivalence alone cannot distinguish synchronous and
  // asynchronous reset. Check event identity independently after reimport.
  const auto reloaded_events = export_rtl(*loaded, rtl.clock).events;
  for(const auto &state : original.state_variables())
  {
    const auto copy = imported(state.identifier());
    if(!b.update(copy))
      throw ebmc_errort() << "Missing exported update " << state.identifier();
    const auto expected = rtl.events.find(state.identifier());
    const auto actual = reloaded_events.find(copy.identifier());
    if(expected == rtl.events.end() || actual == reloaded_events.end() ||
       expected->second != actual->second)
      throw ebmc_errort() << "Export changed event control for " << state.identifier();
    map.insert(copy, state);
  }
  // Imported combinational definitions must never alias the reference,
  // even when its top is itself named vro_top.
  for(const auto &eq : b.wire_equations())
  {
    const auto &v = to_symbol_expr(eq.lhs());
    map.insert(
      v, symbol_exprt("vro::rtl::" + id2string(v.identifier()), v.type()));
  }
  auto rename = [&](exprt e)
  {
    map(e);
    return e;
  };
  exprt::operandst goals;
  goals.push_back(
    equal_exprt(original.trans_expr.init(), rename(loaded->trans_expr.init())));
  for(const auto &state : original.state_variables())
  {
    const auto *next = a.update(state);
    if(!next)
      throw ebmc_errort() << "Missing original state update";
    goals.push_back(
      equal_exprt(*next, rename(*b.update(imported(state.identifier())))));
  }
  for(const auto &port : to_module_type(original.main_symbol->type).ports())
    if(port.output())
    {
      const auto copy = imported(port.identifier());
      if(!b.ns.lookup(copy).is_output)
        throw ebmc_errort() << "Missing exported output " << port.identifier();
      goals.push_back(equal_exprt(
        a.ns.lookup(port.identifier()).symbol_expr(), rename(copy)));
    }
  auto solver = factory(a.ns, ui);
  auto &decision = solver.decision_procedure();
  decision.set_to_true(original.trans_expr.invar());
  decision.set_to_true(rename(loaded->trans_expr.invar()));
  decision.set_to_false(conjunction(goals));
  const auto status = decision();
  if(status == decision_proceduret::resultt::D_SATISFIABLE)
    for(const auto &goal : goals)
      if(decision.get(goal).is_false())
        throw ebmc_errort()
          << "RTL mismatch in " << filename << ": "
          << expr2verilog(to_equal_expr(goal).lhs(), a.ns) << " vs "
          << expr2verilog(to_equal_expr(goal).rhs(), a.ns);
  if(status != decision_proceduret::resultt::D_UNSATISFIABLE)
    throw ebmc_errort() << "RTL round-trip proof failed for " << filename;
}

void export_pair(
  const transition_systemt &original,
  const transition_systemt &selected,
  const std::string &directory,
  const std::string &clock,
  const ebmc_solver_factoryt &factory,
  message_handlert &ui)
{
  if(!original.state_variables().empty() && clock.empty())
    throw ebmc_errort() << "Sequential export requires --export-clock INPUT";
  const fs::path output(directory);
  std::error_code ec;
  if(!fs::create_directory(output, ec))
    throw ebmc_errort() << "Expected a new export directory: " << directory;
  try
  {
    const auto reference = export_rtl(original, clock);
    auto write = [&](const transition_systemt &model, const rtl_exportt &rtl,
                     const char *name)
    {
      std::map<irep_idt, std::string> by_origin;
      for(const auto &event : rtl.events)
        by_origin.emplace(rtl.origins.at(event.first), event.second);
      if(by_origin != reference.events || by_origin.size() != rtl.events.size())
        throw ebmc_errort() << "Optimisation changed clock or asynchronous reset";
      const auto file = output / name;
      std::ofstream stream(file);
      stream << rtl.text;
      stream.close();
      if(!stream)
        throw ebmc_errort() << "Failed to write " << name;
      verify(model, rtl, file, factory, ui);
    };
    write(original, reference, "original.v");
    write(selected, export_rtl(selected, clock), "optimized.v");
    std::ofstream metadata(output / "export.json");
    json_objectt proof;
    proof["clock"] = json_stringt(clock);
    json_objectt controls;
    for(const auto &entry : reference.events)
      controls[reference.names.at(entry.first)] = json_stringt(entry.second);
    proof["event_controls"] = std::move(controls);
    proof["round_trip"] = json_stringt("PROVED");
    proof["top"] = json_stringt("vro_top");
    metadata << proof << '\n';
    metadata.close();
    if(!metadata)
      throw ebmc_errort() << "Cannot write export metadata";
  }
  catch(...)
  {
    fs::remove(output / "export.json", ec);
    fs::remove(output / "original.v", ec);
    fs::remove(output / "optimized.v", ec);
    fs::remove(output, ec);
    throw;
  }
}
} // namespace vro
