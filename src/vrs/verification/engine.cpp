#include <util/config.h>

#include <ebmc/build_transition_system.h>
#include <ebmc/ebmc_error.h>
#include <ebmc/ebmc_parse_options.h>
#include <ebmc/format_hooks.h>
#include <ebmc/netlist.h>
#include <ebmc/output_aiger.h>
#include <ebmc/property_checker.h>
#include <trans-netlist/netlist.h>

#include "product.h"

#include <iostream>
#include <set>

namespace
{
class vrs_enginet : public ebmc_parse_optionst
{
public:
  using ebmc_parse_optionst::ebmc_parse_optionst;
  const native::requestt *request = nullptr;
  int doit() override
  {
    if(!request)
      return ebmc_parse_optionst::doit();
    if(config.set(cmdline))
      return 2;
    register_languages();
    format_hooks();
    try
    {
      ebmc_languagest frontend{cmdline, ui_message_handler};
      auto system = frontend.transition_system();
      if(!system)
        return 2;
      std::optional<transition_systemt> candidate;
      if(request->key != "game")
      {
        cmdline.args.at(0) = "candidate.sv";
        ebmc_languagest rhs{cmdline, ui_message_handler};
        candidate = rhs.transition_system();
        if(!candidate)
          return 2;
      }
      auto properties = native::product(
        *request,
        *system,
        candidate ? &*candidate : nullptr,
        ui_message_handler);
      if(!candidate)
      {
        // Elaborated parameters are macros. The AIG converter otherwise
        // allocates dangling inputs for them, often 32 per parameter.
        // Project out only symbols absent from the system and all goals.
        std::set<irep_idt> unused;
        for(auto &entry : system->symbol_table.symbols)
          if(
            entry.second.is_macro && !entry.second.is_input &&
            !entry.second.is_output && !entry.second.is_state_var)
            unused.insert(entry.first);
        auto retain = [&](const exprt &e)
        { unused.erase(e.get(ID_identifier)); };
        system->trans_expr.visit_pre(retain);
        for(auto &p : properties.properties)
        {
          p.original_expr.visit_pre(retain);
          p.normalized_expr.visit_pre(retain);
        }
        for(auto &id : unused)
          system->symbol_table.remove(id);
        auto netlist =
          make_netlist(*system, properties, cmdline, ui_message_handler);
        output_aiger(netlist, properties, cmdline.get_value("outfile"));
        return 0;
      }
      auto result =
        property_checker(cmdline, *system, properties, ui_message_handler);
      if(
        result.status != property_checker_resultt::statust::VERIFICATION_RESULT)
        return 2;
      const auto id = "Verilog::$root." + cmdline.get_value("property");
      for(const auto &p : result.properties)
        if(id2string(p.identifier) == id)
        {
          if(p.is_refuted())
            return 10;
          if(p.is_proved())
            return 0;
        }
      return 2;
    }
    catch(const std::invalid_argument &e)
    {
      std::cerr << e.what() << '\n';
      return 4;
    }
    catch(const ebmc_errort &e)
    {
      std::cerr << e.what() << '\n';
      return 2;
    }
  }
};
} // namespace
int run_engine(int argc, const char **argv, const native::requestt *request)
{
  vrs_enginet engine(argc, argv);
  engine.request = request;
  return engine.main();
}
