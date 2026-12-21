#ifndef CPROVER_VRS_NARROWING_H
#define CPROVER_VRS_NARROWING_H
#include "ast.h"
namespace vrs
{
struct narrowingt
{
  std::size_t item;
  unsigned high;
  std::string name;
  candidatet apply(const contextt &c, unsigned width) const
  {
    return {
      "",
      {{item, resized(c.module.module_items().at(item), width)}},
      name,
      width};
  }
};
std::vector<narrowingt> narrowing_sites(const contextt &);
} // namespace vrs
#endif
