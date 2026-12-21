#ifndef CPROVER_VRS_INTERFACE_H
#define CPROVER_VRS_INTERFACE_H

class symbol_tablet;
class verilog_rtlt;
class verilog_module_sourcet;
#include <string>

namespace vrs
{
void interface(
  const std::string &,
  const symbol_tablet &,
  const verilog_rtlt &,
  const verilog_module_sourcet &);
}
#endif
