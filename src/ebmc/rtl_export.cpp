#include "rtl_export.h"

#include <util/arith_tools.h>
#include <util/bitvector_expr.h>
#include <util/bitvector_types.h>
#include <util/namespace.h>
#include <util/replace_symbol.h>
#include <util/simplify_expr.h>

#include <verilog/expr2verilog.h>
#include <verilog/verilog_types.h>

#include "ebmc_error.h"

#include <cctype>
#include <set>
#include <sstream>

namespace
{
std::size_t width(const typet &type)
{
  if(type.id() == ID_bool)
    return 1;
  if(type.id() != ID_signedbv && type.id() != ID_unsignedbv)
    throw ebmc_errort() << "Unsupported RTL type " << type.id();
  return to_bitvector_type(type).get_width();
}

std::string declaration(const typet &type)
{
  return std::string(type.id() == ID_signedbv ? "signed " : "") +
         (type.id() == ID_bool
            ? ""
            : "[" + std::to_string(width(type) - 1) + ":0] ");
}

std::size_t offset(const typet &type)
{
  return type.id() == ID_array ? type.get_size_t(ID_offset) : 0;
}

struct writert
{
  const transition_systemt &system;
  namespacet ns;
  rtl_exportt result;
  std::ostringstream declarations, body;
  std::set<std::string> used;
  std::set<irep_idt> states, inputs;
  std::map<irep_idt, irep_idt> aliases;
  std::map<exprt, std::string> temps;
  std::size_t count = 0;
  std::string clock;

  writert(const transition_systemt &system, std::string clock)
    : system(system), ns(system.symbol_table), clock(std::move(clock))
  {
    for(const auto &state : system.state_variables())
      states.insert(state.identifier());
  }

  std::string fresh()
  {
    for(;;)
    {
      auto name = "vro_n" + std::to_string(count++);
      if(used.insert(name).second)
        return name;
    }
  }

  std::string signal(const irep_idt &id)
  {
    auto &name = result.names[id];
    if(name.empty())
    {
      name = fresh();
      const auto &type = ns.lookup(id).type;
      declarations << "  " << (states.count(id) ? "reg " : "wire ");
      if(type.id() == ID_array)
      {
        const auto &array = to_array_type(type);
        const auto size = numeric_cast<std::size_t>(array.size());
        if(!size || !*size)
          throw ebmc_errort() << "Expected finite RTL array";
        declarations << declaration(array.element_type()) << name << " ["
                     << offset(type) << ":" << (offset(type) + *size - 1)
                     << "];\n";
      }
      else
        declarations << declaration(type) << name << ";\n";
    }
    return name;
  }

  std::string constant(const exprt &e)
  {
    if(e.is_true() || e.is_false())
      return e.is_true() ? "1'b1" : "1'b0";
    const auto value = numeric_cast<mp_integer>(e);
    if(!value)
      throw ebmc_errort() << "Nonbinary RTL literal " << e.type().id() << " " << e.get(ID_value);
    const auto bits = width(e.type());
    const auto unsigned_value = *value < 0 ? *value + power(2, bits) : *value;
    std::ostringstream text;
    text << bits << (e.type().id() == ID_signedbv ? "'sd" : "'d")
         << unsigned_value;
    return text.str();
  }

