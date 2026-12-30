/*******************************************************************\

Module: VRO optimisation proposals and verification

\*******************************************************************/

#ifndef CPROVER_VRO_OPTIMIZATION_H
#define CPROVER_VRO_OPTIMIZATION_H

#include "contracts.h"
#include "cost.h"
#include "design.h"
#include "observability.h"
#include "verification/induction.h"
#include "verification/context.h"

#include <fastppa/technology_db.h>
#include <functional>

namespace vro
{
struct operand_sitet
{
  irep_idt target, operation;
  exprt guard;
  std::vector<std::size_t> path;
  std::size_t original, left, right, intermediate;
  bool signed_operands;
  bool literal_only = false;
};

struct sharingt
{
  irep_idt other, wire;
  exprt expected, replacement, unit, controller;
  std::string architecture;
};

struct proposalt
{
  irep_idt method;
  irep_idt target;
  std::size_t old_width, new_width;
  exprt expected, replacement;
  exprt condition;
  bool resize;
  std::vector<std::string> support = {};
  std::optional<std::size_t> operand_site = {};
  std::optional<std::size_t> branch_query = {};
  std::optional<sharingt> sharing = {};
};

using target_filtert = std::function<bool(const irep_idt &)>;

// An optional direct search on the immutable parent. Each optimiser
// supplies its own scope, excluding e.g. incoming port bindings.
using range_findert =
  std::function<std::vector<proposalt>(const target_filtert &)>;

class optimizert
{
public:
  virtual ~optimizert() = default;
  virtual std::vector<proposalt> discover(
    const designt &,
    const target_filtert &,
    std::optional<unsigned>,
    const range_findert & = {}) const = 0;
};

class arithmetic_narrowingt final : public optimizert
{
public:
  std::vector<proposalt> discover(
    const designt &,
    const target_filtert &,
    std::optional<unsigned>,
    const range_findert & = {}) const override;
};

struct trialt
{
  explicit trialt(const proposalt &edit) : edit(edit)
  {
  }
  proposalt edit;
  std::vector<attemptt> context, equivalence;
  std::optional<costt> estimate;
  std::string outcome, difference, signal, proof_method;
  double verification_seconds = 0;
  std::optional<std::size_t> frame;
  double cost_seconds = 0;
  bool accepted = false;
};

struct range_eventt
{
  irep_idt target;
  std::string guard, expression, status, source;
  std::size_t width = 0, required = 0;
  bool storage = false, signed_value = false;
  std::vector<attemptt> attempts;
  std::optional<std::size_t> frame;
  std::optional<std::size_t> operand_site;
  std::string side;
};

struct branch_queryt
{
  std::string target, arm, predicate, kind, status, reasoning;
  std::size_t removed, depth;
  double seconds;
  bool cached = false;
  std::optional<std::size_t> failing_frame = {};
  std::vector<attemptt> attempts = {};
  std::vector<irep_idt> states = {}, inputs = {}, unresolved = {};
  std::vector<std::size_t> path = {};
  std::size_t arithmetic = 0, comparisons = 0, mux_width = 0;
  std::optional<observationt> observation = {};
  std::size_t samples = 0, pruned = 0, guesses = 0;
  std::size_t discarded_multipliers = 0, discarded_adders = 0;
};

struct branch_statst
{
  bool share = false;
  std::size_t pairs = 0, guesses = 0, samples = 0, pruned = 0, impossible = 0;
  std::size_t sites = 0, skipped = 0, proposed = 0;
  std::size_t shift_sites = 0, shift_domains = 0, shift_complete = 0;
  std::size_t multipliers = 0, domains = 0, complete = 0, reused = 0;
  unsigned domain_limit = 8;
  std::vector<branch_queryt> queries;
};

std::vector<proposalt> discover_sharing(
  const designt &, const target_filtert &, const contract_checkert &,
  std::vector<obligationt> &, branch_statst &, unsigned);

void discover_demand(const designt &, const target_filtert &, std::vector<proposalt> &);
void discover_products(
  const designt &, const target_filtert &, const contract_checkert &,
  branch_statst &, std::vector<obligationt> &, std::vector<proposalt> &);

void discover_branches(
  const designt &,
  const target_filtert &,
  const contract_checkert &,
  unsigned limit, bool observe, bool sequential, bool cegis,
  branch_statst &,
  std::vector<obligationt> &,
  std::vector<proposalt> &);

struct optimization_resultt
{
  // Preserve the exact last proved model. Copying a transition_systemt
  // would leave its root bound to the old symbol table.
  optimization_resultt(const optimization_resultt &) = delete;
  optimization_resultt(optimization_resultt &&) = default;
  explicit optimization_resultt(transition_systemt &&model)
    : model(std::move(model))
  {
  }
  transition_systemt model;
  std::vector<proposalt> accepted;
  bool inconclusive = false;
  costt original_cost, selected_cost;
  std::vector<trialt> trials, filtered;
  branch_statst branches;
  std::vector<range_eventt> ranges;
  std::vector<operand_sitet> operand_sites;
  double discovery_seconds = 0, baseline_cost_seconds = 0;
  std::optional<std::vector<obligationt>> discovery;
};

enum class objectivet
{
  PERFORMANCE,
  POWER
};

struct optimization_optionst
{
  irep_idt target;
  std::optional<unsigned> width;
  inductiont induction;
  irep_idt instance;
  bool trace = false;
#ifdef __linux__
  unsigned candidate_ms = 30000;
#else
  unsigned candidate_ms = 0;
#endif
  bool share = false;
  bool compositional = true;
  unsigned branch_limit = 32, domain_limit = 8, payload_depth = 2;
  bool observability = true, sequential = true, cegis = true;
  std::string range_search = "baseline";
  std::string arithmetic = "results";
  objectivet objective = objectivet::PERFORMANCE;
};

transition_systemt
compose(const transition_systemt &, const std::vector<proposalt> &);

optimization_resultt optimize(
  const transition_systemt &,
  const optimizert &,
  const optimization_optionst &,
  const ebmc_solver_factoryt &,
  const technology_dbt &,
  message_handlert &,
  std::ostream &);
optimization_resultt optimize_properties(
  const transition_systemt &,
  const optimization_optionst &,
  const ebmc_solver_factoryt &,
  const technology_dbt &,
  message_handlert &,
  std::ostream &);
void write_result(
  const std::string &filename,
  const optimization_resultt &,
  const optimization_optionst &,
  const std::string &process,
  double wall_seconds);

void show_witness(
  const ebmc_propertiest::propertyt &,
  const transition_systemt &,
  message_handlert &);
} // namespace vro
#endif
