/*******************************************************************\

Module: VRS proposal modules

\*******************************************************************/
#ifndef CPROVER_VRS_PROPOSALS_H
#define CPROVER_VRS_PROPOSALS_H

#include <util/expr.h>
#include <map>
class verilog_module_sourcet;
#include <string>
#include <vector>

class symbol_tablet;
class verilog_rtlt;
class cmdlinet;

namespace vrs
{
struct sourcet
{
  std::string path, text;
};

// Providers may return a pending request for offline completion.
struct replyt
{
  bool pending;
  std::string text;
};

class modelt
{
public:
  virtual ~modelt() = default;
  virtual replyt request(const std::string &prompt) = 0;
};

struct contextt
{
  std::string top, target;
  const verilog_rtlt &rtl;
  const symbol_tablet &symbols;
  const std::vector<sourcet> &sources;
  modelt &model;
  const verilog_module_sourcet &module;
  const class emittert &emitter;
};

struct discoveryt
{
  const contextt &reference;
  const std::string &candidate;
  const std::string &counterexample;
};

// A candidate replaces the design source bundle. A contract is a predicate
// over reference signals. Neither type can carry a verification verdict.
struct candidatet
{
  // External model replies own a complete file. Native edits own changed
  // EBMC module items, keyed by their position in the parsed module.
  std::string systemverilog;
  std::map<std::size_t, exprt> items{};
  std::string signal{};
  unsigned width = 0;
};

struct contractt
{
  std::string predicate;
};

template <typename T>
struct proposalst
{
  std::vector<T> proposals;
  std::string pending_prompt;
};

template <typename Input, typename Output>
class modulet
{
public:
  using functiont = proposalst<Output> (*)(const Input &);
  using registryt = std::multimap<std::string, functiont>;

  modulet(const std::string &name, functiont function)
  {
    entries().emplace(name, function);
  }

  static const registryt &modules()
  {
    return entries();
  }

private:
  static registryt &entries()
  {
    static registryt registry;
    return registry;
  }
};

using transformationt = modulet<contextt, candidatet>;
using assumptiont = modulet<discoveryt, contractt>;

std::string design_prompt(const contextt &);
void list_modules();
void propose(
  const cmdlinet &,
  const verilog_rtlt &,
  const symbol_tablet &,
  const verilog_module_sourcet &);
} // namespace vrs
#endif
