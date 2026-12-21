#include "specialization.h"

#include "../narrowing.h"

namespace
{
template <unsigned min_reduction>
void widths(const vrs::contextt &c, const vrs::emitt &emit)
{
  // Ascending width guarantees every smaller alternative is tried first
  // within a site. Never assume equivalence is monotone in expression width.
  for(const auto &site : vrs::narrowing_sites(c))
    for(unsigned width = 1; width + min_reduction <= site.high + 1; ++width)
    {
      emit(
        site.apply(c, width),
        vrs::equal(
          verilog_non_indexed_part_select_exprt(
            verilog_identifier_exprt(site.name),
            vrs::literal(site.high),
            vrs::literal(width),
            typet{}),
          vrs::literal(0)));
    }
}
const vrs::specialization_modulet<widths<1>> module("width", "upper_bits_zero");
const vrs::transformationt multi_width(
  "multi_width",
  vrs::specialization_modulet<widths<2>>::propose_edits);
} // namespace
