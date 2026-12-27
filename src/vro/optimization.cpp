/*******************************************************************\

Module: VRO context-guided optimisation

\*******************************************************************/

#include "optimization.h"

#include <ebmc/ebmc_error.h>

#include "cost.h"
#include "hierarchy.h"
#include "structural.h"
#include "range_search.h"
#include "transformation.h"
#include "variant.h"

#include <cmath>
#include <iostream>
#include <set>

namespace vro
{
void show_witness(
  const ebmc_propertiest::propertyt &property,
  const transition_systemt &system,
  message_handlert &ui)
{
  if(property.witness_trace)
  {
    messaget message(ui);
    show_trans_trace(
      *property.witness_trace,
      message,
      namespacet(system.symbol_table),
      std::cout);
  }
}

transition_systemt
compose(const transition_systemt &original, const std::vector<proposalt> &edits)
{
  auto variant = clone_design(original);
  for(const auto &edit : edits)
  {
    if(definition(variant, edit.target) != edit.expected)
      throw ebmc_errort() << "Stale proposal for " << edit.target;
    if(edit.resize)
      resize_definition(variant, edit.target, edit.replacement);
    else
      variant = apply_replacement(
        variant, {edit.target, {}, edit.expected, edit.replacement});
  }
  for(const auto &edit : edits)
  {
    const auto &symbol = original.symbol_table.lookup_ref(edit.target);
    if(edit.resize && !symbol.is_state_var && !symbol.is_output)
      inline_wire(variant, edit.target);
  }
  return variant;
}

// Drop only the selected payload equalities from the inductive relation.
// Free initial values remain paired and all outputs are compared every cycle.
static productt relational_product(
  const transition_systemt &original, const transition_systemt &variant,
  const std::vector<proposalt> &edits)
{
  std::set<irep_idt> divergent;
  for(const auto &edit : edits)
    if(edit.method == "sequential-branch")
      divergent.insert(edit.target);
  return build_product(original, variant, true_exprt(), divergent);
}

optimization_resultt optimize(
  const transition_systemt &original,
  const optimizert &optimizer,
  const optimization_optionst &options,
  const ebmc_solver_factoryt &factory,
  const technology_dbt &tech,
  message_handlert &ui,
  std::ostream &out)
{
  const auto &target = options.target;
  const auto width = options.width;
  std::optional<instancet> scope;
  if(!options.instance.empty())
  {
    scope = resolve_instance(original, options.instance);
    out << "Target instance: " << scope->path << '\n';
  }
  if(width && !*width)
    throw ebmc_errort() << "Expected a positive --width";
  if(!target.empty())
    definition(original, target);
  validate_predicate(original, true_exprt());
  const designt design(original);
  const target_filtert selected = [&](const irep_idt &id)
  {
    return (target.empty() || target == id) && (!scope || scope->contains(id));
  };
  using clock = std::chrono::steady_clock;
  const auto elapsed = [](clock::time_point start)
  { return std::chrono::duration<double>(clock::now() - start).count(); };
  const auto discovery_start = clock::now();
  std::vector<range_eventt> ranges;
  std::vector<operand_sitet> sites;
  range_findert find_ranges;
  if(options.range_search != "baseline")
    find_ranges = [&](const target_filtert &filter)
    { return search_ranges(design, filter, options, factory, ui, ranges, sites); };
  const auto proposals = optimizer.discover(design, selected, width, find_ranges);
  const auto discovery_seconds = elapsed(discovery_start);
  const bool power = options.objective == objectivet::POWER;
  const auto score = [power](const costt &candidate)
  {
    return power ? candidate.power.total_mw()
                 : candidate.estimate.critical_path_ps;
  };
  out << "Objective: " << (power ? "power (mW)" : "performance (delay in ps)")
      << "\nPower model: 1 GHz, base toggle rate 0.1\n";
  optimization_resultt result(clone_design(original));
  for(const auto &event : ranges)
    result.inconclusive |= event.status == "UNKNOWN";
  result.ranges = std::move(ranges);
  result.operand_sites = std::move(sites);
  result.discovery_seconds = discovery_seconds;
  const auto baseline_start = clock::now();
  result.original_cost = cost(original, tech);
  result.baseline_cost_seconds = elapsed(baseline_start);
  auto &best = result.selected_cost;
  best = result.original_cost;
  print_cost("Original", best, out);
  auto &accepted = result.accepted;
  std::set<irep_idt> changed;
  auto &unknown = result.inconclusive;
  for(const auto &edit : proposals)
  {
    if(!selected(edit.target) || changed.count(edit.target))
    {
      result.filtered.emplace_back(edit).outcome =
        changed.count(edit.target) ? "target_already_changed" : "outside_scope";
      continue;
    }
    auto &record = result.trials.emplace_back(edit);
    out << edit.method << " " << edit.target;
    if(edit.operand_site)
    {
      const auto &site = result.operand_sites.at(*edit.operand_site);
      out << " operands " << site.left << " " << site.operation << " "
          << site.right << " bits";
    }
    if(edit.old_width != edit.new_width)
      out << " " << edit.old_width << " -> " << edit.new_width << " bits";
    out << '\n';
    for(const auto &clause : edit.support)
      out << "Uses: " << clause << '\n';
    // No proposed restriction enters the baseline. A failed trial leaves
    // both the original and the previously proved composition unchanged.
    const bool relational = edit.method == "sequential-branch";
    auto context = options.induction.run(
      "context",
      out,
      [&](auto depth)
      {
        if(relational)
        {
          const auto isolated = compose(original, {edit});
          const auto pair = relational_product(original, isolated, {edit});
          return validate_context(
            pair.system, and_exprt(pair.output_agreement, pair.state_agreement),
            depth, factory, ui);
        }
        return validate_context(original, edit.condition, depth, factory, ui);
      },
      &record.context);
    if(!context.is_proved())
    {
      out << "Context: " << context.status_as_string() << '\n';
      record.outcome = context.is_refuted() || context.is_refuted_with_bound()
                         ? "context_refuted"
                         : "context_unknown";
      unknown |= !context.is_refuted() && !context.is_refuted_with_bound();
      if(options.trace && relational)
      {
        const auto isolated = compose(original, {edit});
        const auto pair = relational_product(original, isolated, {edit});
        show_witness(context, pair.system, ui);
      }
      else if(options.trace)
        show_witness(context, original, ui);
      continue;
    }
    out << "Context: GUARANTEED\n";
    auto trial = accepted;
    trial.push_back(edit);
    auto variant = compose(original, trial);
    auto product = relational_product(original, variant, trial);
    // The reference keeps its original identifiers in the product. Prove
    // the operand bounds jointly with output agreement so induction can
    // exclude unreachable wide states. Never constrain the transition
    // relation, inputs or initial states with these conjectures.
    for(const auto &candidate : trial)
      if(candidate.operand_site)
        product.output_agreement =
          and_exprt(product.output_agreement, candidate.condition);
    auto proof = options.induction.run(
      "equivalence",
      out,
      [&](auto depth)
      { return check_equivalence(product, depth, factory, ui); },
      &record.equivalence);
    out << "Unconditional model equivalence: " << proof.status_as_string()
        << '\n';
    if(!proof.is_proved())
    {
      record.outcome = proof.is_refuted() || proof.is_refuted_with_bound()
                         ? "equivalence_refuted"
                         : "equivalence_unknown";
      unknown |= !proof.is_refuted() && !proof.is_refuted_with_bound();
      if(options.trace)
        show_witness(proof, product.system, ui);
      continue;
    }
    const auto cost_start = clock::now();
    const auto &trial_cost = record.estimate.emplace(cost(variant, tech));
    record.cost_seconds = elapsed(cost_start);
    print_cost("Trial", trial_cost, out);
    if(
      !std::isfinite(score(trial_cost)) || !std::isfinite(score(best)) ||
      score(trial_cost) >= score(best))
    {
      record.outcome =
        std::isfinite(score(trial_cost)) && std::isfinite(score(best))
          ? "no_improvement"
          : "invalid_cost";
      out << "Rejected: no estimated " << (power ? "power" : "delay")
          << " reduction\n";
      continue;
    }
    record.outcome = "accepted";
    record.accepted = true;
    accepted = std::move(trial);
    changed.insert(edit.target);
    best = trial_cost;
    result.model = std::move(variant);
    out << "Accepted: " << edit.target << "\n";
  }
  out << "Accepted edits: " << accepted.size() << "\n";
  if(accepted.empty())
    out << "Original retained\n";
  else
  {
    print_cost("Selected", best, out);
  }
  return result;
}
} // namespace vro
