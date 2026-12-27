/*******************************************************************\

Module: Verified RTL Optimisation

\*******************************************************************/

#include "vro_parse_options.h"

int main(int argc, const char **argv)
{
  vro_parse_optionst options(argc, argv);
  return options.main();
}
