/*******************************************************************\

Module: Verified RTL specialization command line

\*******************************************************************/

#include "proposals.h"
#include "interface.h"
#ifdef __linux__
#  include <unistd.h>
#  include <filesystem>
#endif

#include <util/exit_codes.h>
#include <util/namespace.h>
#include <util/parse_options.h>
#include <util/symbol_table.h>

#include <ebmc/ebmc_error.h>
#include <verilog/top_level_modules.h>
#include <verilog/verilog_ebmc_language.h>
#include <verilog/verilog_rtl.h>
#include <verilog/verilog_typecheck_base.h>

#include <iostream>
#include <set>

namespace
{
// Build a display-only view. Keep the whole elaborated design for proposals.
verilog_rtlt display_scope(const verilog_rtlt &rtl, const std::string &prefix)
{
  const auto inside = [&](const irep_idt &id)
  { return id2string(id).compare(0, prefix.size(), prefix) == 0; };
  verilog_rtlt view;
  for(const auto &entry : rtl.identifier_map)
    if(inside(entry.first))
      view.identifier_map.insert(entry);
  for(const auto &entry : rtl.initial_values)
    if(inside(entry.first))
      view.initial_values.insert(entry);
  for(const auto &property : rtl.properties)
    if(inside(property.identifier))
      view.properties.push_back(property);
  return view;
}

class vrs_frontendt : public verilog_ebmc_languaget
{
public:
  using verilog_ebmc_languaget::verilog_ebmc_languaget;

  void process(bool proposing)
  {
    auto trees = parse();
    auto symbols = elaborate_compilation_units(trees);
    const auto tops = top_level_modules(trees, cmdline);
    elaborate_module_hierarchy(trees, tops, symbols);

    // In a mixed .v/.sv design use the standard of the top's source file.
    const auto module = verilog_module_symbol(tops.front());
    for(const auto &tree : trees)
    {
      std::set<std::string> modules;
      tree.modules_provided(modules);
      if(modules.count(id2string(module)) == 0)
        continue;

      const auto top = id2string(tops.front());
      const auto target =
        cmdline.isset("target") ? cmdline.get_value("target") : top;
      const auto path =
        id2string(verilog_root_module_identifier()) + "." + target;
      if(target != top)
      {
        const auto *instance = symbols.lookup(path);
        if(
          target.find(top + ".") != 0 || !instance ||
          instance->type.id() != ID_verilog_module_instance)
          throw ebmc_errort{} << "Unknown module instance '" << target
                              << "' under top '" << top << "'";
      }
      auto rtl = verilog_rtl(symbols, module, tree.standard, message_handler);
      if(cmdline.isset("interface"))
      {
        vrs::interface(
          top,
          symbols,
          rtl,
          to_verilog_module_source(*tree.item_map.at(tops.front())));
        return;
      }
      if(proposing)
      {
        vrs::propose(
          cmdline,
          rtl,
          symbols,
          to_verilog_module_source(*tree.item_map.at(tops.front())));
        return;
      }
      std::cout << "Top " << tops.front() << '\n';
      if(cmdline.isset("target"))
        std::cout << "Target " << target << '\n';
      if(target != top)
        rtl = display_scope(rtl, path + ".");
      std::size_t registers = 0;
      for(const auto &entry : rtl.identifier_map)
        for(const auto &slice : entry.second)
          if(slice.second.is_state_holding())
          {
            ++registers;
            std::cout << "Register " << entry.first << '[' << slice.first.higher
                      << ':' << slice.first.lower << "]\n";
          }
      std::cout << "Register slices " << registers << "\nProperties "
                << rtl.properties.size() << '\n';
      if(cmdline.isset("dump-rtl"))
        rtl.output(namespacet(symbols), std::cout);
      return;
    }
    throw ebmc_errort{} << "Missing source for " << module;
  }
};

class vrs_optionst : public parse_options_baset
{
public:
  vrs_optionst(int argc, const char **argv)
    : parse_options_baset(
        "(edit):(transform):(assume):(candidate):(trace):(response):"
        "(interface)(top):(target):(dump-rtl)(systemverilog)I:D:",
        argc,
        argv,
        "VRS")
  {
  }

  void help() override
  {
    std::cout
      << "Usage: vrs inspect --top MODULE [options] FILE...\n"
      << "       vrs verify --help | vrs optimize --help\n"
      << "  --interface      Print top ports and state cost as JSON\n"
      << "       vrs modules\n"
      << "       vrs propose --transform NAME --top MODULE FILE...\n"
      << "       vrs propose --assume NAME --candidate FILE "
         "--top MODULE FILE...\n"
      << "  --target PATH    Instance path including top (default: top)\n"
      << "  --response FILE  Offline model reply for propose\n"
      << "  --trace FILE     Optional counterexample for --assume\n"
      << "  -I DIR           Add an include directory\n"
      << "  -D NAME[=VALUE]  Define a macro\n"
      << "  --systemverilog  Force SystemVerilog input\n"
      << "  --dump-rtl       Print EBMC's elaborated RTL\n";
  }

  int doit() override
  {
    const auto &args = cmdline.args;
    const bool transform = cmdline.isset("transform");
    const bool assume = cmdline.isset("assume");
    const bool extra = transform || assume || cmdline.isset("response") ||
                       cmdline.isset("candidate") || cmdline.isset("trace");
    if(
      args.size() == 1 && args.front() == "modules" && !extra &&
      !cmdline.isset("top") && !cmdline.isset("target"))
    {
      vrs::list_modules();
      return 0;
    }
    const bool proposing = !args.empty() && args.front() == "propose";
    if(
      (cmdline.isset("interface") &&
       (proposing || cmdline.isset("target") || cmdline.isset("dump-rtl"))) ||
      args.size() < 2 || cmdline.get_values("target").size() > 1 ||
      cmdline.get_values("top").size() != 1 ||
      (proposing ? (transform == assume || cmdline.isset("dump-rtl") ||
                    assume != cmdline.isset("candidate") ||
                    (transform && cmdline.isset("trace")))
                 : (args.front() != "inspect" || extra)))
    {
      help();
      return CPROVER_EXIT_USAGE_ERROR;
    }
    cmdline.args.erase(cmdline.args.begin());
    ui_message_handler.set_verbosity(messaget::M_WARNING);
    try
    {
      vrs_frontendt(cmdline, ui_message_handler).process(proposing);
      return 0;
    }
    catch(const ebmc_errort &error)
    {
      if(!error.what().empty())
      {
        log.error().source_location = error.location();
        log.error() << error.what() << messaget::eom;
      }
      return error.exit_code().value_or(CPROVER_EXIT_EXCEPTION);
    }
  }
};
} // namespace

int run_native(int, const char **);
int run_frontend(int argc, const char **argv)
{
  return vrs_optionst(argc, argv).main();
}
int main(int argc, const char **argv)
{
  if(
    argc > 1 &&
    (std::string(argv[1]) == "verify" || std::string(argv[1]) == "optimize"))
    return run_native(argc, argv);
  return run_frontend(argc, argv);
}
