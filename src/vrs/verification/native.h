#ifndef VRS_NATIVE_H
#define VRS_NATIVE_H
#include <boost/json.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <vector>
namespace native
{
namespace j = boost::json;
namespace fs = std::filesystem;
using strings = std::vector<std::string>;
using object = j::object;
struct settings
{
  std::string strategy, transform = "multi_width", metric = "auto";
  std::string process = "45nm", frequency = "1e9", toggle = "0.1";
  bool ppa() const
  {
    return metric == "area" || metric == "delay" || metric == "power";
  }
  strings synthesizers, dependencies, includes, defines;
  void add_inputs(strings &args) const
  {
    for(auto &path : includes)
      args.insert(args.end(), {"-I", path});
    for(auto &name : defines)
      args.insert(args.end(), {"-D", name});
    args.insert(args.end(), dependencies.begin(), dependencies.end());
  }
  std::string top, clock = "clk", reset = "reset", parent_top = "controller",
                   instance = "dut";
  fs::path parent, ref, candidate, out, problem;
  strings external, guards, baseline, compare, covers, controls, initial,
    alternatives, engines = {"bmc", "kind", "ic3", "bdd"};
  int bound = 5, timeout = 10, bits = 16, budget = 32, edits = 1;
  bool active_low = false, relate = false, verify = false;
};
std::string read(const fs::path &);
void write(const fs::path &, const std::string &);
void require(bool, const std::string &);
struct requestt
{
  const settings &a;
  const object &info, &other, &parent;
  std::string key;
  bool integrated() const
  {
    return key == "parent_guarantee" || key == "composed" ||
           key == "queue_parent" || key.find("never_parent_") == 0;
  }
};
strings obligations(const settings &, const object &);
} // namespace native
int run_ppa(int, const char **);
int run_native(int, const char **);
int run_engine(int, const char **, const native::requestt *);
int run_frontend(int, const char **);
int run_game();
#endif
