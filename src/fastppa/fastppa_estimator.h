/*******************************************************************\

Module: FastPPA Estimator

Author: Kiro

\*******************************************************************/

#ifndef CPROVER_FASTPPA_FASTPPA_ESTIMATOR_H
#define CPROVER_FASTPPA_FASTPPA_ESTIMATOR_H

class cmdlinet;
class message_handlert;

// Full precision results for callers comparing closely matched designs.
struct fastppa_resultt
{
  double area_um2, delay_ps, power_mw, slack_ps, effective_toggle;
};

int run_fastppa_estimation(
  const cmdlinet &,
  message_handlert &,
  fastppa_resultt *metrics = nullptr);

#endif // CPROVER_FASTPPA_FASTPPA_ESTIMATOR_H
