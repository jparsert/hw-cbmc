/*******************************************************************\

Module: Verified RTL Optimisation command line

\*******************************************************************/

#include "vro_parse_options.h"

#include <util/config.h>
#include <util/exit_codes.h>
#include <util/string2int.h>

#include <ebmc/ebmc_error.h>
#include <ebmc/ebmc_version.h>
#include <langapi/mode.h>
#include <verilog/verilog_ebmc_language.h>
#include <verilog/top_level_modules.h>
#include <verilog/verilog_language.h>

#include "cost.h"
#include "export.h"
#include "contracts.h"
#include "hierarchy.h"
#include "interface.h"
#include "optimization.h"
#include "inspect.h"

#include "transformation.h"
#include "variant.h"
#include "verification/equivalence.h"

#include <chrono>
#include <iostream>

void vro_parse_optionst::register_languages()
{
  register_language(new_verilog_language);
}

static exprt parse_expression(
  const transition_systemt &system,
  const std::string &text,
  message_handlert &ui)
{
  const namespacet ns(system.symbol_table);
  exprt expr;
  verilog_languaget language;
  if(
    language.to_expr(text, id2string(system.main_symbol->module), expr, ns, ui))
    throw ebmc_errort() << "Invalid Verilog expression";
  return expr;
}

static int validate(
  const transition_systemt &system,
  const cmdlinet &cmd,
  vro::inductiont induction,
  message_handlert &ui)
{
  exprt::operandst predicates;
  for(const auto &text : cmd.get_values("validate"))
  {
    auto claim = parse_expression(system, text, ui);
    if(claim.type().id() != ID_bool)
      throw ebmc_errort() << "Expected a Boolean context predicate";
    predicates.push_back(std::move(claim));
  }
  const auto condition = conjunction(predicates);
  const auto factory = ebmc_solver_factory(cmd);
  const auto result = induction.run(
    "context",
    std::cout,
    [&](auto depth)
    { return vro::validate_context(system, condition, depth, factory, ui); });
  const bool refuted = result.is_refuted() || result.is_refuted_with_bound();
  std::cout << "Context: "
            << (result.is_proved() ? "GUARANTEED"
                : refuted          ? "REFUTED"
                                   : "UNKNOWN")
            << '\n';
  if(cmd.isset("trace"))
    vro::show_witness(result, system, ui);
  if(result.is_proved())
    std::cout << "Consistent and realizable without further restrictions\n";
  else
  {
    std::cout << "Full observation, all top inputs controllable: ";
    switch(vro::viability(system, condition, induction.limit, factory, ui))
    {
    case vro::viabilityt::INCONSISTENT:
      std::cout << "INCONSISTENT (no legal initial sample)\n";
      break;
    case vro::viabilityt::REALIZABLE:
      std::cout << "REALIZABLE\n";
      break;
    case vro::viabilityt::UNREALIZABLE:
      std::cout << "UNREALIZABLE\n";
      break;
    case vro::viabilityt::INTERNAL_CHOICES:
      std::cout << "UNKNOWN (uncontrolled internal choices)\n";
      break;
    case vro::viabilityt::UNKNOWN:
      std::cout << "UNKNOWN (bounded prefix only)\n";
      break;
    }
  }
  return result.is_proved() ? 0 : refuted ? 10 : 11;
}

static int check(
  const transition_systemt &reference,
  const cmdlinet &cmdline,
  vro::inductiont induction,
  const technology_dbt &tech,
  message_handlert &ui)
{
  auto parse = [&](const char *option)
  { return parse_expression(reference, cmdline.get_value(option), ui); };
  const auto candidate = [&]()
  {
    if(!cmdline.isset("replace"))
      return vro::clone_design(reference);
    const irep_idt target = cmdline.get_value("target");
    return vro::apply_replacement(
      reference,
      {target, {}, vro::definition(reference, target), parse("replace")});
  }();
  const exprt guard = cmdline.isset("assume") ? parse("assume") : true_exprt();
  const auto product = vro::build_product(reference, candidate, guard);
  auto result = induction.run(
    "equivalence",
    std::cout,
    [&](auto depth)
    {
      return vro::check_equivalence(
        product, depth, ebmc_solver_factory(cmdline), ui);
    });
  std::cout << "VRO model equivalence (all outputs, equal initial state, "
            << (cmdline.isset("assume") ? "conditional" : "unconditional")
            << "): " << result.status_as_string() << '\n';
  if(cmdline.isset("trace"))
    vro::show_witness(result, product.system, ui);
  if(cmdline.isset("estimate"))
  {
    vro::print_cost("Original", vro::cost(reference, tech), std::cout);
    vro::print_cost("Candidate", vro::cost(candidate, tech), std::cout);
  }
  if(result.is_proved())
    return 0;
  return result.is_refuted() || result.is_refuted_with_bound() ? 10 : 11;
}

