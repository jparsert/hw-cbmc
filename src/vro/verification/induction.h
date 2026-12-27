#ifndef CPROVER_VRO_INDUCTION_H
#define CPROVER_VRO_INDUCTION_H

#include <algorithm>
#include <chrono>
#include <ostream>
#include <string>
#include <vector>

namespace vro
{
struct attemptt
{
  std::size_t depth;
  std::string status;
  double wall_seconds;
};

struct inductiont
{
  std::size_t first = 1, limit = 1;

  // Each attempt rebuilds the original obligations, including auxiliary
  // lemmas. Only reachable counterexamples count as refutations.
  template <class Check>
  auto run(
    const char *goal,
    std::ostream &out,
    Check check,
    std::vector<attemptt> *attempts = nullptr) const
  {
    for(auto k = first;; k = k > limit / 2 ? limit : 2 * k)
    {
      const auto start = std::chrono::steady_clock::now();
      auto result = check(k);
      if(attempts)
      {
        const std::chrono::duration<double> elapsed =
          std::chrono::steady_clock::now() - start;
        attempts->push_back({k, result.status_as_string(), elapsed.count()});
      }
      out << "Induction " << goal << " k=" << k << " "
          << result.status_as_string() << '\n';
      if(
        k >= limit || !(result.is_inconclusive() || result.is_unknown() ||
                        result.is_proved_with_bound()))
        return result;
    }
  }
};
} // namespace vro
#endif
