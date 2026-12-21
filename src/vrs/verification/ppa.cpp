#include <util/config.h>

#include <ebmc/ebmc_error.h>
#include <fastppa/fastppa_estimator.h>
#include <fastppa/fastppa_parse_options.h>

#include "native.h"

#include <cmath>
#include <iostream>

int run_ppa(int argc, const char **argv)
{
  cmdlinet options;
  if(options.parse(argc, argv, FASTPPA_OPTIONS) || config.set(options))
    return 2;
  stream_message_handlert messages(std::cout);
  messages.set_verbosity(messaget::M_STATUS);
  fastppa_resultt metrics{};
  try
  {
    if(run_fastppa_estimation(options, messages, &metrics))
      return 2;
  }
  catch(const ebmc_errort &e)
  {
    std::cerr << e.what() << '\n';
    return 2;
  }
  for(auto value :
      {metrics.area_um2,
       metrics.delay_ps,
       metrics.power_mw,
       metrics.slack_ps,
       metrics.effective_toggle})
    if(!std::isfinite(value))
      return 2;
  if(metrics.area_um2 < 0 || metrics.delay_ps < 0 || metrics.power_mw < 0)
    return 2;
  native::object result = {
    {"area_um2", metrics.area_um2},
    {"delay_ps", metrics.delay_ps},
    {"power_mw", metrics.power_mw},
    {"slack_ps", metrics.slack_ps},
    {"effective_toggle", metrics.effective_toggle}};
  native::write("metrics.json", native::j::serialize(result) + "\n");
  return 0;
}