int vro_parse_optionst::doit()
{
  const auto start = std::chrono::steady_clock::now();
  if(cmdline.isset("version"))
  {
    std::cout << "vro (EBMC " << EBMC_VERSION << ")\n";
    return 0;
  }
  unsigned views = 0;
  for(auto name :
      {"roots", "opportunities",
       "catalogue",
       "instances",
       "show-rtl",
       "show-trans",
       "show-modules",
       "show-module-hierarchy"})
    views += cmdline.isset(name);
  const bool checking = cmdline.isset("check");
  const bool validating = cmdline.isset("validate");
  const bool guided = cmdline.isset("optimise");
  const bool optimizing = guided || cmdline.isset("narrow");
  const bool estimating = cmdline.isset("estimate");
  const bool contracts = cmdline.isset("audit") || cmdline.isset("discover");
  const bool proof = checking || validating || optimizing || contracts;
  const bool inspect = cmdline.isset("inspect") || cmdline.isset("json");
  if(
    (cmdline.isset("share") && (!guided || cmdline.isset("target") ||
      cmdline.isset("width") || cmdline.isset("no-cegis"))) ||
    ((!optimizing && (cmdline.isset("candidate-ms") || cmdline.isset("no-compositional"))) ||
      cmdline.get_values("candidate-ms").size()>1) ||
    (cmdline.isset("export-dir") &&
     (!optimizing || cmdline.get_values("export-dir").size() != 1 ||
      cmdline.get_value("export-dir").empty())) ||
    (cmdline.isset("export-clock") &&
     (!cmdline.isset("export-dir") || cmdline.get_values("export-clock").size() != 1)) ||
    (cmdline.isset("arithmetic") &&
     (!optimizing || cmdline.get_values("arithmetic").size() != 1)) ||
    (cmdline.isset("range-search") &&
     (!optimizing || cmdline.get_values("range-search").size() != 1)) ||
    ((cmdline.isset("no-observability") || cmdline.isset("no-sequential") ||
      cmdline.isset("no-cegis")) && !guided) ||
    ((!guided && (cmdline.isset("domain-limit") || cmdline.isset("payload-depth"))) ||
     cmdline.get_values("domain-limit").size()>1 || cmdline.get_values("payload-depth").size()>1) ||
    (cmdline.isset("branch-limit") &&
     (!guided || cmdline.get_values("branch-limit").size() != 1)) ||
    (cmdline.isset("stats-file") &&
     (!optimizing || cmdline.get_values("stats-file").size() != 1 ||
      cmdline.get_value("stats-file").empty() ||
      cmdline.get_value("stats-file") == cmdline.get_value("result-file"))) ||
    (cmdline.isset("result-file") &&
     (!optimizing || cmdline.get_values("result-file").size() != 1 ||
      cmdline.get_value("result-file").empty())) ||
    (guided && cmdline.isset("narrow")) ||
    checking + validating + optimizing + contracts > 1 ||
    (contracts && (!cmdline.isset("target-instance") || estimating ||
                   cmdline.isset("trace"))) ||
    (cmdline.isset("audit") && cmdline.isset("discover")) ||
    (contracts && (cmdline.isset("target") != cmdline.isset("width") ||
                   (cmdline.isset("target") && cmdline.isset("goal")))) ||
    (cmdline.isset("goal") &&
     (!contracts || cmdline.get_value("goal").empty() ||
      cmdline.get_values("goal").size() != 1)) ||
    (cmdline.isset("target-instance") &&
     ((!optimizing && !contracts) || (optimizing && !guided && cmdline.isset("target")) ||
      cmdline.get_value("target-instance").empty())) ||
    cmdline.get_values("target-instance").size() > 1 ||
    cmdline.get_values("max-depth").size() > 1 ||
    (!proof && cmdline.isset("max-depth")) ||
    ((proof || estimating) &&
     (inspect || (views && !(optimizing && cmdline.isset("show-trans"))))) ||
    (checking && cmdline.isset("target") != cmdline.isset("replace")) ||
    (!checking && (cmdline.isset("replace") || cmdline.isset("assume"))) ||
    (!proof && (cmdline.isset("depth") || cmdline.isset("trace"))) ||
    (!optimizing && !contracts && cmdline.isset("width")) ||
    (!optimizing && cmdline.isset("objective")) ||
    cmdline.get_values("objective").size() > 1 ||
    (!optimizing && !estimating && cmdline.isset("process")) ||
    (validating && (estimating || cmdline.isset("target"))) ||
    (!proof && estimating && cmdline.isset("target")) ||
    cmdline.get_values("width").size() > 1 ||
    cmdline.get_values("process").size() > 1 ||
    cmdline.get_values("depth").size() > 1 ||
    cmdline.get_values("replace").size() > 1 ||
    cmdline.get_values("assume").size() > 1 || cmdline.args.empty() ||
    views > 1 ||
    (views && (cmdline.isset("inspect") || (cmdline.isset("json") && !cmdline.isset("opportunities")) ||
               (!optimizing && cmdline.isset("target")))) ||
    (cmdline.isset("target") && cmdline.get_value("target").empty()) ||
    cmdline.get_values("target").size() > 1 || config.set(cmdline))
  {
    usage_error();
    return CPROVER_EXIT_USAGE_ERROR;
  }
  unsigned verbosity = messaget::M_WARNING;
  if(cmdline.isset("verbosity"))
  {
    auto level = string2optional<unsigned>(cmdline.get_value("verbosity"));
    if(!level || *level > 10)
    {
      std::cerr << "Expected --verbosity in 0..10\n";
      return CPROVER_EXIT_USAGE_ERROR;
    }
    verbosity = *level;
  }
  // Keep status messages out of machine-readable stdout.
  ui.set_verbosity(
    (contracts || cmdline.isset("opportunities") || cmdline.isset("roots") || cmdline.isset("json") || cmdline.isset("catalogue") ||
     cmdline.isset("instances")) &&
        verbosity > messaget::M_WARNING
      ? messaget::M_WARNING
      : verbosity);
  register_languages();
  try
  {
    verilog_ebmc_languaget frontend(cmdline, ui);
    if(cmdline.isset("roots"))
    {
      json_arrayt roots;
      for(const auto &root : top_level_modules(frontend.parse(), cmdline))
        roots.push_back(json_stringt(id2string(root)));
      std::cout << roots << std::endl;
      return 0;
    }
    const auto system = frontend.transition_system();
    if(!system)
      return views && !cmdline.isset("show-trans") ? 0 : 1;
    if(cmdline.isset("opportunities"))
    {
      vro::opportunities(vro::designt(*system), std::cout);
      return 0;
    }
    if(cmdline.isset("catalogue"))
    {
      std::cout << vro::catalogue(*system) << std::endl;
      return 0;
    }
    if(cmdline.isset("instances"))
    {
      vro::print_instances(*system, std::cout);
      return 0;
    }
    if(proof || estimating)
    {
      auto depth = cmdline.isset("depth")
                     ? string2optional<unsigned>(cmdline.get_value("depth"))
                     : std::optional<unsigned>(1);
      if(!depth || !*depth)
        throw ebmc_errort() << "Expected positive induction depth";
      auto limit = cmdline.isset("max-depth")
                     ? string2optional<unsigned>(cmdline.get_value("max-depth"))
                     : std::optional<unsigned>(
                         optimizing && !cmdline.isset("depth") ? 8 : *depth);
      if(!limit || *limit < *depth)
        throw ebmc_errort() << "Expected --max-depth >= --depth";
      const vro::inductiont induction{*depth, *limit};
      if(contracts)
      {
        const auto instance =
          vro::resolve_instance(*system, cmdline.get_value("target-instance"));
        const vro::contract_checkert checker(
          *system,
          vro::bind_component(*system, instance),
          induction,
          ebmc_solver_factory(cmdline),
          ui);
        const auto &audit = cmdline.get_values("audit");
        unsigned width = 0;
        if(cmdline.isset("width"))
        {
          width =
            string2optional<unsigned>(cmdline.get_value("width")).value_or(0);
          if(!width)
            throw ebmc_errort() << "Expected a positive --width";
        }
        return checker.report(
          {audit.begin(), audit.end()},
          cmdline.get_value("goal"),
          cmdline.get_value("target"),
          width,
          std::cout);
      }
      if(validating)
        return validate(*system, cmdline, induction, ui);
      const std::string process =
        cmdline.isset("process") ? cmdline.get_value("process") : "45nm";
      const technology_dbt tech(process);
      if(estimating || optimizing)
        std::cout << "FastPPA process: " << process << '\n';
      if(checking)
        return check(*system, cmdline, induction, tech, ui);
      if(optimizing)
      {
        vro::optimization_optionst options;
        if(cmdline.isset("range-search"))
        {
          options.range_search = cmdline.get_value("range-search");
          const auto &mode = options.range_search;
          if(mode != "baseline" && mode != "direct" && mode != "adaptive" &&
             mode != "cached")
            throw ebmc_errort() << "Invalid range search mode";
        }
        if(cmdline.isset("arithmetic"))
        {
          options.arithmetic = cmdline.get_value("arithmetic");
          const auto &mode = options.arithmetic;
          if(mode != "results" && mode != "operands" && mode != "both")
            throw ebmc_errort() << "Expected --arithmetic results, operands or both";
          if(mode != "results" && !cmdline.isset("range-search"))
            options.range_search = "cached";
          if(mode != "results" && options.range_search == "baseline")
            throw ebmc_errort() << "Operand narrowing needs direct, adaptive or cached search";
        }
        options.sequential = guided && !cmdline.isset("no-sequential");
        options.cegis = guided && !cmdline.isset("no-cegis");
        options.observability = guided && !cmdline.isset("no-observability");
        auto budget = [&](const char *name, unsigned &value, bool positive) {
          if(!cmdline.isset(name))
            return;
          const auto raw = cmdline.get_value(name);
          const auto n = string2optional<unsigned>(raw);
          if(!n || raw.empty() || raw.front() == '-' || (positive && !*n))
            throw ebmc_errort() << "Invalid budget --" << name;
          value = *n;
        };
        budget("candidate-ms",options.candidate_ms,false);
        options.share = cmdline.isset("share");
        options.compositional = !cmdline.isset("no-compositional");
        budget("domain-limit", options.domain_limit, false);
        budget("payload-depth", options.payload_depth, true);
        if(cmdline.isset("branch-limit"))
        {
          const auto limit =
            string2optional<unsigned>(cmdline.get_value("branch-limit"));
          if(!limit || cmdline.get_value("branch-limit").front() == '-')
            throw ebmc_errort() << "Expected nonnegative --branch-limit";
          options.branch_limit = *limit;
        }
        options.target = cmdline.get_value("target");
        options.trace = cmdline.isset("trace");
        options.induction = induction;
        options.instance = cmdline.get_value("target-instance");
        if(guided && options.instance.empty())
        {
          for(const auto &node : vro::hierarchy(*system))
            if(node.parent.empty())
            {
              if(!options.instance.empty())
                throw ebmc_errort() << "Multiple roots, specify --target-instance";
              options.instance = node.path;
            }
        }
        if(guided && !options.target.empty() && !system->symbol_table.lookup(options.target))
        {
          irep_idt match;
          for(const auto &entry : system->symbol_table.symbols)
            if(entry.second.display_name() == options.target)
            {
              if(!match.empty())
                throw ebmc_errort() << "Ambiguous target, use exact ID: " << options.target;
              match = entry.first;
            }
          if(!match.empty())
            options.target = match;
        }
        if(cmdline.isset("objective"))
        {
          const auto &objective = cmdline.get_value("objective");
          if(objective == "power")
            options.objective = vro::objectivet::POWER;
          else if(objective != "performance")
            throw ebmc_errort() << "Expected --objective performance or power";
        }
        if(cmdline.isset("width"))
        {
          options.width = string2optional<unsigned>(cmdline.get_value("width"));
          if(!options.width || !*options.width)
            throw ebmc_errort() << "Expected a positive --width";
        }
        const auto factory = ebmc_solver_factory(cmdline);
        auto result = guided ? vro::optimize_properties(
                                 *system, options, factory, tech, ui, std::cout)
                             : vro::optimize(
                                 *system,
                                 vro::arithmetic_narrowingt{},
                                 options,
                                 factory,
                                 tech,
                                 ui,
                                 std::cout);
        // Preserve research measurements even if a subsequent RTL export fails.
        if(cmdline.isset("stats-file"))
          vro::write_result(
            cmdline.get_value("stats-file"), result, options, process,
            std::chrono::duration<double>(
              std::chrono::steady_clock::now() - start).count());
        if(cmdline.isset("export-dir"))
        {
          vro::export_pair(*system, result.model, cmdline.get_value("export-dir"),
                           cmdline.get_value("export-clock"), factory, ui);
          std::cout << "RTL round-trip equivalence: PROVED (original and optimized)\n";
        }
        if(cmdline.isset("result-file"))
        {
          const std::chrono::duration<double> elapsed =
            std::chrono::steady_clock::now() - start;
          vro::write_result(
            cmdline.get_value("result-file"),
            result,
            options,
            process,
            elapsed.count());
        }
        if(cmdline.isset("show-trans"))
          result.model.output(std::cout);
        return result.accepted.empty() && result.inconclusive ? 11 : 0;
      }
      vro::print_cost("Original", vro::cost(*system, tech), std::cout);
      return 0;
    }
    if(cmdline.isset("show-trans"))
      system->output(std::cout);
    else
    {
      const vro::designt design(*system);
      const auto report = vro::inspect(design, cmdline.get_value("target"));
      vro::print(report, cmdline.isset("json"), std::cout);
    }
    return 0;
  }
  catch(const ebmc_errort &error)
  {
    if(!error.what().empty())
    {
      messaget message(ui);
      message.error().source_location = error.location();
      message.error() << error.what() << messaget::eom;
    }
    return error.exit_code().value_or(CPROVER_EXIT_EXCEPTION);
  }
}

