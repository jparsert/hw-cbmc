/*******************************************************************\

Module: VRO synchronous equivalence product

\*******************************************************************/

#ifndef CPROVER_VRO_PRODUCT_H
#define CPROVER_VRO_PRODUCT_H

#include <ebmc/transition_system.h>
#include <set>

namespace vro
{
struct productt
{
  productt() = default;
  productt(const productt &) = delete;
  productt &operator=(const productt &) = delete;
  productt(productt &&) = default;

  transition_systemt system;
  exprt output_agreement;
  exprt state_agreement;
};

void validate_predicate(const transition_systemt &, const exprt &);

/// Share top-level inputs and corresponding named per-frame choices in
/// variants of one elaboration. Pair free initial state by identifier.
/// Resized storage must be independently initialised on both sides.
productt build_product(
  const transition_systemt &,
  const transition_systemt &,
  const exprt &input_condition,
  const std::set<irep_idt> &divergent = {});
} // namespace vro

#endif
