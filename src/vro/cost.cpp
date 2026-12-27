/*******************************************************************\

Module: VRO word-level hardware cost

\*******************************************************************/

#include "cost.h"

#include <util/bitvector_types.h>

#include "design.h"

#include <ostream>

static void count_arithmetic(const exprt &expr, vro::costt &result)
{
  if(
    (expr.id() == ID_mult || expr.id() == ID_plus || expr.id() == ID_minus) &&
    (expr.type().id() == ID_unsignedbv || expr.type().id() == ID_signedbv))
    ++result.arithmetic[{
      expr.id_string(), to_bitvector_type(expr.type()).get_width()}];
  for(const auto &operand : expr.operands())
    count_arithmetic(operand, result);
}

vro::costt
vro::cost(const transition_systemt &system, const technology_dbt &tech)
{
  const vro::designt design(system);
  vro::costt result;
  result.estimate = estimate(
    design.updates(), system.trans_expr, system.state_variables(), tech);
  // Same operating point as the FastPPA CLI defaults.
  result.power = power_estimate(
    result.estimate, tech, 1e9, 0.1 * result.estimate.activity_ratio);
  count_arithmetic(system.trans_expr.invar(), result);
  count_arithmetic(system.trans_expr.trans(), result);
  return result;
}

void vro::print_cost(const char *label, const costt &report, std::ostream &out)
{
  const auto &cost = report.estimate;
  out << label << " FastPPA: area_um2=" << cost.total_area_um2
      << " register_area_um2=" << cost.register_area_um2
      << " combinational_area_um2=" << cost.combinational_area_um2
      << " register_bits=" << cost.register_bits
      << " delay_ps=" << cost.critical_path_ps
      << " energy_fj=" << cost.total_energy_fj
      << " power_mw=" << report.power.total_mw()
      << " operators=" << cost.operator_count;
  for(const auto &entry : report.arithmetic)
    out << " " << entry.first.first << "[" << entry.first.second
        << "]=" << entry.second;
  out << '\n';
}