void vro_parse_optionst::help()
{
  std::cout
    << "VRO - Verified RTL Optimisation\n"
       "Usage: vro [options] file.sv ...\n"
       "  --top MODULE             select top module\n"
       "  --estimate               FastPPA costs, alone or with --check\n"
       "  --process NODE           FastPPA technology (default 45nm)\n"
       "  --validate E             prove a context predicate (repeat for "
       "conjunction)\n"
       "  --export-dir DIR         prove and write original.v and optimized.v\n"
       "  --export-clock INPUT     positive sample clock for sequential export\n"
       "  --arithmetic MODE        results (default), operands or both\n"
       "  --range-search MODE      baseline (default), direct, adaptive or cached\n"
       "  --optimise               use proved input facts to simplify control\n"
       "                           and narrow arithmetic (default scope: whole top)\n"
       "  --narrow                 verify and rank arithmetic width "
       "reductions\n"
       "  --no-sequential          disable relational register search\n"
       "  --no-cegis               disable arithmetic replacement synthesis\n"
       "  --no-observability       disable observable mux fallback\n"
       "  --candidate-ms N         verification wall budget per edit (30000, 0 unlimited)\n"
       "  --share                  search guarded arithmetic pairs with --optimise\n"
       "  --no-compositional       always use the full equivalence product\n"
       "  --domain-limit N         operand searches per kind (products, shifts, default 8)\n"
       "  --payload-depth K        isolated register proof cap (default 2)\n"
       "  --branch-limit N         mux or sharing proof budget (default 32, 0 disables)\n"
       "  --stats-file FILE        save JSON proof and cost log before export\n"
       "  --result-file FILE       write optimisation results as JSON\n"
       "  --objective NAME         performance (default) or power (1 GHz, 10% "
       "base toggle)\n"
       "  --width N                try an exact width instead of adaptive "
       "trials\n"
       "  --check                  check an independent variant (default "
       "identity)\n"
       "  --target ID --replace E  replace a whole RHS with a typed Verilog "
       "expression\n"
       "  --assume E               Boolean top-level input condition at every "
       "step\n"
       "  --catalogue              list instances, constants and typed ports "
       "as JSON\n"
       "  --discover               prove input predicates for "
       "--target-instance\n"
       "  --audit E                audit an input contract (repeat for "
       "conjunction)\n"
       "  --goal E                 derive sufficient clauses for an input "
       "property\n"
       "  --roots                  list candidate tops from parsed inputs as JSON\n"
       "  --opportunities          JSON operation inventory without proof\n"
       "  --instances              list elaborated instances as JSON\n"
       "  --target-instance PATH   optimise only this subtree under --top\n"
       "  --max-depth K            double inconclusive depths up to K "
       "(optimisation "
       "defaults to 1..8, explicit --depth fixes K)\n"
       "  --depth K --trace        induction depth (default 1), print witness "
       "if found\n"
       "  --inspect                inspect elaborated design (default)\n"
       "  --target ID              focus on one exact state or wire ID\n"
       "  --json                   emit inspection JSON on stdout\n"
       "  --show-modules           list parsed modules\n"
       "  --show-module-hierarchy  display elaborated hierarchy\n"
       "  --show-rtl               show EBMC RTL before lowering\n"
       "  --show-trans             show word-level transition system\n"
       "  -I DIR  -D NAME[=VALUE]  include directory and define\n"
       "  -l FILE -y DIR --libext EXT  library inputs\n"
       "  --systemverilog --warn-implicit-nets\n"
       "  --verbosity N --version --help\n";
}