  // Materialise every operation at its IR width. This prevents Verilog
  // context sizing from leaking through casts and gives selects a net.
  std::string emit(const exprt &e)
  {
    if(e.id() == ID_symbol)
      return signal(to_symbol_expr(e).identifier());
    auto found = temps.find(e);
    if(found != temps.end())
      return found->second;
    const auto id = e.id();
    std::string rhs;
    if(id == ID_constant)
      rhs = constant(e);
    else if(id == ID_typecast)
    {
      const auto &op = to_typecast_expr(e).op();
      rhs = emit(op);
      if(e.type().id() == ID_bool && width(op.type()) > 1)
        rhs = "|" + rhs;
    }
    else if(id == ID_div)
    {
      const auto folded = simplify_expr(e, ns);
      if(!folded.is_constant())
        throw ebmc_errort() << "Unsupported nonconstant RTL division";
      rhs = constant(folded);
    }
    else if(id == ID_zero_extend)
    {
      // A one-element concatenation is unsigned even for a signed input.
      rhs = "{" + emit(to_zero_extend_expr(e).op()) + "}";
    }
    else if(id == ID_replication)
    {
      const auto &rep = to_replication_expr(e);
      const auto copies = numeric_cast<std::size_t>(rep.times());
      const auto bits = width(rep.op().type());
      if(!copies || !*copies || !bits || width(e.type()) % bits != 0 ||
         width(e.type()) / bits != *copies)
        throw ebmc_errort() << "Invalid RTL replication width or count";
      rhs = "{" + std::to_string(*copies) + "{" + emit(rep.op()) + "}}";
    }
    else if(id == ID_xor)
    {
      for(const auto &op : e.operands())
        rhs += (rhs.empty() ? "" : " ^ ") + emit(op);
    }
    else if(id == ID_index)
    {
      const auto &v = e.operands().at(0);
      const auto &idx = e.operands().at(1);
      const auto pos = numeric_cast<std::size_t>(idx);
      auto index = pos ? std::to_string(*pos) : emit(idx);
      if(offset(v.type()))
        index += " + " + std::to_string(offset(v.type()));
      rhs = emit(v) + "[" + index + "]";
    }
    else if(id == ID_extractbit || id == ID_extractbits)
    {
      const auto &v = e.operands().at(0);
      const auto &idx = e.operands().at(1);
      const auto n = numeric_cast<std::size_t>(idx);
      if(!n && id == ID_extractbit && width(v.type()) > 1)
        rhs = emit(v) + "[" + emit(idx) + "]";
      else
      {
        if(!n || *n > width(v.type()) || width(e.type()) > width(v.type()) - *n)
          throw ebmc_errort() << "Unsupported RTL select";
        rhs = emit(v);
        if(v.type().id() != ID_bool)
          rhs += "[" + std::to_string(*n + width(e.type()) - 1) + ":" +
                 std::to_string(*n) + "]";
      }
    }
    else
    {
      static const std::set<irep_idt> supported = {
        ID_plus,         ID_minus,
        ID_mult,         ID_unary_minus,
        ID_bitnot,       ID_bitand,
        ID_bitor,        ID_bitxor,
        ID_not,          ID_and,
        ID_or,           ID_equal,
        ID_notequal,     ID_lt,
        ID_le,           ID_gt,
        ID_ge,           ID_shl,
        ID_lshr,         ID_ashr,
        ID_if,           ID_concatenation,
        ID_reduction_or, ID_reduction_and,
        ID_reduction_nand, ID_reduction_nor,
        ID_reduction_xor};
      if(!supported.count(id))
        throw ebmc_errort() << "Unsupported RTL expression " << id;
      auto flat = e;
      for(auto &op : flat.operands())
        op = symbol_exprt(emit(op), op.type());
      rhs = expr2verilog(flat, ns);
    }
    const auto name = fresh();
    declarations << "  wire " << declaration(e.type()) << name << ";\n";
    body << "  assign " << name << " = " << rhs << ";\n";
    temps.emplace(e, name);
    return name;
  }

  // Initial predicates often contain constant slices from a concatenated
  // assignment. Only constrain the selected state bits / memory elements.
  void initialise(const exprt &lhs, const exprt &rhs)
  {
    const auto value = simplify_expr(rhs, ns);
    if(!value.is_constant())
      throw ebmc_errort() << "Unsupported symbolic RTL initializer " << value.id();

    const exprt *base = &lhs;
    std::string select;
    if(lhs.id() == ID_index || lhs.id() == ID_extractbit ||
       lhs.id() == ID_extractbits)
    {
      base = &lhs.operands().at(0);
      const auto pos = numeric_cast<std::size_t>(
        simplify_expr(lhs.operands().at(1), ns));
      if(!pos)
        throw ebmc_errort() << "Unsupported symbolic initial index";
      if(base->type().id() == ID_array)
      {
        const auto size = numeric_cast<std::size_t>(
          to_array_type(base->type()).size());
        if(!size || *pos >= *size)
          throw ebmc_errort() << "Initial array index out of bounds";
        select = "[" + std::to_string(*pos + offset(base->type())) + "]";
      }
      else
      {
        const auto bits = width(base->type());
        const auto len = width(lhs.type());
        if(*pos >= bits || len > bits - *pos)
          throw ebmc_errort() << "Initial bit selection out of bounds";
        if(base->type().id() != ID_bool)
          select = "[" + std::to_string(*pos + len - 1) + ":" +
                   std::to_string(*pos) + "]";
      }
    }
    if(base->id() != ID_symbol || !states.count(base->get(ID_identifier)))
      throw ebmc_errort() << "Unsupported initial state destination " << lhs.id();
    body << "  initial " << signal(base->get(ID_identifier)) << select << " = "
         << constant(value) << ";\n";
  }

