#ifndef CPROVER_VRO_CONTRACTS_H
#define CPROVER_VRO_CONTRACTS_H

#include "interface.h"
#include "operand_query.h"

#include "verification/context.h"
#include "verification/induction.h"

namespace vro
{
// A clause is a combinational predicate on the selected instance's inputs,
// interpreted as an invariant. The expression is bound to this elaboration.
struct clauset
{
  std::string kind, description;
  exprt predicate;
};

using contractt = std::vector<clauset>;

struct obligationt
{
  clauset clause;
  std::string status;
  std::size_t depth;
  std::optional<std::size_t> activation_frame = {};
  std::optional<std::size_t> failing_frame = {};
  std::vector<attemptt> attempts = {};
  std::string sample_source = {}, sample_value = {};
};

json_objectt obligation_json(const obligationt &);

class contract_checkert
{
public:
  contract_checkert(
    const transition_systemt &system,
    componentt component,
    inductiont induction,
    ebmc_solver_factoryt factory,
    message_handlert &ui)
    : system(system),
      component(std::move(component)),
      induction(induction),
      factory(std::move(factory)),
      ui(ui)
  {
  }

  clauset parse(const std::string &) const;
  int report(
    const std::vector<std::string> &audit,
    const std::string &goal,
    const irep_idt &target,
    unsigned width,
    std::ostream &) const;
  std::vector<obligationt> discover() const;
  std::optional<operand_factt> infer_operand(
    const exprt &guard,
    const symbol_exprt &operand,
    std::vector<obligationt> &checks) const;
  // Candidate-specific parent invariants, never environmental assumptions.
  obligationt prove_candidate(
    const clauset &clause, std::optional<trans_tracet> *trace = nullptr) const
  {
    return check(clause, trace);
  }
  std::optional<exprt> sample_outside(
    const exprt &operand, const exprt &claim, std::size_t frame) const;
  bool sufficient(const contractt &, const exprt &) const;
  contractt minimize(contractt, const exprt &) const;

private:
  const transition_systemt &system;
  componentt component;
  inductiont induction;
  ebmc_solver_factoryt factory;
  message_handlert &ui;

  obligationt
  check(const clauset &, std::optional<trans_tracet> *witness = nullptr) const;
  bool satisfiable(const exprt &) const;
};
} // namespace vro
#endif
