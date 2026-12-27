/*******************************************************************\

Module: VRO signal inspection

\*******************************************************************/

#include "inspect.h"

#include <util/find_symbols.h>
#include <util/json.h>

#include <ebmc/ebmc_error.h>
#include <verilog/verilog_bits.h>

#include <algorithm>
#include <ostream>

namespace vro
{
static signal_infot describe(const symbol_exprt &symbol, const exprt *update)
{
  signal_infot info{symbol, verilog_bits_opt(symbol.type()), {}, {}};
  if(update)
  {
    info.update = *update;
    const auto ids = find_symbol_identifiers(*update);
    info.dependencies.assign(ids.begin(), ids.end());
    std::sort(
      info.dependencies.begin(),
      info.dependencies.end(),
      [](const auto &a, const auto &b) { return id2string(a) < id2string(b); });
  }
  return info;
}

inspectiont inspect(const designt &design, const irep_idt &target)
{
  inspectiont result;
  const auto states = design.system.state_variables();
  result.total_states = states.size();
  result.total_wires = design.wire_equations().size();
  for(const auto &state : states)
  {
    if(auto bits = verilog_bits_opt(state.type()))
      result.known_state_bits += *bits;
    else
      ++result.unknown_widths;
    if(target.empty() || target == state.identifier())
      result.states.push_back(describe(state, design.update(state)));
  }
  for(const auto &eq : design.wire_equations())
  {
    const auto &wire = to_symbol_expr(eq.lhs());
    if(target.empty() || target == wire.identifier())
      result.wires.push_back(describe(wire, &eq.rhs()));
  }
  if(!target.empty() && result.states.empty() && result.wires.empty())
    throw ebmc_errort() << "Unknown state or wire identifier: " << target;
  for(auto rows : {&result.states, &result.wires})
    std::stable_sort(
      rows->begin(),
      rows->end(),
      [](const auto &a, const auto &b)
      {
        return id2string(a.symbol.identifier()) <
               id2string(b.symbol.identifier());
      });
  return result;
}

static json_arrayt as_json(const std::vector<signal_infot> &signals)
{
  json_arrayt rows;
  for(const auto &info : signals)
  {
    json_objectt row;
    row["id"] = json_stringt(id2string(info.symbol.identifier()));
    row["type"] = json_stringt(info.symbol.type().id_string());
    row["bits"] = jsont();
    row["update"] = jsont();
    if(info.bits)
      row["bits"] = json_numbert(integer2string(*info.bits));
    if(info.update)
      row["update"] = json_stringt(info.update->id_string());
    json_arrayt deps;
    for(const auto &dep : info.dependencies)
      deps.push_back(json_stringt(id2string(dep)));
    row["dependencies"] = std::move(deps);
    rows.push_back(std::move(row));
  }
  return rows;
}

void print(const inspectiont &report, bool json, std::ostream &out)
{
  if(json)
  {
    json_objectt result;
    result["mode"] = json_stringt("inspection");
    result["total_states"] = json_numbert(std::to_string(report.total_states));
    result["total_wire_equations"] =
      json_numbert(std::to_string(report.total_wires));
    result["known_state_bits"] =
      json_numbert(integer2string(report.known_state_bits));
    result["unknown_widths"] =
      json_numbert(std::to_string(report.unknown_widths));
    result["states"] = as_json(report.states);
    result["wires"] = as_json(report.wires);
    out << result << '\n';
    return;
  }
  out << "VRO inspection (no optimisation or proof)\nState variables: "
      << report.total_states
      << "\nKnown state bits: " << report.known_state_bits
      << "\nUnknown state widths: " << report.unknown_widths
      << "\nWire equations: " << report.total_wires << '\n';
  for(auto rows : {&report.states, &report.wires})
    for(const auto &info : *rows)
    {
      out << (rows == &report.states ? "state " : "wire  ")
          << info.symbol.identifier() << "  " << info.symbol.type().id()
          << "  bits=" << (info.bits ? integer2string(*info.bits) : "?")
          << "  update="
          << (info.update ? info.update->id_string() : "unavailable") << '\n';
      for(const auto &dep : info.dependencies)
        out << "  reads " << dep << '\n';
    }
}
} // namespace vro
