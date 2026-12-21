#include <ebmc/ebmc_version.h>
#include <openssl/sha.h>
#include <sys/wait.h>

#include "native.h"

#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <unistd.h>

#include "../search/coordinator.h"
namespace native
{
using namespace std;
void require(bool ok, const string &why)
{
  if(!ok)
    throw runtime_error(why);
}
string read(const fs::path &p)
{
  ifstream f(p);
  require(bool(f), "cannot read " + p.string());
  return string(istreambuf_iterator<char>(f), {});
}
void write(const fs::path &p, const string &s)
{
  ofstream f(p);
  f << s;
  f.close();
  require(bool(f), "cannot write " + p.string());
}
string digest(const fs::path &p)
{
  auto s = read(p);
  unsigned char hash[SHA256_DIGEST_LENGTH];
  SHA256(reinterpret_cast<const unsigned char *>(s.data()), s.size(), hash);
  ostringstream out;
  for(auto b : hash)
    out << hex << setw(2) << setfill('0') << int(b);
  return out.str();
}
static void save(fs::path p, j::value v)
{
  write(p, j::serialize(v) + "\n");
}
static const string yes = "PROVED", no = "REFUTED", unknown = "UNKNOWN";
static string combine(string a, string b)
{
  return a == no || b == no ? no : a == yes && b == yes ? yes : unknown;
}

// Fork before entering the frontend so engine globals, timeouts and crashes
// cannot contaminate the next proof. No executable lookup or shell.
static int worker(
  fs::path dir,
  string log,
  strings args,
  int timeout,
  const requestt *request = nullptr)
{
  cout.flush();
  cerr.flush();
  pid_t pid = fork();
  require(pid >= 0, "fork failed");
  if(!pid)
  {
    setpgid(0, 0);
    if(chdir(dir.c_str()) || !freopen(log.c_str(), "w", stdout))
      _exit(3);
    if(args[0] == "ebmc" || args[0] == "yosys" || args[0] == "fastppa")
      dup2(1, 2);
    if(args[0] == "yosys")
    {
      execlp(
        "yosys",
        "yosys",
        "-s",
        args.at(1).c_str(),
        static_cast<char *>(nullptr));
      _exit(127);
    }
    vector<const char *> argv;
    for(auto &x : args)
      argv.push_back(x.c_str());
    argv.push_back(nullptr);
    int code = 3;
    try
    {
      code = args[0] == "fastppa" ? run_ppa(args.size(), argv.data())
             : args[0] == "ebmc" ? run_engine(args.size(), argv.data(), request)
             : args[0] == "game" ? run_game()
                                 : run_frontend(args.size(), argv.data());
    }
    catch(...)
    {
      code = 3;
    }
    cout.flush();
    cerr.flush();
    _exit(code);
  }
  setpgid(pid, pid);
  auto deadline = chrono::steady_clock::now() + chrono::seconds(timeout);
  int status = 0;
  while(true)
  {
    auto done = waitpid(pid, &status, WNOHANG);
    if(done == pid)
      return WIFEXITED(status) ? WEXITSTATUS(status) : 3;
    if(done < 0 && errno != EINTR)
      return 3;
    if(chrono::steady_clock::now() >= deadline)
    {
      kill(-pid, SIGKILL);
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      return 124;
    }
    usleep(1000);
  }
}
static object frontend(fs::path dir, strings args)
{
  args.insert(args.begin(), "vrs");
  require(worker(dir, "frontend.json", args, 30) == 0, "frontend failed");
  return j::parse(read(dir / "frontend.json")).as_object();
}
static object
describe(fs::path dir, const settings &a, string top, strings files)
{
  strings args = {"inspect", "--interface", "--top", top};
  args.insert(args.end(), files.begin(), files.end());
  a.add_inputs(args);
  auto info = frontend(dir, args);
  require(
    !info.at("assumptions").as_int64(),
    "embedded assumptions require explicit contracts");
  bool supported = true;
  for(auto &entry : info.at("edges").as_array())
  {
    auto &edge = entry.as_object();
    bool rise = edge.at("rising").as_bool();
    supported &= (edge.at("signal") == a.clock.c_str() && rise) ||
                 (edge.at("signal") == a.reset.c_str() && rise != a.active_low);
  }
  info["supported_clock"] = supported;
  auto &ports = info.at("ports").as_object();
  bool output = false;
  for(auto &entry : ports)
  {
    auto &p = entry.value().as_object();
    auto &type = p.at("type");
    require(
      (p.at("direction") == "input" || p.at("direction") == "output") &&
        (type == "verilog_unsignedbv" || type == "unsignedbv" ||
         type == "bool" || type == "signedbv" || type == "verilog_signedbv"),
      "unsupported port");
    output |= p.at("direction") == "output";
  }
  require(output && a.clock != a.reset, "invalid interface");
  for(auto &n : {a.clock, a.reset})
  {
    auto &p = ports.at(n).as_object();
    require(
      p.at("direction") == "input" && p.at("width").as_int64() == 1,
      "invalid clock/reset");
  }
  return info;
}
static object
verify(settings a, fs::path dir, string text, const obligationst &plan)
{
  fs::create_directory(dir);
  write(dir / "reference.sv", read(a.ref));
  write(dir / "candidate.sv", text);
  auto info = describe(dir, a, a.top, {"reference.sv"}),
       other = describe(dir, a, a.top, {"candidate.sv"});
  require(info.at("ports") == other.at("ports"), "interface mismatch");
  auto &ports = info.at("ports").as_object();
  for(auto &c : a.controls)
    require(
      c != a.clock && ports.at(c).as_object().at("direction") == "input",
      "invalid control");
  object parent, integrated;
  bool context = !a.parent.empty();
  if(context)
  {
    write(dir / "parent.sv", read(a.parent));
    parent = describe(dir, a, a.parent_top, {"reference.sv", "parent.sv"});
    integrated = describe(dir, a, a.parent_top, {"candidate.sv", "parent.sv"});
    require(
      parent.at("ports") == integrated.at("ports"),
      "parent interface mismatch");
    for(auto *design : {&parent, &integrated})
    {
      auto &instances = design->at("instances").as_object();
      require(
        instances.contains(a.instance) &&
          instances.at(a.instance) == a.top.c_str() &&
          count_if(
            instances.begin(),
            instances.end(),
            [&](auto &e) { return e.value() == a.top.c_str(); }) == 1,
        "expected one target instance of the selected component");
    }
  }
  for(const auto &n : a.initial)
    for(auto design : {&info, &other})
    {
      auto &p = design->at("ports").as_object().at(n).as_object();
      auto &init = design->at("initialized").as_array();
      require(
        p.at("direction") == "output" &&
          design->at("state").as_object().at(n) == p.at("width") &&
          find(init.begin(), init.end(), j::value(n)) == init.end(),
        "invalid initial coupling");
    }
  // EBMC abstracts cyclic wire slices with independent nondeterminism
  // and samples edge-sensitive logic in lockstep. Raw diagnostics for
  // those abstractions cannot establish a deployable specialization.
  bool cycles = false, clocks = false;
  for(auto design : {&info, &other, &parent, &integrated})
    if(!design->empty())
    {
      cycles |= design->at("cyclic").as_bool();
      clocks |= !design->at("supported_clock").as_bool();
    }
  auto keys = obligations(a, info);
  map<string, string> checks;
  j::array attempts;
  auto invoke = [&](string name, strings args, string key = "")
  {
    if(!key.empty())
      a.add_inputs(args);
    args.insert(args.begin(), "ebmc");
    auto start = chrono::steady_clock::now();
    requestt request{a, info, other, parent, key};
    int code = worker(
      dir, name + ".log", args, a.timeout, key.empty() ? nullptr : &request);
    if(code == 4)
      throw runtime_error("invalid predicate or external contracts");
    attempts.push_back(
      {{"name", name},
       {"command", j::value_from(args)},
       {"exit", code},
       {"seconds",
        chrono::duration<double>(chrono::steady_clock::now() - start)
          .count()}});
    return code;
  };
  object derived;
  for(auto &key : keys)
  {
    auto &status = checks[key];
    string stronger = key == "conditional" ? "queue_local"
                      : (key == "parent_guarantee" || key == "composed")
                        ? "queue_parent"
                        : "";
    if(
      !stronger.empty() && checks.count(stronger) && checks.at(stronger) == yes)
    {
      status = yes;
      derived[key] = stronger;
      continue;
    }
    status = unknown;
    for(auto &engine : a.engines)
    {
      if(
        (key == "queue_parent" || key == "queue_local") &&
        (engine == "bdd" || engine == "ic3" || engine == "bmc"))
        continue;
      requestt req{a, info, other, parent, key};
      strings cmd = {"reference.sv"};
      if(req.integrated())
        cmd.push_back("parent.sv");
      string name = key + "-" + engine;
      cmd.insert(
        cmd.end(),
        {"--top",
         req.integrated() ? a.parent_top : a.top,
         "--property",
         "vrs_product." + key,
         "--trace",
         "--json-result",
         name + ".json"});
      if(engine == "ic3" || engine == "bdd")
        cmd.push_back("--" + engine);
      else
      {
        cmd.insert(cmd.end(), {"--bound", to_string(a.bound)});
        if(engine != "bmc")
        {
          cmd.push_back("--k-induction");
          if(engine != "kind")
            cmd.push_back("--" + engine);
        }
      }
      int code = invoke(name, cmd, key);
      if(code == 10)
        status = no;
      if(!code && engine != "bmc")
        status = yes;
      if(status != unknown)
        break;
    }
  }
  if(
    a.relate && checks["state_invariant"] == yes &&
    checks["conditional"] == unknown)
    checks["conditional"] = yes;
  if(!a.compare.empty())
    checks["contract_equivalence"] =
      combine(checks["forward_implies"], checks["reverse_implies"]);
  strings required;
  for(auto &o : plan)
    if(o.required)
      required.push_back(o.property);
  int goals = max<size_t>(1, a.covers.size());
  if(context)
  {
    for(int i = 0; i < goals; i++)
    {
      string key = "never_parent_" + to_string(i),
             dest = "parent_cover_" + to_string(i);
      checks[dest] = checks[key] == yes  ? no
                     : checks[key] == no ? yes
                                         : unknown;
      checks.erase(key);
    }
  }
  strings suggested;
  if(context && a.controls.empty())
  {
    // A reachable post-reset sample witnesses a satisfiable external input
    // predicate. It can be repeated indefinitely because it is memoryless.
    bool witnessed = checks["parent_cover_0"] == yes;
    checks["realizability"] = witnessed ? checks["parent_guarantee"] : unknown;
    checks["consistency"] = checks["realizability"] == yes ? yes : unknown;
    for(int i = 0; i < goals; i++)
      checks["cover_" + to_string(i)] = checks["parent_cover_" + to_string(i)];
  }
  else
  {
    checks["consistency"] = checks["realizability"] = unknown;
    for(int i = 0; i < goals; i++)
      checks["cover_" + to_string(i)] = unknown;
    if(!invoke(
         "game",
         {"reference.sv",
          "--top",
          a.top,
          "--aiger",
          "--outfile",
          "reference.aag"},
         "game"))
    {
      strings pins, data;
      for(auto &entry : ports)
      {
        auto &p = entry.value().as_object();
        if(p.at("direction") != "input")
          continue;
        string n(entry.key());
        if(n != a.clock && n != a.reset)
          data.push_back(n);
        for(int i = 0; i < p.at("width").as_int64(); i++)
          pins.push_back(n + "[" + to_string(i) + "]");
      }
      auto solve = [&](strings controls)
      {
        save(
          dir / "game.json",
          {{"top", a.top},
           {"controls", j::value_from(controls)},
           {"reset", a.reset},
           {"active_low", a.active_low},
           {"pins", j::value_from(pins)},
           {"goals", goals},
           {"limit", a.bits}});
        if(worker(dir, "solution.json", {"game"}, a.timeout))
          return object{};
        return j::parse(read(dir / "solution.json")).as_object();
      };
      auto solution = solve(a.controls);
      if(!solution.empty())
      {
        checks["consistency"] = solution.at("consistent").as_bool() ? yes : no;
        checks["realizability"] =
          solution.at("realizable").as_bool() ? yes : no;
        for(int i = 0; i < goals; i++)
          checks["cover_" + to_string(i)] =
            solution.at("covers").as_array().at(i).as_bool() ? yes : no;
        if(
          a.controls.empty() && checks["consistency"] == yes &&
          checks["realizability"] == no)
        {
          auto original = read(dir / "game.json");
          for(auto &pin : data)
          {
            auto trial = solve({pin});
            if(trial.empty())
              break;
            auto &hits = trial.at("covers").as_array();
            if(
              trial.at("realizable").as_bool() &&
              all_of(
                hits.begin(), hits.end(), [](auto &v) { return v.as_bool(); }))
            {
              suggested = {pin};
              save(dir / "suggested_strategy.json", trial);
              break;
            }
          }
          write(dir / "game.json", original);
        }
        save(dir / "strategy.json", solution);
      }
      fs::remove(dir / "solution.json");
    }
  }

  object diagnostics;
  if(clocks || cycles)
  {
    diagnostics = {
      {"clock_abstraction", clocks},
      {"cyclic_abstraction", cycles},
      {"engine_checks", j::value_from(checks)}};
    for(auto &entry : checks)
      entry.second = unknown;
    derived.clear();
  }
  string status = yes;
  for(auto &key : required)
    status = combine(status, checks.at(key));
  auto before = info.at("register_bits").as_int64(),
       after = other.at("register_bits").as_int64();
  object report = {
    {"directory", dir.filename().string()},
    {"status", status},
    {"checks", j::value_from(checks)},
    {"proved_by", derived},
    {"required", j::value_from(required)},
    {"scope", context ? "parent" : "conditional"},
    {"register_bits", j::array{before, after}},
    {"improved", after < before},
    {"accepted", status == yes && after < before},
    {"assumptions", j::value_from(a.guards)},
    {"matched_initial", j::value_from(a.initial)},
    {"suggested_controls", j::value_from(suggested)}};
  if(!diagnostics.empty())
    report["diagnostics"] = diagnostics;
  report["metric"] = "component_register_bits";
  report["cost"] = report.at("register_bits");
  if(context || a.metric == "ands" || a.ppa())
  {
    if(context)
      report["parent_register_bits"] =
        j::array{parent.at("register_bits"), integrated.at("register_bits")};
    report["metric"] = a.metric == "cells" ? "parent_generic_cells"
                       : a.metric == "ands"
                         ? (context ? "parent_aig_ands" : "component_aig_ands")
                         : "parent_aig_latches";
    const string field = a.metric == "area"    ? "area_um2"
                         : a.metric == "power" ? "power_mw"
                                               : "delay_ps";
    if(a.ppa())
    {
      report["metric"] =
        string(context ? "parent_fastppa_" : "component_fastppa_") + field;
      report["fastppa"] = {
        {"process", a.process},
        {"clock_hz", stod(a.frequency)},
        {"toggle_rate", stod(a.toggle)}};
    }
    auto measure = [&](bool edited) -> j::value
    {
      string name = edited ? "specialized" : "original";
      string top = context ? a.parent_top : a.top;
      strings sources{edited ? "candidate.sv" : "reference.sv"};
      if(context)
        sources.push_back("parent.sv");
      if(a.metric == "cells")
        require(
          a.includes.empty() && a.defines.empty() && a.dependencies.empty(),
          "cells metric requires self-contained files");
      a.add_inputs(sources);
      if(a.ppa())
      {
        strings args = {
          "fastppa",
          "--top",
          top,
          "--process",
          a.process,
          "--clock-freq",
          a.frequency,
          "--toggle-rate",
          a.toggle};
        args.insert(args.end(), sources.begin(), sources.end());
        auto log = name + ".fastppa.log";
        require(
          worker(dir, log, args, a.timeout) == 0, "FastPPA failed, see " + log);
        auto data = j::parse(read(dir / "metrics.json"));
        fs::rename(dir / "metrics.json", dir / (name + ".fastppa.json"));
        report.at("fastppa").as_object()[name] = data;
        return data.at(field);
      }
      if(a.metric == "cells")
      {
        string script = "read_verilog -sv";
        for(auto &file : sources)
          script += " " + file;
        script += "\nhierarchy -check -top " + top + "\nsynth -flatten -top " +
                  top + "\ncheck -assert\ntee -o " + name +
                  ".stat.json stat -json\n";
        write(dir / (name + ".ys"), script);
        int code =
          worker(dir, name + ".yosys.log", {"yosys", name + ".ys"}, a.timeout);
        require(code == 0, "Yosys unavailable or failed");
        auto stats = j::parse(read(dir / (name + ".stat.json")));
        return stats.at("modules").at("\\" + top).at("num_cells").as_int64();
      }
      sources.insert(
        sources.end(), {"--top", top, "--aiger", "--outfile", name + ".aag"});
      require(invoke(name, sources) == 0, "AIG synthesis failed");
      ifstream input(dir / (name + ".aag"));
      string magic;
      int64_t nodes, pins, latches, outputs, gates;
      require(
        (input >> magic >> nodes >> pins >> latches >> outputs >> gates) &&
          magic == "aag" && latches >= 0 && gates >= 0,
        "invalid AIG header");
      return a.metric == "ands" ? gates : latches;
    };
    report["accepted"] = false;
    report["improved"] = false;
    report["cost"] = nullptr;
    try
    {
      auto old_cost = measure(false), new_cost = measure(true);
      report["cost"] = j::array{old_cost, new_cost};
      bool improved =
        new_cost.to_number<double>() < old_cost.to_number<double>();
      report["improved"] = improved;
      report["accepted"] = status == yes && improved;
      cout << report.at("metric").as_string().c_str() << " " << old_cost
           << " to " << new_cost << "\n";
    }
    catch(const exception &e)
    {
      report["cost_error"] = e.what();
      cerr << e.what() << '\n';
    }
    report["admissible"] = status == yes;
  }
  report["contract"] = {
    {"external", j::value_from(a.external)},
    {"baseline", j::value_from(a.baseline)},
    {"comparison", j::value_from(a.compare)},
    {"controls", j::value_from(a.controls)},
    {"covers",
     j::value_from(a.covers.empty() ? strings{"output activity"} : a.covers)}};
  object inputs;
  for(auto &e : fs::directory_iterator(dir))
    if(e.path().extension() == ".sv")
      inputs[e.path().filename().string()] = digest(e.path());
  report["inputs"] = inputs;
  strings replay = {
    "verify",
    "--top",
    a.top,
    "--clock",
    a.clock,
    "--reset",
    a.reset,
    "--candidate",
    "candidate.sv",
    "--game-bits",
    to_string(a.bits),
    "--bound",
    to_string(a.bound),
    "--timeout",
    to_string(a.timeout)};
  if(context)
    replay.insert(
      replay.end(),
      {"--parent",
       "parent.sv",
       "--parent-top",
       a.parent_top,
       "--instance",
       a.instance});
  if(a.active_low)
    replay.push_back("--reset-active-low");
  if(a.relate)
    replay.push_back("--relate-state");
  auto add = [&](string flag, const strings &values)
  {
    for(auto &x : values)
      replay.insert(replay.end(), {flag, x});
  };
  replay.insert(replay.end(), {"--metric", a.metric});
  if(a.ppa())
    replay.insert(
      replay.end(),
      {"--process",
       a.process,
       "--clock-freq",
       a.frequency,
       "--toggle-rate",
       a.toggle});
  add("--dependency", a.dependencies);
  add("-I", a.includes);
  add("-D", a.defines);
  add("--external", a.external);
  add("--baseline", a.baseline);
  add("--assumption", a.guards);
  add("--compare", a.compare);
  add("--cover", a.covers);
  add("--control", a.controls);
  add("--match-initial", a.initial);
  replay.push_back("reference.sv");
  save(dir / "replay.json", j::value_from(replay));
  save(dir / "attempts.json", attempts);
  for(auto &[key, value] : checks)
    cout << "  " << key << " " << value << "\n";
  if(!suggested.empty())
    cout << "Suggested control (requires approval) " << suggested.front()
         << "\n";
  cout << "Register bits " << before << " to " << after << "\n";
  return report;
}
} // namespace native
namespace native
{
static int run(strings args)
{
  settings a;
  a.verify = args[0] == "verify";
  map<string, strings *> lists = {
    {"--dependency", &a.dependencies},
    {"--external", &a.external},
    {"--assumption", &a.guards},
    {"--compare", &a.compare},
    {"--baseline", &a.baseline},
    {"--cover", &a.covers},
    {"--control", &a.controls},
    {"--match-initial", &a.initial}};
  map<string, string *> names = {
    {"--top", &a.top},
    {"--metric", &a.metric},
    {"--clock", &a.clock},
    {"--reset", &a.reset},
    {"--instance", &a.instance},
    {"--parent-top", &a.parent_top}};
  map<string, int *> nums = {
    {"--budget", &a.budget},
    {"--bound", &a.bound},
    {"--timeout", &a.timeout},
    {"--game-bits", &a.bits},
    {"--max-edits", &a.edits}};
  map<string, fs::path *> paths = {
    {"--candidate", &a.candidate},
    {"--out", &a.out},
    {"--problem", &a.problem},
    {"--parent", &a.parent}};
  if(!a.verify)
  {
    lists["--synthesizer"] = &a.synthesizers;
    names["--strategy"] = &a.strategy;
    names["--transform"] = &a.transform;
  }
  for(size_t i = 1; i < args.size(); i++)
  {
    string k = args[i];
    if(k == "--help")
    {
      cout
        << "vrs " << args[0] << " --top NAME "
        << (a.verify ? "--candidate FILE "
                     : "[--max-edits N] [--budget N] [--strategy "
                       "context|exhaustive|feedback] "
                       "[--transform NAME (default multi_width)] "
                       "[--synthesizer NAME] ")
        << "[--parent FILE] [--parent-top NAME] [--instance NAME] [--problem "
           "JSON] [--dependency FILE] [-I DIR] [-D NAME] FILE\n"
           "  --external P --metric latches|ands|cells|area|delay|power\n  "
           "--process NODE --clock-freq HZ --toggle-rate FRACTION\n  --clock "
           "NAME [--reset-active-low] --reset "
           "NAME "
           "--baseline P --assumption P --compare "
           "P\n"
           "  --cover P (default output activity) --control INPUT (optional)\n"
           "  --match-initial NAME --relate-state --game-bits N --timeout SEC "
           "--bound N\n"
           "  --engines bmc,kind,ic3,bdd (also z3,cvc5,boolector,bitwuzla) "
           "--out DIR\n";
      return 0;
    }
    if(k == "--reset-active-low")
    {
      a.active_low = true;
      continue;
    }
    if(k == "-I" || k == "-D")
    {
      (k == "-I" ? a.includes : a.defines).push_back(args.at(++i));
      continue;
    }
    if(k == "--relate-state")
    {
      a.relate = true;
      continue;
    }
    if(k.find("--") != 0)
    {
      require(a.ref.empty(), "one reference required");
      a.ref = k;
      continue;
    }
    auto pos = k.find('=');
    string v = pos == string::npos ? args.at(++i) : k.substr(pos + 1);
    k = k.substr(0, pos);
    if(k == "--process")
      a.process = v;
    else if(k == "--clock-freq")
      a.frequency = v;
    else if(k == "--toggle-rate")
      a.toggle = v;
    else if(lists.count(k))
      lists[k]->push_back(v);
    else if(names.count(k))
      *names[k] = v;
    else if(paths.count(k))
      *paths[k] = v;
    else if(nums.count(k))
    {
      require(
        regex_match(v, regex("[0-9]+")) && stoi(v) > 0,
        "positive bounds required");
      *nums[k] = stoi(v);
    }
    else if(k == "--engines")
    {
      a.engines.clear();
      istringstream ss(v);
      string e;
      while(getline(ss, e, ','))
      {
        require(
          regex_match(e, regex("bmc|kind|bdd|ic3|z3|cvc5|boolector|bitwuzla")),
          "unknown engine");
        a.engines.push_back(e);
      }
      require(!a.engines.empty(), "missing engine");
    }
    else
      throw runtime_error("unknown option " + k);
  }
  for(auto &path : a.dependencies)
    path = fs::absolute(path).string();
  for(auto &path : a.includes)
    path = fs::absolute(path).string();
  if(a.strategy.empty())
    a.strategy = a.parent.empty() ? "exhaustive" : "context";
  for(auto &[key, n] : names)
    require(
      regex_match(
        *n,
        regex(
          key == "--instance" ? R"([A-Za-z_]\w*(\.[A-Za-z_]\w*)*)"
                              : R"([A-Za-z_]\w*)")) &&
        n->find("vrs_") != 0,
      "invalid " + key);
  require(
    !a.ref.empty() && a.verify == !a.candidate.empty() && a.bits <= 18 &&
      (a.parent.empty() || a.top != a.parent_top),
    "invalid inputs, see --help");
  require(
    a.strategy == "exhaustive" || a.strategy == "feedback" ||
      (a.strategy == "context" && !a.parent.empty()),
    "context strategy requires a parent, or unknown strategy");
  if(a.metric == "auto")
    a.metric = (a.transform == "arithmetic" || a.transform == "mux")
                 ? "ands"
                 : "latches";
  require(
    a.ppa() || a.metric == "ands" || a.metric == "latches" ||
      (a.metric == "cells" && !a.parent.empty()),
    "cells metric requires a parent, or unknown metric");
  auto number = [](const string &value)
  {
    size_t end = 0;
    double x = stod(value, &end);
    require(isfinite(x) && end == value.size(), "invalid numeric parameter");
    return x;
  };
  require(
    regex_match(a.process, regex("(3|7|14|28|45|65|90|130)nm")),
    "invalid FastPPA process");
  require(
    number(a.frequency) > 0 && number(a.toggle) >= 0 && number(a.toggle) <= 1,
    "require a positive frequency and toggle rate in [0,1]");
  if(a.synthesizers.empty())
  {
    static const map<string, string> defaults = {
      {"width", "upper_bits_zero"},
      {"multi_width", "upper_bits_zero"},
      {"mux", "select_branch"},
      {"arithmetic", "constant_factor"},
      {"fifo", "occupancy"},
      {"register_merge", "register_equal"},
      {"identity", "unrestricted"}};
    auto it = defaults.find(a.transform);
    a.synthesizers = {it == defaults.end() ? "high_bit_zero" : it->second};
  }
  if(!a.problem.empty())
  {
    auto problem = j::parse(read(a.problem)).as_object();
    for(auto &entry : problem)
    {
      require(
        entry.key() == "external" || entry.key() == "baseline" ||
          (!a.verify && entry.key() == "alternatives"),
        "unsupported problem field");
      auto &xs = entry.key() == "external"   ? a.external
                 : entry.key() == "baseline" ? a.baseline
                                             : a.alternatives;
      for(auto &x : entry.value().as_array())
        xs.emplace_back(x.as_string());
    }
  }
  require(
    a.external.empty() || !a.parent.empty(),
    "external contract requires a parent");
  if(a.out.empty())
  {
    fs::create_directories("runs");
    char temp[] = "runs/vrs.XXXXXX";
    require(mkdtemp(temp) != nullptr, "cannot create run");
    a.out = temp;
  }
  else
    require(fs::create_directories(a.out), "output exists");
  a.out = fs::absolute(a.out);
  cout << "Artifacts " << a.out.string() << endl;
  object hashes;
  for(auto &path : a.dependencies)
    hashes[path] = digest(path);
  for(auto &p :
      {a.ref, a.candidate, a.problem, a.parent, fs::path("/proc/self/exe")})
    if(!p.empty())
      hashes[p.string()] = digest(p);
  save(
    a.out / "manifest.json",
    {{"argv", j::value_from(args)},
     {"version", EBMC_VERSION},
     {"engine", "linked"},
     {"hashes", hashes}});
  auto test = [&](
                const specializationt &candidate,
                const fs::path &dir,
                const obligationst &plan)
  {
    settings local = a;
    local.guards = candidate.guards;
    const auto &text = candidate.rtl;
    object result;
    try
    {
      result = verify(local, dir, text, plan);
    }
    catch(const exception &e)
    {
      cerr << e.what() << '\n';
      result = {
        {"directory", dir.filename().string()},
        {"assumptions", j::value_from(candidate.guards)},
        {"status", unknown},
        {"accepted", false},
        {"error", e.what()}};
    }
    cout << dir.filename().string() << " "
         << result.at("status").as_string().c_str() << endl;
    return result;
  };
  if(a.verify)
  {
    auto result = test(
      {read(a.candidate), a.guards, {}, "verify", ""},
      a.out / "case-0000",
      proof_plan(a));
    save(a.out / "case-0000" / "report.json", result);
    j::value best;
    if(result.at("accepted").as_bool())
      best = result;
    save(
      a.out / "report.json", {{"results", j::array{result}}, {"best", best}});
    auto &status = result.at("status");
    return status == yes.c_str() ? 0 : status == no.c_str() ? 10 : 2;
  }
  auto propose = [&](strings opts)
  {
    strings cmd = {"propose", "--top", a.top};
    cmd.insert(cmd.end(), opts.begin(), opts.end());
    cmd.push_back("source.sv");
    a.add_inputs(cmd);
    return frontend(a.out, cmd);
  };
  return coordinate(a, propose, test, {weaken_contract}) ? 0 : 2;
}
} // namespace native
int run_native(int argc, const char **argv)
{
  try
  {
    return native::run(native::strings(argv + 1, argv + argc));
  }
  catch(const std::exception &e)
  {
    std::cerr << e.what() << '\n';
    return 2;
  }
}
