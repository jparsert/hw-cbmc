/*******************************************************************\

Module: Unrestricted environment baseline

\*******************************************************************/
#include "../proposals.h"

namespace
{
vrs::proposalst<vrs::contractt> unrestricted(const vrs::discoveryt &)
{
  return {{{"1'b1"}}, {}};
}
const vrs::assumptiont module("unrestricted", unrestricted);
} // namespace
