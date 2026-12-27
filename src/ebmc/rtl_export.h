#ifndef CPROVER_EBMC_RTL_EXPORT_H
#define CPROVER_EBMC_RTL_EXPORT_H

#include "transition_system.h"

#include <map>

struct rtl_exportt
{
  std::string text;
  std::string clock;
  // State identifier -> clock, reset edge and asynchronous value.
  std::map<irep_idt, std::string> events;
  std::map<irep_idt, irep_idt> origins;
  std::map<irep_idt, std::string> names;
};

/// Flat two-state RTL. An empty clock requests inference from event controls.
rtl_exportt export_rtl(const transition_systemt &, const std::string &clock);
#endif
