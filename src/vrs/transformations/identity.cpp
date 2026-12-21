/*******************************************************************\

Module: Single-file identity baseline

\*******************************************************************/
#include "../proposals.h"

#include <ebmc/ebmc_error.h>

namespace
{
vrs::proposalst<vrs::candidatet> identity(const vrs::contextt &context)
{
  if(context.sources.empty())
    throw ebmc_errort{} << "Identity requires one source file";
  return {{{context.sources.front().text}}, {}};
}
const vrs::transformationt module("identity", identity);
} // namespace
