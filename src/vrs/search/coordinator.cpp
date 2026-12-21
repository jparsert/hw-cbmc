#include "coordinator.h"

#include <algorithm>
#include <deque>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>

#include "../ast.h"

namespace native
{
using namespace std;
obligationst proof_plan(const settings &problem)
{
  obligationst plan;
  auto add = [&](string key) { plan.push_back({key, "UNKNOWN", true, {}}); };
  add("conditional");
  add("consistency");
  add("realizability");
  if(!problem.parent.empty())
  {
    add("parent_guarantee");
    add("composed");
  }
  for(size_t i = 0; i < max<size_t>(1, problem.covers.size()); ++i)
  {
    add("cover_" + to_string(i));
    if(!problem.parent.empty())
      add("parent_cover_" + to_string(i));
  }
  return plan;
}

const obligationt *factt::find(const string &name) const
{
  for(auto &o : obligations)
    if(o.property == name)
      return &o;
  return nullptr;
}

namespace
{
struct editt
{
  size_t index;
  set<size_t> items;
  string source, signal;
  unsigned width;
};

class coordinatort
{
  const settings &a;
  const proposert &propose;
  const verifiert &verify;
  const vector<refinementt> &extensions;
  const string reference;
  vector<editt> sites;
  knowledge_baset knowledge;
  // Run-local only. Reference, parent, initial relation, baseline, controls,
  // covers and solver configuration are fixed for the lifetime of this run.
  set<pair<string, strings>> seen;
  deque<specializationt> pending;
  size_t duplicates = 0;

  void enqueue(specializationt s, bool priority = false)
  {
    require(
      s.guards.size() >= a.guards.size() &&
        equal(a.guards.begin(), a.guards.end(), s.guards.begin()),
      "refinement removed a required assumption");
    auto clauses = s.guards;
    sort(clauses.begin(), clauses.end());
    clauses.erase(unique(clauses.begin(), clauses.end()), clauses.end());
    if(seen.emplace(s.rtl, clauses).second)
    {
      if(priority)
        pending.push_front(move(s));
      else
        pending.push_back(move(s));
    }
    else
      ++duplicates;
  }

  string apply(const vector<size_t> &ids) const
  {
    if(ids.size() == 1)
      return sites.at(ids.front()).source;
    strings opts = {"--transform", a.transform};
    for(auto id : ids)
      opts.insert(opts.end(), {"--edit", to_string(sites.at(id).index)});
    return hypotheses(std::move(opts)).at(0);
  }

  strings hypotheses(strings opts) const
  {
    return j::value_to<strings>(propose(std::move(opts)).at("proposals"));
  }

  void synthesize(const specializationt &seed, const fs::path &evidence)
  {
    for(auto &module : a.synthesizers)
    {
      vector<strings> combinations{a.guards};
      for(auto id : seed.edits)
      {
        write(a.out / "edit.sv", sites.at(id).source);
        strings opts = {"--assume", module, "--candidate", "edit.sv"};
        if(!evidence.empty())
          opts.insert(opts.end(), {"--trace", evidence.string()});
        auto guards = hypotheses(opts);
        vector<strings> next;
        for(auto &prior : combinations)
          for(auto &guard : guards)
          {
            if(next.size() >= size_t(a.budget))
              break;
            auto joined = prior;
            joined.push_back(guard);
            next.push_back(move(joined));
          }
        combinations = move(next);
      }
      for(auto &guards : combinations)
      {
        if(
          a.strategy == "context" && !knowledge.empty() &&
          seed.edits.size() == 1 && module == "high_bit_zero")
        {
          auto range = context_range(
            {a, knowledge, knowledge.back()},
            sites.at(seed.edits.front()).signal);
          if(range)
            enqueue(*range, true);
        }
        enqueue({seed.rtl, guards, seed.edits, module, seed.predecessor});
      }
    }
    for(auto &predicate : a.alternatives)
    {
      auto guards = a.guards;
      guards.push_back(predicate);
      enqueue({seed.rtl, guards, seed.edits, "problem", seed.predecessor});
    }
  }

  // Index only actual proposals, never construct RTL from a predicate.
  map<pair<string, unsigned>, size_t> widths;

  void index_widths()
  {
    for(size_t id = 0; id < sites.size(); ++id)
      if(sites[id].width)
        widths.emplace(make_pair(sites[id].signal, sites[id].width), id);
  }

