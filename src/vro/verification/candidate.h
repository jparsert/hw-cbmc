#ifndef CPROVER_VRO_CANDIDATE_H
#define CPROVER_VRO_CANDIDATE_H
#include "../optimization.h"

namespace vro
{
// A trial has no effect on the parent until it returns two complete proofs.
bool verify_candidate(
  unsigned milliseconds,
  trialt &,
  std::ostream &,
  const std::function<bool()> &);
} // namespace vro
#endif
