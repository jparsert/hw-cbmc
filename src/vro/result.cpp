/*******************************************************************\

Module: VRO machine-readable optimisation results

\*******************************************************************/

#include "optimization.h"

#include "hierarchy.h"

#include <ebmc/ebmc_error.h>

#include <verilog/expr2verilog.h>

#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace vro
{
static jsont number(double n)
{
  if(!std::isfinite(n))
    return jsont();
  std::ostringstream text;
  text << std::setprecision(std::numeric_limits<double>::max_digits10) << n;
  return json_numbert(text.str());
}

static json_objectt costs(const costt &report)
{
  const auto &value = report.estimate;
  json_objectt row;
  row["area_um2"] = number(value.total_area_um2);
  row["register_area_um2"] = number(value.register_area_um2);
  row["combinational_area_um2"] = number(value.combinational_area_um2);
  row["register_bits"] = number(value.register_bits);
  row["delay_ps"] = number(value.critical_path_ps);
  row["energy_fj"] = number(value.total_energy_fj);
  row["power_mw"] = number(report.power.total_mw());
  row["operators"] = number(value.operator_count);
  return row;
}

static json_arrayt attempts(const std::vector<attemptt> &checks)
{
  json_arrayt rows;
  for(const auto &check : checks)
  {
    json_objectt row;
    row["depth"] = number(check.depth);
    row["status"] = json_stringt(check.status);
    row["wall_seconds"] = number(check.wall_seconds);
    rows.push_back(std::move(row));
  }
  return rows;
}

void write_result(
  const std::string &filename,
  const optimization_resultt &result,
  const optimization_optionst &options,
  const std::string &process,
  double wall_seconds)
{
  json_objectt report;
  report["schema"] = json_stringt("vro.optimisation.v1");
  for(const auto &instance : hierarchy(result.model))
    if(instance.parent.empty())
    {
      report["top"] = json_stringt(instance.path);
      break;
    }
  report["depth"] = number(options.induction.first);
  report["max_depth"] = number(options.induction.limit);
  if(options.width)
    report["width"] = number(*options.width);
  if(!options.target.empty())
    report["target"] = json_stringt(options.target);
  report["instance"] = json_stringt(options.instance);
  report["mode"] = json_stringt(result.discovery ? "optimise" : "narrow");
  report["objective"] = json_stringt(
    options.objective == objectivet::POWER ? "power" : "performance");
  report["process"] = json_stringt(process);
  report["wall_seconds"] = number(wall_seconds);
  report["status"] = json_stringt(
    !result.accepted.empty() ? "improved"
    : result.inconclusive    ? "inconclusive"
                             : "retained");
  report["inconclusive"] = jsont::json_boolean(result.inconclusive);
  report["accepted"] = number(result.accepted.size());
  report["original"] = costs(result.original_cost);
  report["final"] = costs(result.selected_cost);
  if(result.discovery)
  {
    json_arrayt discovery;
    for(const auto &check : *result.discovery)
    {
      auto row = obligation_json(check);
      if(!check.sample_source.empty())
      {
        row["sample_source"] = json_stringt(check.sample_source);
        row["sample_value"] = json_stringt(check.sample_value);
      }
      row["attempts"] = attempts(check.attempts);
      discovery.push_back(std::move(row));
    }
    report["discovery"] = std::move(discovery);
  }
  const namespacet ns(result.model.symbol_table);
  json_objectt stats, outcomes;
  report["candidate_ms"] = number(options.candidate_ms);
  report["compositional"] = jsont::json_boolean(options.compositional);
  report["domain_limit"] = number(options.domain_limit);
  report["payload_depth"] = number(options.payload_depth);
  report["share"] = jsont::json_boolean(options.share);
  stats["sharing_pairs"] = number(result.branches.pairs);
  stats["sharing_guesses"] = number(result.branches.guesses);
  stats["sharing_samples"] = number(result.branches.samples);
  stats["sharing_pruned"] = number(result.branches.pruned);
  stats["sharing_impossible"] = number(result.branches.impossible);
  stats["shift_sites"] = number(result.branches.shift_sites);
  stats["shift_domains"] = number(result.branches.shift_domains);
  stats["shift_complete"] = number(result.branches.shift_complete);
  stats["product_sites"] = number(result.branches.multipliers);
  stats["product_domains"] = number(result.branches.domains);
  stats["product_complete"] = number(result.branches.complete);
  stats["product_reused"] = number(result.branches.reused);
  report["branch_limit"] = number(options.branch_limit);
  json_arrayt branch_rows;
  std::map<std::string, std::size_t> verdicts;
  report["observability"] = jsont::json_boolean(options.observability);
  report["cegis"] = jsont::json_boolean(options.cegis);
  report["sequential_search"] = jsont::json_boolean(options.sequential);
  double branch_seconds = 0, observation_seconds = 0;
  for(const auto &q : result.branches.queries)
  {
    json_objectt item;
    item["index"] = number(branch_rows.size());
    item["cegis_samples"] = number(q.samples);
    item["cegis_guesses"] = number(q.guesses);
    item["cegis_pruned"] = number(q.pruned);
    verdicts["samples"] += q.samples;
    verdicts["guesses"] += q.guesses;
    verdicts["pruned"] += q.pruned;
    item["target"] = json_stringt(q.target);
    item["cached"] = jsont::json_boolean(q.cached);
    item["attempts"] = attempts(q.attempts);
    item["mux_width"] = number(q.mux_width);
    item["cone_arithmetic"] = number(q.arithmetic);
    item["cone_comparisons"] = number(q.comparisons);
    item["discarded_multipliers"] = number(q.discarded_multipliers);
    item["discarded_adders"] = number(q.discarded_adders);
    json_arrayt path;
    for(auto i : q.path)
      path.push_back(number(i));
    item["path"] = std::move(path);
    auto names = [](const std::vector<irep_idt> &ids) {
      json_arrayt array;
      for(const auto &id : ids)
        array.push_back(json_stringt(id));
      return array;
    };
    if(q.observation)
    {
      const auto &obs = *q.observation;
      item["observation_status"] = json_stringt(obs.status);
      item["observation_reasoning"] = json_stringt(obs.reasoning);
      item["observation_outputs"] = names(obs.outputs);
      item["observation_updates"] = names(obs.updates);
      item["observation_wires"] = number(obs.wires);
      item["observation_seconds"] = number(obs.seconds);
      if(obs.failing_frame)
        item["observation_failing_frame"] = number(*obs.failing_frame);
      if(obs.discovery_index)
        item["observation_discovery_index"] = number(*obs.discovery_index);
      observation_seconds += obs.seconds;
      ++verdicts["observation_" + obs.status];
      if(obs.reasoning == "sequential")
        ++verdicts["observation_sequential"];
    }
    item["state_dependencies"] = names(q.states);
    item["input_dependencies"] = names(q.inputs);
    item["unresolved_dependencies"] = names(q.unresolved);
    if(!q.states.empty())
      ++verdicts["state_dependent"];
    if(q.arithmetic)
      ++verdicts["arithmetic"];
    if(q.comparisons)
      ++verdicts["comparison"];
    if(q.cached)
      ++verdicts["cached"];
    if(q.status == "REFUTED")
    {
      if(q.failing_frame)
      {
        item["failing_frame"] = number(*q.failing_frame);
        ++verdicts[*q.failing_frame == 0 ? "initial_cex" : "later_cex"];
      }
      else
        ++verdicts["unlocated_cex"];
    }
    item["keep"] = json_stringt(q.arm);
    item["predicate"] = json_stringt(q.predicate);
    item["kind"] = json_stringt(q.kind);
    item["status"] = json_stringt(q.status);
    item["reasoning"] = json_stringt(q.reasoning);
    item["removed_expression_nodes"] = number(q.removed);
    item["depth"] = number(q.depth);
    item["seconds"] = number(q.seconds);
    ++verdicts[q.status];
    ++verdicts[q.reasoning];
    branch_seconds += q.seconds;
    branch_rows.push_back(std::move(item));
  }
  report["branch_queries"] = std::move(branch_rows);
  stats["branch_sites"] = number(result.branches.sites);
  stats["branch_skipped"] = number(result.branches.skipped);
  stats["branch_queries"] = number(result.branches.queries.size());
  stats["branch_proposed"] = number(result.branches.proposed);
  stats["branch_local"] = number(verdicts["LOCAL"]);
  stats["branch_parent"] = number(verdicts["parent_combinational"]);
  stats["branch_sequential"] = number(verdicts["sequential"]);
  stats["branch_refuted"] = number(verdicts["REFUTED"]);
  stats["branch_unknown"] = number(verdicts["UNKNOWN"]);
  stats["branch_seconds"] = number(branch_seconds);
  for(const auto key : {"state_dependent", "arithmetic", "comparison",
                        "cached", "initial_cex", "later_cex", "unlocated_cex"})
    stats[std::string("branch_") + key] = number(verdicts[key]);
  stats["branch_observation_seconds"] = number(observation_seconds);
  stats["branch_observation_proved"] = number(verdicts["observation_PROVED"]);
  stats["branch_observation_sequential"] = number(verdicts["observation_sequential"]);
  stats["branch_observation_refuted"] = number(verdicts["observation_REFUTED"]);
  stats["branch_observation_unknown"] = number(verdicts["observation_UNKNOWN"]);
  stats["branch_observation_skipped"] = number(verdicts["observation_SKIPPED"]);
  std::size_t branch_accepted = 0, observed = 0;
  for(const auto &edit : result.accepted)
    if(edit.method == "branch-elimination")
      ++branch_accepted;
    else if(edit.method == "observable-branch")
      ++observed;
  stats["branch_observation_accepted"] = number(observed);
  for(const auto *key : {"samples", "guesses", "pruned"})
    stats[std::string("branch_cegis_") + key] = number(verdicts[key]);
  for(const auto &trial : result.trials)
  {
    if(trial.edit.method != "sequential-branch" && trial.edit.method != "cegis-arm")
      continue;
    const std::string prefix = trial.edit.method == "cegis-arm" ? "cegis_" : "payload_";
    ++verdicts[prefix + "tried"];
    if(trial.accepted)
      ++verdicts[prefix + "accepted"];
    if(!trial.context.empty() && trial.context.back().status == "PROVED")
      ++verdicts[prefix + "proved"];
  }
  for(const auto *key : {"cegis_tried", "cegis_proved", "cegis_accepted",
                         "payload_tried", "payload_proved", "payload_accepted"})
    stats[std::string("branch_") + key] = number(verdicts[key]);
  stats["branch_accepted"] = number(branch_accepted);
  report["range_search"] = json_stringt(options.range_search);
  report["arithmetic"] = json_stringt(options.arithmetic);
  json_arrayt sites;
  std::size_t conditional = 0, proposed = 0, reduced = 0, accepted = 0;
  std::size_t literal_only = 0;
  for(const auto &site : result.operand_sites)
  {
    json_objectt row;
    row["target"] = json_stringt(site.target);
    row["operator"] = json_stringt(site.operation);
    row["signed"] = jsont::json_boolean(site.signed_operands);
    row["guard"] = json_stringt(expr2verilog(site.guard, ns));
    row["original"] = number(site.original);
    row["left"] = number(site.left);
    row["right"] = number(site.right);
    row["intermediate"] = number(site.intermediate);
    row["literal_only"] = jsont::json_boolean(site.literal_only);
    json_arrayt path;
    for(auto i : site.path)
      path.push_back(number(i));
    row["path"] = std::move(path);
    sites.push_back(std::move(row));
    conditional += !site.guard.is_true();
    literal_only += site.literal_only;
    proposed += !site.literal_only &&
                (site.left < site.original || site.right < site.original);
    reduced += site.intermediate < site.original;
  }
  for(const auto &edit : result.accepted)
    accepted += edit.operand_site.has_value();
  stats["operand_sites"] = number(sites.size());
  stats["operand_literal_only"] = number(literal_only);
  stats["operand_conditional"] = number(conditional);
  stats["operand_proposals"] = number(proposed);
  stats["operand_reduced_intermediate"] = number(reduced);
  stats["operand_accepted"] = number(accepted);
  report["operand_sites"] = std::move(sites);
  json_arrayt queries;
  std::map<std::string, std::size_t> sources;
  double range_seconds = 0;
  std::size_t solver_attempts = 0, jumps = 0;
  for(const auto &event : result.ranges)
  {
    json_objectt row;
    row["target"] = json_stringt(event.target);
    if(event.operand_site)
    {
      row["operand_site"] = number(*event.operand_site);
      row["side"] = json_stringt(event.side);
    }
    row["guard"] = json_stringt(event.guard);
    row["expression"] = json_stringt(event.expression);
    row["signed"] = jsont::json_boolean(event.signed_value);
    row["include_state"] = jsont::json_boolean(event.storage);
    row["kind"] = json_stringt(event.width ? "fits" : "inactive");
    row["width"] = number(event.width);
    row["status"] = json_stringt(event.status);
    row["source"] = json_stringt(event.source);
    row["attempts"] = attempts(event.attempts);
    if(event.frame)
      row["witness_frame"] = number(*event.frame);
    if(event.required)
      row["minimum_required"] = number(event.required);
    if(event.source == "solver" && event.required > event.width + 1)
      ++jumps;
    for(const auto &attempt : event.attempts)
      range_seconds += attempt.wall_seconds;
    solver_attempts += event.attempts.size();
    ++sources[event.source];
    queries.push_back(std::move(row));
  }
  report["range_queries"] = std::move(queries);
  stats["range_queries"] = number(result.ranges.size());
  stats["range_seconds"] = number(range_seconds);
  stats["range_attempts"] = number(solver_attempts);
  stats["range_jumps"] = number(jumps);
  stats["range_cache_hits"] = number(result.ranges.size() - sources["solver"]);
  stats["range_subsumed"] = number(sources["weaker_bound"]);
  stats["range_reused_witnesses"] = number(sources["counterexample"]);
  stats["discovery_seconds"] = number(result.discovery_seconds);
  stats["opportunities"] = number(result.filtered.size() + result.trials.size());
  stats["filtered"] = number(result.filtered.size());
  stats["tried"] = number(result.trials.size());
  double cost_seconds = result.baseline_cost_seconds;
  double context_seconds = 0, equivalence_seconds = 0;
  std::map<std::string, std::size_t> counts;
  auto describe = [&](const trialt &trial)
  {
    ++counts[trial.outcome];
    json_objectt row;
    if(trial.frame)
    {
      row["difference"] = json_stringt(trial.difference);
      row["signal"] = json_stringt(trial.signal);
      row["frame"] = number(*trial.frame);
    }
    row["proof_method"] = json_stringt(trial.proof_method);
    row["verification_seconds"] = json_numbert(std::to_string(trial.verification_seconds));
    row["outcome"] = json_stringt(trial.outcome);
    row["operation"] = json_stringt(trial.edit.expected.id());
    std::set<irep_idt> operators;
    trial.edit.expected.visit_pre([&](const exprt &expr) {
      if(!expr.operands().empty())
        operators.insert(expr.id());
    });
    json_arrayt ops;
    for(const auto &op : operators)
      ops.push_back(json_stringt(op));
    row["operators"] = std::move(ops);
    // The Verilog pretty printer elides casts, including the two casts
    // that express the range check. Describe that obligation directly.
    if(trial.edit.operand_site)
    {
      const auto index = *trial.edit.operand_site;
      const auto &site = result.operand_sites.at(index);
      row["operand_site"] = number(index);
      std::ostringstream condition;
      condition << expr2verilog(site.guard, ns) << " implies operands of "
                << site.operation << " fit in " << site.left << " and "
                << site.right << (site.signed_operands ? " signed" : " unsigned")
                << " bits";
      row["condition"] = json_stringt(condition.str());
    }
    else if(trial.edit.method == "conditional-narrowing")
    {
      const auto &guard = to_implies_expr(trial.edit.condition).lhs();
      row["condition"] = json_stringt(
        expr2verilog(guard, ns) + " implies branch result fits in " +
        std::to_string(trial.edit.new_width) +
        (trial.edit.expected.type().id() == ID_signedbv ? " signed bits"
                                                       : " unsigned bits"));
    }
    else if(trial.edit.method == "arithmetic-narrowing")
    {
      std::ostringstream condition;
      condition << "RHS";
      if(trial.edit.condition.id() == ID_and)
        condition << " and current state";
      condition << " must fit in " << trial.edit.new_width
                << (trial.edit.expected.type().id() == ID_signedbv
                      ? " signed bits"
                      : " unsigned bits");
      row["condition"] = json_stringt(condition.str());
    }
    else
      row["condition"] = json_stringt(expr2verilog(trial.edit.condition, ns));
    if(trial.edit.method == "sequential-branch")
      row["condition"] = json_stringt("Product outputs and remaining paired state agree");
    if(trial.edit.branch_query)
      row[trial.edit.method == "cegis-arm" ? "cegis_query" : "branch_query"] = number(*trial.edit.branch_query);
    if(trial.edit.sharing || trial.edit.branch_query || trial.edit.method == "finite-product" ||
       trial.edit.method == "finite-shift" || trial.edit.method == "result-precision")
      row["replacement"] = json_stringt(expr2verilog(trial.edit.replacement, ns));
    if(trial.edit.sharing)
    {
      const auto &s = *trial.edit.sharing;
      row["other_target"] = json_stringt(s.other);
      row["architecture"] = json_stringt(s.architecture);
      row["controller"] = json_stringt(expr2verilog(s.controller, ns));
      row["shared_unit"] = json_stringt(expr2verilog(s.unit, ns));
      row["second_replacement"] = json_stringt(expr2verilog(s.replacement, ns));
    }
    row["method"] = json_stringt(trial.edit.method);
    row["target"] = json_stringt(trial.edit.target);
    row["old_width"] = number(trial.edit.old_width);
    row["new_width"] = number(trial.edit.new_width);
    json_arrayt support;
    for(const auto &clause : trial.edit.support)
      support.push_back(json_stringt(clause));
    row["support"] = std::move(support);
    return row;
  };
  json_arrayt filtered, trials;
  for(const auto &entry : result.filtered)
    filtered.push_back(describe(entry));
  report["filtered"] = std::move(filtered);
  const costt *baseline = &result.original_cost;
  for(const auto &trial : result.trials)
  {
    auto row = describe(trial);
    for(const auto &attempt : trial.context)
      context_seconds += attempt.wall_seconds;
    for(const auto &attempt : trial.equivalence)
      equivalence_seconds += attempt.wall_seconds;
    cost_seconds += trial.cost_seconds;
    row["cost_seconds"] = number(trial.cost_seconds);
    row["context"] = attempts(trial.context);
    row["equivalence"] = attempts(trial.equivalence);
    if(trial.estimate)
    {
      row["before"] = costs(*baseline);
      row["cost"] = costs(*trial.estimate);
      if(trial.accepted)
        baseline = &*trial.estimate;
    }
    row["accepted"] = jsont::json_boolean(trial.accepted);
    trials.push_back(std::move(row));
  }
  report["trials"] = std::move(trials);
  for(const auto &entry : counts)
    outcomes[entry.first] = number(entry.second);
  stats["outcomes"] = std::move(outcomes);
  stats["cost_seconds"] = number(cost_seconds);
  stats["context_seconds"] = number(context_seconds);
  stats["equivalence_seconds"] = number(equivalence_seconds);
  report["statistics"] = std::move(stats);
  std::ofstream file(filename);
  file << report << '\n';
  file.close();
  if(!file)
    throw ebmc_errort() << "Failed to write VRO result file " << filename;
}
} // namespace vro