  void suggest_width(
    const string &name,
    uint64_t value,
    const string &origin,
    const string &from)
  {
    unsigned bits = 1;
    while(value >>= 1)
      ++bits;
    auto it = widths.find({name, bits});
    if(it == widths.end())
      return;
    const auto id = it->second;
    // Re-discover the guard for this exact edit. A trace only ranks trials.
    write(a.out / "edit.sv", sites[id].source);
    for(auto &guard :
        hypotheses({"--assume", "upper_bits_zero", "--candidate", "edit.sv"}))
    {
      auto clauses = a.guards;
      if(find(clauses.begin(), clauses.end(), guard) == clauses.end())
        clauses.push_back(guard);
      enqueue({sites[id].source, clauses, {id}, origin, from}, true);
    }
  }

  void prioritize_ranges(const strings &predicates)
  {
    for(auto &predicate : predicates)
      if(auto hint = vrs::range_hint(predicate))
        suggest_width(hint->first, hint->second, "range_hint", "");
  }

  void repair_width(const factt &fact)
  {
    const auto &s = fact.candidate;
    auto parent = fact.find("parent_guarantee");
    if(
      widths.empty() || !parent || parent->status != "REFUTED" ||
      s.edits.size() != 1 || s.guards.empty())
      return;
    const auto &edit = sites.at(s.edits.front());
    if(!edit.width || edit.width >= 64)
      return;
    auto peak =
      maximum(*parent, a.parent_top + "." + a.instance + "." + edit.signal);
    if(peak && (*peak >> edit.width))
      suggest_width(edit.signal, *peak, "parent_width", fact.directory);
  }

  void refine(const search_contextt &context)
  {
    auto &fact = context.current;
    repair_width(fact);
    auto &s = fact.candidate;
    auto eq = fact.find("conditional");
    if(a.strategy == "context" && s.origin == "context_range")
    {
      auto range = context_range(context, sites.at(s.edits.front()).signal);
      if(range)
        enqueue(*range, true);
    }
    if(
      eq && eq->status == "REFUTED" &&
      (s.origin == "trial" || s.origin == "undo_edit"))
    {
      auto seed = s;
      seed.predecessor = fact.directory;
      synthesize(seed, eq->evidence);
    }
    // Dropping one edit preserves the current contract and can repair
    // equivalence. Dropping a guard can repair an unrealizable contract.
    bool failed = false;
    for(auto &o : fact.obligations)
      failed |= o.required && o.status == "REFUTED";
    if(failed && s.edits.size() > 1 && s.origin != "trial")
    {
      for(size_t i = 0; i < s.edits.size(); ++i)
      {
        auto ids = s.edits;
        ids.erase(ids.begin() + i);
        enqueue({apply(ids), s.guards, ids, "undo_edit", fact.directory});
      }
    }
    for(auto &module : extensions)
      for(auto next : module(context))
      {
        next.predecessor = fact.directory;
        enqueue(move(next));
      }
  }

  void drain()
  {
    while(!pending.empty() && knowledge.size() < size_t(a.budget))
    {
      auto s = move(pending.front());
      pending.pop_front();
      ostringstream name;
      name << "case-" << setw(4) << setfill('0') << knowledge.size();
      auto dir = a.out / name.str();
      auto plan = proof_plan(a);
      auto report = verify(s, dir, plan);
      // A missing verdict or incomplete backend response cannot win.
      if(report.at("accepted").as_bool())
      {
        for(auto &o : plan)
          require(
            report.at("checks").at(o.property) == "PROVED", "incomplete proof");
      }

      report["origin"] = s.origin;
      report["predecessor"] = s.predecessor;
      report["edits"] = j::value_from(s.edits);
      factt fact{s, name.str(), {}, report};
      j::array obligations;
      if(report.contains("checks"))
      {
        auto required = j::value_to<strings>(report.at("required"));
        for(auto &entry : report.at("checks").as_object())
        {
          string key(entry.key()), status(entry.value().as_string());
          bool mandatory =
            find(required.begin(), required.end(), key) != required.end();
          fs::path evidence;
          if(status == "REFUTED")
            for(auto &engine : a.engines)
            {
              auto file = dir / (key + "-" + engine + ".json");
              if(!fs::exists(file))
                continue;
              try
              {
                auto result = j::parse(read(file));
                for(auto &p : result.at("properties").as_array())
                  if(
                    p.at("status") == "REFUTED" &&
                    p.as_object().contains("trace"))
                    evidence = file;
              }
              catch(const exception &)
              {
                continue;
              }
              if(!evidence.empty())
                break;
            }
          fact.obligations.push_back({key, status, mandatory, evidence});
          obligations.push_back(
            {{"property", key},
             {"status", status},
             {"required", mandatory},
             {"trace", evidence.filename().string()}});
        }
      }
      fact.report["obligations"] = obligations;
      if(!a.parent.empty() && report.contains("checks"))
      {
        const auto &checks = report.at("checks");
        fact.report["contract_feedback"] =
          checks.at("parent_guarantee") == "REFUTED"
            ? "excludes_parent_behavior"
          : checks.at("conditional") == "REFUTED" ? "permits_mismatch"
          : report.at("status") == "PROVED"       ? "admissible"
                                                  : "unresolved";
      }
      write(dir / "report.json", j::serialize(fact.report) + "\n");
      knowledge.push_back(move(fact));
      if(a.strategy != "exhaustive" && knowledge.size() < size_t(a.budget))
        refine({a, knowledge, knowledge.back()});
    }
  }

