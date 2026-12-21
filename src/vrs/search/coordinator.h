#ifndef VRS_COORDINATOR_H
#define VRS_COORDINATOR_H
#include <functional>
#include <optional>

#include "../verification/native.h"
namespace native
{
struct specializationt
{
  std::string rtl;
  strings guards;
  std::vector<size_t> edits;
  std::string origin, predecessor;
};

struct obligationt
{
  std::string property, status;
  bool required;
  fs::path evidence;
};

std::optional<uint64_t> maximum(const obligationt &, const std::string &);
using obligationst = std::vector<obligationt>;
obligationst proof_plan(const settings &);

struct factt
{
  specializationt candidate;
  std::string directory;
  obligationst obligations;
  object report;
  const obligationt *find(const std::string &) const;
};

using knowledge_baset = std::vector<factt>;
struct search_contextt
{
  const settings &problem;
  const knowledge_baset &knowledge;
  const factt &current;
};

// Modules can change the hardware, contract, or both. Every distinct pair
// returns to the verifier. No proposal carries a proof status.
using refinementt =
  std::function<std::vector<specializationt>(const search_contextt &)>;
// The coordinator supplies a read-only view of the current proof results.
std::vector<specializationt> weaken_contract(const search_contextt &);
std::optional<specializationt>
context_range(const search_contextt &, const std::string &);
using proposert = std::function<object(strings)>;
using verifiert = std::function<
  object(const specializationt &, const fs::path &, const obligationst &)>;
bool coordinate(
  const settings &,
  const proposert &,
  const verifiert &,
  const std::vector<refinementt> &extensions = {});
} // namespace native
#endif
