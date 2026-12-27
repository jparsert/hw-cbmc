/*******************************************************************\

Module: Immutable VRO view of an elaborated EBMC design

\*******************************************************************/

#ifndef CPROVER_VRO_DESIGN_H
#define CPROVER_VRO_DESIGN_H

#include <ebmc/transition_system.h>
#include <trans-word-level/word_level_trans.h>

namespace vro
{
/// Borrow the original for the lifetime of the analysis. Keep the namespace
/// alive as long as EBMC's word-level index, which stores it by reference.
class designt
{
public:
  explicit designt(const transition_systemt &);
  designt(transition_systemt &&) = delete;
  designt(const designt &) = delete;
  designt &operator=(const designt &) = delete;

  const transition_systemt &system;
  const namespacet ns;
  const exprt *update(const symbol_exprt &) const;

  const word_level_transt &updates() const
  {
    return functions;
  }

  // Whole-symbol equalities only. Leave other constraints in the original IR.
  using equationst = std::vector<equal_exprt>;
  const equationst &wire_equations() const
  {
    return wires;
  }

private:
  equationst wires;
  void index_equations(const exprt &);
  word_level_transt functions;
};
} // namespace vro

#endif