  // Follow only direct port connections. A gated clock or reset must
  // never silently become the sampling input.
  irep_idt input_of(irep_idt id) const
  {
    std::set<irep_idt> visited;
    while(!inputs.count(id))
    {
      const auto it = aliases.find(id);
      if(it == aliases.end() || !visited.insert(id).second)
        throw ebmc_errort() << "Unsupported clock/reset source " << id;
      id = it->second;
    }
    return id;
  }

  // Split a sampled next-state expression into its two reset cofactors.
  // Emit the reset branch directly so synthesis recognises the async FF.
  bool event_control(const equal_exprt &eq, const std::string &name)
  {
    const auto id = eq.lhs().get(ID_identifier);
    const auto &raw = eq.find("#verilog_event_control");
    if(raw.is_nil())
      throw ebmc_errort() << "Missing or conflicting event controls for " << id;
    const auto &guard = static_cast<const exprt &>(raw);
    std::vector<exprt> events;
    if(guard.id() == ID_verilog_event)
      events.assign(guard.operands().begin(), guard.operands().end());
    else
      events.push_back(guard);
    if(events.empty() || events.size() > 2)
      throw ebmc_errort() << "Unsupported event list for " << id;
    std::vector<irep_idt> ports;
    for(const auto &event : events)
    {
      if((event.id() != ID_posedge && event.id() != ID_negedge) ||
         event.operands().size() != 1 || event.operands()[0].id() != ID_symbol)
        throw ebmc_errort() << "Unsupported edge control for " << id;
      const auto port = input_of(event.operands()[0].get(ID_identifier));
      if(width(ns.lookup(port).type) != 1)
        throw ebmc_errort() << "Non-scalar event control for " << id;
      ports.push_back(port);
    }
    if(clock.empty())
    {
      for(std::size_t i = 0; i < events.size(); ++i)
        if(events[i].id() == ID_posedge)
        {
          if(!clock.empty())
            throw ebmc_errort() << "Ambiguous positive clock edges for " << id;
          clock = signal(ports[i]);
        }
    }
    const auto c = signal(ports.front()) == clock ? 0u : 1u;
    if(c >= ports.size() || signal(ports[c]) != clock ||
       events[c].id() != ID_posedge)
      throw ebmc_errort() << "Unsupported or mismatched clock for " << id;
    const auto &origin = eq.get("#vro_state_origin");
    result.origins[id] = origin.empty() ? id : origin;
    result.events[id] = clock;
    if(events.size() == 1)
      return false;
    const auto r = 1u - c;
    if(ports[r] == ports[c])
      throw ebmc_errort() << "Unsupported asynchronous control for " << id;
    const auto reset = signal(ports[r]);
    const bool high = events[r].id() == ID_posedge;
    const auto cofactor = [&](exprt expr, bool asserted)
    {
      replace_symbolt replace;
      const auto bind = [&](const irep_idt &key)
      {
        const auto symbol = ns.lookup(key).symbol_expr();
        replace.insert(symbol, from_integer(asserted == high ? 1 : 0, symbol.type()));
      };
      auto key = events[r].operands()[0].get(ID_identifier);
      bind(key);
      while(key != ports[r])
      {
        key = aliases.at(key);
        bind(key);
      }
      replace(expr);
      return simplify_expr(std::move(expr), ns);
    };
    const auto edge = (high ? "posedge " : "negedge ") + reset;
    result.events[id] += " " + edge;
    const auto write = [&](const std::string &dest, const exprt &rhs)
    {
      const auto active = cofactor(rhs, true);
      if(!active.is_constant())
        throw ebmc_errort() << "Nonconstant asynchronous reset for " << id;
      const auto value = constant(active);
      const auto data = emit(cofactor(rhs, false));
      result.events[id] += " " + value;
      body << "  always @(posedge " << clock << " or " << edge << ")\n"
           << "    if (" << (high ? "" : "!") << reset << ") " << dest
           << " <= " << value << ";\n    else " << dest << " <= " << data << ";\n";
    };
    if(eq.lhs().type().id() == ID_array)
    {
      if(eq.rhs().id() != ID_array)
        throw ebmc_errort() << "Unsupported asynchronous memory update " << id;
      auto i = offset(eq.lhs().type());
      for(const auto &part : eq.rhs().operands())
        write(name + "[" + std::to_string(i++) + "]", part);
    }
    else
      write(name, eq.rhs());
    return true;
  }

