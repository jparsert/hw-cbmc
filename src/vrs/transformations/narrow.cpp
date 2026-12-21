/*******************************************************************\

Module: One-bit unsigned register narrowing

\*******************************************************************/
#include "../narrowing.h"
namespace
{
vrs::proposalst<vrs::candidatet> narrow(const vrs::contextt &context)
{
  vrs::proposalst<vrs::candidatet> result;
  for(const auto &site : vrs::narrowing_sites(context))
    result.proposals.push_back(site.apply(context, site.high));
  return result;
}
const vrs::transformationt module("narrow", narrow);
} // namespace
