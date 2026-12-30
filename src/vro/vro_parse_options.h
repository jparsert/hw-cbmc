/*******************************************************************\

Module: Verified RTL Optimisation command line

\*******************************************************************/

#ifndef CPROVER_VRO_PARSE_OPTIONS_H
#define CPROVER_VRO_PARSE_OPTIONS_H

#include <util/parse_options.h>
#include <util/ui_message.h>

class vro_parse_optionst : public parse_options_baset
{
public:
  vro_parse_optionst(int argc, const char **argv)
    : parse_options_baset(
        "(export-dir):(export-clock):(audit):(discover)(goal):(result-file):(stats-file):(candidate-ms):(share)(no-compositional)(domain-limit):(payload-depth):(branch-limit):(no-observability)(no-sequential)(no-cegis)"
        "(arithmetic):(range-search):(estimate)(process):(narrow)(optimise)(objective):(width):(validate):"
        "(check)(replace):(assume):(roots)(opportunities)(catalogue)(instances)(target-instance):("
        "depth):(max-"
        "depth):(trace)"
        "(version)(verbosity):(inspect)(target):(json)(show-trans)"
        "(show-module-hierarchy)(show-rtl)(show-modules)"
        "(top):(systemverilog)I:D:l:y:(libext):(warn-implicit-nets)",
        argc,
        argv,
        "vro"),
      ui(cmdline, "vro")
  {
  }

  int doit() override;
  void help() override;

private:
  void register_languages() override;
  ui_message_handlert ui;
};

#endif