  void equations(const exprt &e, const irep_idt &kind)
  {
    if(e.is_true())
      return;
    if(e.id() == ID_and)
    {
      for(const auto &op : e.operands())
        equations(op, kind);
      return;
    }
    if(e.id() != ID_equal)
      throw ebmc_errort() << "Unsupported RTL constraint " << e.id();
    const auto &eq = to_equal_expr(e);
    const auto &lhs = eq.lhs();
    const bool next = kind == ID_trans;
    if(kind == ID_init)
    {
      initialise(lhs, eq.rhs());
      return;
    }
    if(!next && lhs.id() == ID_concatenation)
    {
      std::string destination;
      for(const auto &part : lhs.operands())
      {
        if(part.id() != ID_symbol)
          throw ebmc_errort() << "Unsupported concatenated RTL destination";
        destination += (destination.empty() ? "" : ", ") +
                       signal(to_symbol_expr(part).identifier());
      }
      const auto value = emit(eq.rhs());
      body << "  assign {" << destination << "} = " << value << ";\n";
      return;
    }
    if(lhs.id() != (next ? ID_next_symbol : ID_symbol))
      throw ebmc_errort() << "Unsupported RTL driver " << lhs.id();
    const auto id = lhs.get(ID_identifier);
    const auto name = signal(id);
    if(next && event_control(eq, name))
      return;
    if(!next && eq.rhs().id() == ID_symbol)
      aliases.emplace(id, eq.rhs().get(ID_identifier));
    if(lhs.type().id() == ID_array)
    {
      // Preserve a guarded single-port memory write without imposing
      // initial values on any of the untouched words.
      if(next && eq.rhs().id() == ID_if)
      {
        const auto &update = to_if_expr(eq.rhs());
        const auto &write = update.true_case();
        const auto &held = update.false_case();
        if(
          write.id() == ID_with && write.operands().size() == 3 &&
          held.id() == ID_symbol && held.get(ID_identifier) == id &&
          write.operands()[0] == held)
        {
          const auto enable = emit(update.cond());
          auto index = emit(write.operands()[1]);
          if(offset(lhs.type()))
            index += " + " + std::to_string(offset(lhs.type()));
          const auto value = emit(write.operands()[2]);
          body << "  always @(posedge " << clock << ") if (" << enable
               << ") " << name << "[" << index << "] <= " << value << ";\n";
          return;
        }
      }
      if(eq.rhs().id() != ID_array)
        throw ebmc_errort() << "Unsupported RTL array update " << eq.rhs().id();
      std::size_t i = offset(lhs.type());
      for(const auto &part : eq.rhs().operands())
      {
        const auto value = emit(part);
        if(next)
          body << "  always @(posedge " << clock << ") ";
        else
          body << "  assign ";
        body << name << "[" << i++ << "]" << (next ? " <= " : " = ") << value
             << ";\n";
      }
      return;
    }
    const auto rhs = emit(eq.rhs());
    if(next)
      body << "  always @(posedge " << clock << ") " << name << " <= ";
    else
      body << "  assign " << name << " = ";
    body << rhs << ";\n";
  }

  rtl_exportt run()
  {
    std::ostringstream header;
    header << "module vro_top(";
    bool first = true, found_clock = false;
    for(const auto &port : to_module_type(system.main_symbol->type).ports())
    {
      const auto id = port.identifier();
      const auto name = port.get_string("#name");
      if(
        name.empty() ||
        std::isdigit(static_cast<unsigned char>(name.front())) ||
        name.front() == '$' || !used.insert(name).second ||
        name.find_first_not_of(
          "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_$") !=
          std::string::npos ||
        port.input() == port.output())
        throw ebmc_errort() << "Unsupported RTL port " << name;
      result.names[id] = name;
      if(port.input())
        inputs.insert(id);
      if(name == clock && port.input() && width(port.type()) == 1)
        found_clock = true;
      header << (first ? "" : ", ") << name;
      first = false;
      declarations << "  " << (port.input() ? "input " : "output ")
                   << (states.count(id) ? "reg " : "")
                   << declaration(port.type()) << name << ";\n";
    }
    if(!clock.empty() && !found_clock)
      throw ebmc_errort() << "Expected a scalar input clock: " << clock;
    equations(system.trans_expr.init(), ID_init);
    equations(system.trans_expr.invar(), ID_symbol);
    equations(system.trans_expr.trans(), ID_trans);
    result.clock = clock;
    result.text =
      header.str() + ");\n" + declarations.str() + body.str() + "endmodule\n";
    return std::move(result);
  }
};
} // namespace
rtl_exportt
export_rtl(const transition_systemt &model, const std::string &clock)
{
  return writert(model, clock).run();
}