  void enumerate(size_t first, size_t count, vector<size_t> ids)
  {
    if(!count)
    {
      specializationt seed{apply(ids), a.guards, ids, "trial", ""};
      // Start with the generated sufficient condition for large edit spaces.
      // Weakening still schedules an unrestricted check for successful guards.
      if(
        a.strategy == "feedback" ||
        (a.strategy == "context" && a.transform != "width" &&
         a.transform != "multi_width" && a.transform != "arithmetic" &&
         a.transform != "fifo" && a.transform != "register_merge"))
        enqueue(seed);
      else
        synthesize(seed, {});
      drain();
      return;
    }
    for(size_t i = first;
        i + count <= sites.size() && knowledge.size() < size_t(a.budget);
        ++i)
    {
      auto &nodes = sites[i].items;
      if(
        any_of(
          ids.begin(),
          ids.end(),
          [&](size_t id)
          {
            auto &used = sites[id].items;
            return nodes.empty() || used.empty() ||
                   any_of(
                     nodes.begin(),
                     nodes.end(),
                     [&](size_t node) { return used.count(node); });
          }))
        continue;
      auto next = ids;
      next.push_back(i);
      enumerate(i + 1, count - 1, move(next));
    }
  }

public:
  coordinatort(
    const settings &a,
    const proposert &p,
    const verifiert &v,
    const vector<refinementt> &x)
    : a(a), propose(p), verify(v), extensions(x), reference(read(a.ref))
  {
  }
  bool run()
  {
    write(a.out / "source.sv", reference);
    auto result = propose({"--transform", a.transform});
    auto &metadata = result.at("edits").as_array();
    for(auto &text : result.at("proposals").as_array())
    {
      auto &meta = metadata.at(sites.size()).as_object();
      set<size_t> items;
      for(auto &item : meta.at("items").as_array())
        items.insert(item.to_number<size_t>());
      sites.push_back(
        {sites.size(),
         move(items),
         string(text.as_string()),
         string(meta.at("signal").as_string()),
         meta.at("width").to_number<unsigned>()});
    }
    stable_sort(
      sites.begin(),
      sites.end(),
      [](auto &x, auto &y) { return x.items > y.items; });
    if(
      (a.transform == "width" || a.transform == "multi_width") &&
      a.strategy != "exhaustive" &&
      a.synthesizers == strings{"upper_bits_zero"})
    {
      index_widths();
      prioritize_ranges(a.alternatives);
      prioritize_ranges(a.baseline);
      prioritize_ranges(a.guards);
      drain();
    }
    const size_t limit = min(size_t(a.edits), sites.size());
    for(size_t n = 1; n <= limit && knowledge.size() < size_t(a.budget); ++n)
      enumerate(0, a.strategy != "exhaustive" ? limit + 1 - n : n, {});
    j::array results;
    j::value best;
    double cost = std::numeric_limits<double>::infinity();
    for(auto &fact : knowledge)
    {
      auto &report = fact.report;
      results.push_back(report);
      if(report.at("accepted").as_bool())
      {
        auto score = report.at("cost").at(1).to_number<double>();
        // Removing conjuncts gives a sound syntactic weakening. Do not rank
        // unrelated predicates by their spelling or their number of clauses.
        bool weaker = false;
        if(score == cost && !best.is_null())
        {
          auto prior = j::value_to<strings>(best.at("assumptions"));
          const auto &current = fact.candidate.guards;
          weaker =
            current.size() < prior.size() &&
            all_of(
              current.begin(),
              current.end(),
              [&](const auto &g)
              { return find(prior.begin(), prior.end(), g) != prior.end(); });
        }
        if(score < cost || weaker)
        {
          best = report;
          cost = score;
        }
      }
    }
    object summary = {
      {"strategy", a.strategy},
      {"transform", a.transform},
      {"synthesizers", j::value_from(a.synthesizers)},
      {"duplicates", duplicates},
      {"results", results},
      {"best", best}};
    write(a.out / "report.json", j::serialize(summary) + "\n");
    cout << "Best verified improvement "
         << (best.is_null() ? "none" : best.at("directory").as_string().c_str())
         << '\n';
    return !best.is_null();
  }
};
} // namespace
bool coordinate(
  const settings &a,
  const proposert &p,
  const verifiert &v,
  const vector<refinementt> &x)
{
  return coordinatort(a, p, v, x).run();
}
} // namespace native
