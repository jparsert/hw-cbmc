#include <util/arith_tools.h>
#include <util/find_symbols.h>
#include <util/json.h>
#include <util/simplify_expr.h>
#include <util/std_expr.h>

#include <fastppa/technology_db.h>
#include <verilog/expr2verilog.h>
#include <verilog/verilog_bits.h>

#include "bit_demand.h"
#include "hierarchy.h"
#include "inspect.h"

#include <algorithm>
#include <map>
#include <set>

namespace vro
{
void opportunities(const designt &design, std::ostream &out)
{
  const auto instances = hierarchy(design.system);
  const technology_dbt tech("45nm");
  const std::map<irep_idt, std::string> ops = {
    {ID_mult, "multiply"},
    {ID_plus, "add"},
    {ID_minus, "subtract"},
    {ID_div, "divide"},
    {ID_mod, "modulo"},
    {ID_shl, "shift_left"},
    {ID_lshr, "shift_right"},
    {ID_ashr, "arithmetic_shift_right"},
    {ID_if, "mux"},
    {ID_equal, "equal"},
    {ID_notequal, "not_equal"},
    {ID_lt, "lt"},
    {ID_le, "le"},
    {ID_gt, "gt"},
    {ID_ge, "ge"}};
  auto number = [](auto n) { return json_numbert(std::to_string(n)); };
  auto width = [](const exprt &e)
  {
    auto bits = verilog_bits_opt(e.type());
    return bits ? numeric_cast_v<std::size_t>(*bits) : std::size_t(0);
  };
  auto definitions = [&](auto fn)
  {
    for(const auto &eq : design.wire_equations())
      fn(to_symbol_expr(eq.lhs()), eq.rhs(), false);
    for(const auto &v : design.system.state_variables())
      if(const auto *rhs = design.update(v))
        fn(v, *rhs, true);
  };
  std::map<irep_idt, std::size_t> fanout;
  definitions(
    [&](const auto &, const exprt &rhs, bool)
    {
      for(const auto &id : find_symbol_identifiers(rhs))
        ++fanout[id];
    });
  auto demand = bit_demand(design);
  std::map<exprt, std::size_t> expressions, simplified;
  json_arrayt rows;
  definitions(
    [&](const symbol_exprt &v, const exprt &rhs, bool state)
    {
      const auto id = v.identifier();
      json_arrayt contexts;
      std::string owner, module;
      for(const auto &instance : instances)
        if(instance.contains(id))
        {
          owner = id2string(instance.path);
          module = id2string(instance.module);
          contexts.push_back(json_stringt(owner));
        }
      std::vector<jsont> path, guards;
      auto emit = [&](
                    const exprt &e,
                    const std::string &kind,
                    bool reg,
                    const std::string &role)
      {
        json_objectt row;
        const auto folded = reg ? e : simplify_expr(e, design.ns);
        const auto needed = state ? width(rhs) : demand[id];
        row["definition_width"] = number(width(rhs));
        row["demanded_low_bits"] = number(std::min(needed, width(rhs)));
        row["role"] = json_stringt(role);
        if(!reg)
        {
          row["expression_id"] =
            number(expressions.emplace(e, expressions.size()).first->second);
          row["simplified_id"] =
            number(simplified.emplace(folded, simplified.size()).first->second);
        }
        row["operation"] = json_stringt(kind);
        row["target"] = json_stringt(id2string(id));
        row["instance"] = json_stringt(owner);
        row["module"] = json_stringt(module);
        row["contexts"] = contexts;
        json_arrayt location, activation;
        for(const auto &p : path)
          location.push_back(p);
        for(const auto &g : guards)
          activation.push_back(g);
        row["path"] = std::move(location);
        row["guards"] = std::move(activation);
        row["state_update"] = jsont::json_boolean(state);
        row["fanout"] = number(fanout[id]);
        row["width"] = number(width(e));
        row["type"] = json_stringt(e.type().id_string());
        json_arrayt operands, wires, states;
        auto bits = width(e);
        bool all_variable = true;
        if(!reg)
          for(const auto &arg : e.operands())
          {
            json_objectt operand;
            operand["type"] = json_stringt(arg.type().id_string());
            operand["width"] = number(width(arg));
            operand["operator"] = json_stringt(arg.id_string());
            const auto simple = simplify_expr(arg, design.ns);
            auto source = &arg;
            while(
              (source->id() == ID_typecast || source->id() == ID_zero_extend) &&
              source->operands().size() == 1 &&
              width(source->operands()[0]) < width(*source))
              source = &source->operands()[0];
            operand["pre_extension_width"] = number(width(*source));
            if(simple.is_constant())
            {
              operand["constant"] =
                json_stringt(expr2verilog(simple, design.ns));
              all_variable = false;
            }
            if(
              kind == "equal" || kind == "not_equal" || kind == "lt" ||
              kind == "le" || kind == "gt" || kind == "ge")
              bits = std::max(bits, width(arg));
            operands.push_back(std::move(operand));
          }
        std::set<std::string> names;
        for(const auto &key : find_symbol_identifiers(e))
          names.insert(id2string(key));
        for(const auto &name : names)
        {
          const auto *sym = design.system.symbol_table.lookup(name);
          (sym && sym->is_state_var ? states : wires)
            .push_back(json_stringt(name));
        }
        row["dependencies"] = std::move(wires);
        row["state_dependencies"] = std::move(states);
        row["operands"] = std::move(operands);
        const auto cost = !bits ? operator_costt{}
                          : reg ? tech.register_cost(bits)
                                : tech.operator_cost(e.id(), bits);
        row["area_um2"] = number(cost.area_um2);
        row["delay_ps"] = number(cost.delay_ps);
        row["energy_fj"] = number(cost.energy_fj);
        row["dynamic_mw_proxy"] = number(cost.energy_fj * 0.0001);
        const auto scalar = [](const typet &t)
        {
          return t.id() == ID_unsignedbv || t.id() == ID_signedbv ||
                 t.id() == ID_bool;
        };
        json_arrayt methods;
        std::string reason;
        const bool shift =
          e.id() == ID_shl || e.id() == ID_ashr || e.id() == ID_lshr;
        std::string classification = "variable";
        if(reg)
          classification = "storage";
        else if(folded.is_constant())
          classification = "constant";
        else if(shift)
          classification =
            simplify_expr(e.operands()[1], design.ns).is_constant()
              ? "fixed_shift"
              : "variable_shift";
        else if(!all_variable)
          classification = "constant_operand";
        row["classification"] = json_stringt(classification);
        if(!scalar(rhs.type()) || design.ns.lookup(v).is_input)
          reason = "input_or_unsupported_definition";
        else if(reg)
          reason = "inspect_update_operations";
        else if(folded.is_constant())
          reason = "constant_after_simplification";
        else if(
          shift && variable_shift(e, design.ns) && rhs.type().id() != ID_bool)
          methods.push_back(json_stringt("finite-shift"));
        else if(e.id() == ID_if && scalar(e.type()))
          methods.push_back(json_stringt("branch-elimination"));
        else if(e.id() == ID_mult || e.id() == ID_plus || e.id() == ID_minus)
        {
          methods.push_back(json_stringt("arithmetic-narrowing"));
          if(!state && needed && needed < width(rhs) && path.empty())
            methods.push_back(json_stringt("result-precision"));
          if(e.id() == ID_mult)
          {
            if(
              role == "data" && all_variable &&
              e.type().id() == ID_unsignedbv && e.operands().size() == 2 &&
              e.operands()[0].type() == e.type() &&
              e.operands()[1].type() == e.type() && rhs.type().id() != ID_bool)
              methods.push_back(json_stringt("finite-product"));
            else
              reason =
                role != "data"
                  ? "index_or_distance"
                  : "requires_two_variable_equal_width_unsigned_operands";
          }
        }
        else
          reason = "no_dedicated_rewrite";
        row["methods"] = std::move(methods);
        row["reason"] = json_stringt(reason);
        rows.push_back(std::move(row));
      };
      if(state)
        emit(rhs, "register", true, "storage");
      auto walk =
        [&](auto &self, const exprt &e, const std::string &role) -> void
      {
        const auto it = ops.find(e.id());
        if(it != ops.end())
          emit(e, it->second, false, role);
        for(std::size_t i = 0; i < e.operands().size(); ++i)
        {
          const bool guarded = e.id() == ID_if && i != 0;
          if(guarded)
          {
            const auto &condition = to_if_expr(e).cond();
            guards.push_back(json_stringt(expr2verilog(
              i == 1 ? condition : exprt(not_exprt(condition)), design.ns)));
          }
          path.push_back(number(i));
          auto child_role = role;
          if(
            i == 1 &&
            (e.id() == ID_shl || e.id() == ID_lshr || e.id() == ID_ashr))
            child_role = "shift_distance";
          if(
            i == 1 && (e.id() == ID_extractbit || e.id() == ID_extractbits ||
                       e.id() == ID_index))
            child_role = "index";
          self(self, e.operands()[i], child_role);
          path.pop_back();
          if(guarded)
            guards.pop_back();
        }
      };
      walk(walk, rhs, "data");
    });
  out << rows << '\n';
}
} // namespace vro
