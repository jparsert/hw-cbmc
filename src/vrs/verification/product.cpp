#include "product.h"

#include <util/arith_tools.h>
#include <util/expr_util.h>
#include <util/namespace.h>
#include <util/std_expr.h>

#include <temporal-logic/normalize_property.h>
#include <trans-word-level/next_symbol.h>
#include <verilog/sva_expr.h>
#include <verilog/verilog_lowering.h>
#include <verilog/verilog_parser.h>
#include <verilog/verilog_typecheck_expr.h>

#include <set>
#include <sstream>

#include "../ast.h"

namespace native
{
using namespace std;

strings obligations(const settings &a, const object &info)
{
  strings keys = {"unconditional"};
  bool ring = a.transform == "fifo" && !info.at("rings").as_array().empty();
  if(ring)
    keys.push_back("queue_local");
  keys.push_back("conditional");
  if(a.relate)
    keys.push_back("state_invariant");
  if(!a.compare.empty())
    keys.insert(keys.end(), {"forward_implies", "reverse_implies"});
  if(a.guards.size() > 1)
    for(size_t i = 0; i < a.guards.size(); ++i)
      keys.push_back("redundant_" + to_string(i));
  if(!a.parent.empty())
  {
    if(ring)
      keys.push_back("queue_parent");
    keys.insert(keys.end(), {"parent_guarantee", "composed"});
    for(size_t i = 0; i < max<size_t>(1, a.covers.size()); ++i)
      keys.push_back("never_parent_" + to_string(i));
  }
  return keys;
}

namespace
{
class productt
{
  const requestt &r;
  const settings &a;
  transition_systemt &system;
  symbol_tablet &table;
  message_handlert &handler;
  const string top, scope, local;
  const object &design;
  ebmc_propertiest properties;
  exprt first;
  map<irep_idt, irep_idt> renamed;

  symbol_exprt signal(const string &path, bool right = false) const
  {
    irep_idt id = path;
    if(right)
      id = renamed.at(id);
    auto sym = table.lookup(id);
    require(sym != nullptr, "missing signal " + path);
    return sym->symbol_expr();
  }

  // The two elaborations keep their original module names. Rename only
  // candidate symbols in the transition relation. Top inputs are shared.
  void compose(transition_systemt &candidate)
  {
    set<irep_idt> shared;
    for(const auto &port : design.at("ports").as_object())
      if(port.value().as_object().at("direction") == "input")
        shared.insert(scope + "." + string(port.key()));
    candidate.trans_expr.visit_pre(
      [&](exprt &e)
      {
        if(
          e.id() != ID_symbol && e.id() != ID_next_symbol &&
          e.id() != ID_nondet_symbol)
          return;
        auto id = e.get(ID_identifier);
        if(shared.count(id))
        {
          require(table.lookup_ref(id).type == e.type(), "incompatible input");
          renamed[id] = id;
          return;
        }
        if(!renamed.count(id))
        {
          irep_idt fresh = "VRS::candidate::" + id2string(id);
          auto sym = candidate.symbol_table.lookup(id);
          if(sym)
          {
            symbolt copy = *sym;
            copy.name = fresh;
            copy.pretty_name = "candidate." + id2string(sym->display_name());
            copy.module = system.main_symbol->name;
            copy.is_output = false;
            require(table.insert(std::move(copy)).second, "symbol collision");
          }
          else
            require(e.id() == ID_nondet_symbol, "unbound candidate signal");
          renamed.emplace(id, fresh);
        }
        e.set(ID_identifier, renamed.at(id));
      });
    auto &ts = system.trans_expr;
    auto &other = candidate.trans_expr;
    ts.init() = and_exprt(ts.init(), other.init());
    ts.invar() = and_exprt(ts.invar(), other.invar());
    ts.trans() = and_exprt(ts.trans(), other.trans());
  }

  symbol_exprt latch(const string &name, const typet &type)
  {
    symbolt s("VRS::monitor::" + name, type, system.main_symbol->mode);
    s.module = system.main_symbol->name;
    s.base_name = name;
    s.pretty_name = name;
    s.is_state_var = true;
    auto result = s.symbol_expr();
    require(table.insert(std::move(s)).second, "duplicate monitor");
    return result;
  }

  void update(
    const symbol_exprt &s,
    const exprt &next,
    const exprt &init = nil_exprt())
  {
    auto &ts = system.trans_expr;
    if(init.is_not_nil())
      ts.init() = and_exprt(ts.init(), equal_exprt(s, init));
    ts.trans() = and_exprt(ts.trans(), equal_exprt(next_symbol_exprt(s), next));
  }

  // Only predicates supplied at the language boundary are parsed. EBMC
  // resolves each identifier in the actual elaborated instance.
  exprt predicate(const string &source, bool external = false)
  {
    const auto &path = external ? scope : local;
    auto &instance = table.lookup_ref(path);
    auto e = vrs::parse_expr(source, handler);
    e.visit_pre(
      [&](exprt &node)
      {
        if(
          node.id() == ID_hierarchical_identifier ||
          node.id() == ID_function_call)
          throw invalid_argument("nonlocal predicate");
        if(node.id() != ID_verilog_identifier)
          return;
        auto name = id2string(node.get(ID_base_name));
        const auto &ports =
          (external ? r.parent : r.info).at("ports").as_object();
        if(
          name == a.clock ||
          (external ? (!ports.contains(name) ||
                       ports.at(name).as_object().at("direction") != "input")
                    : !table.has_symbol(path + "." + name)))
          throw invalid_argument("invalid predicate signal " + name);
      });
    if(
      verilog_typecheck(
        e,
        instance.value.get(ID_module),
        instance.name,
        default_sv_standard,
        handler,
        namespacet(table)))
      throw invalid_argument("predicate type");
    return verilog_lowering(typecast_exprt::conditional_cast(e, bool_typet{}));
  }
  exprt clauses(const strings &predicates, bool external = false)
  {
    exprt::operandst terms;
    for(auto &p : predicates)
      terms.push_back(predicate(p, external));
    return ::conjunction(terms);
  }
  exprt history(const string &name, const exprt &condition)
  {
    auto past = latch(name, bool_typet{});
    and_exprt holds(past, or_exprt(first, condition));
    update(past, holds, true_exprt());
    return holds;
  }
  exprt same(const string &path, const string &name)
  {
    auto x = signal(path + "." + name), y = signal(path + "." + name, true);
    return equal_exprt(x, typecast_exprt::conditional_cast(y, x.type()));
  }
  exprt observations()
  {
    exprt::operandst terms;
    for(auto &p : design.at("ports").as_object())
      if(p.value().as_object().at("direction") == "output")
        terms.push_back(same(scope, string(p.key())));
    require(!terms.empty(), "no observations");
    return ::conjunction(terms);
  }
  exprt goal(size_t i)
  {
    if(!a.covers.empty())
      return predicate(a.covers.at(i));
    auto ready = latch("ready", bool_typet{});
    update(ready, not_exprt(first), false_exprt());
    exprt::operandst changes;
    for(auto &p : r.info.at("ports").as_object())
      if(p.value().as_object().at("direction") == "output")
      {
        auto pin = signal(local + "." + string(p.key()));
        auto prev = latch("previous." + string(p.key()), pin.type());
        update(prev, pin);
        changes.push_back(notequal_exprt(pin, prev));
      }
    return and_exprt(ready, ::disjunction(changes));
  }
  void check(const string &name, const exprt &body)
  {
    properties.properties.emplace_back();
    auto &p = properties.properties.back();
    p.number = properties.properties.size();
    p.name = name;
    p.identifier = "Verilog::$root." + name;
    p.mode = system.main_symbol->mode;
    p.description = name;
    p.original_expr = sva_always_exprt(or_exprt(first, body));
    p.normalized_expr = normalize_property(p.original_expr);
  }
  // Strengthen induction with a relation over only the occupied portion
  // of the two circular buffers. Pointer addition wraps at its own width.
  exprt queue_relation()
  {
    auto &ring = r.info.at("rings").as_array().at(0).as_object();
    auto pin = [&](const char *name, bool right = false)
    { return signal(local + "." + string(ring.at(name).as_string()), right); };
    auto count = pin("count");
    auto memory = pin("memory", true);
    require(memory.type().id() == ID_array, "expected array storage");
    auto size = numeric_cast_v<unsigned>(
      to_constant_expr(to_array_type(memory.type()).size()));
    require(size > 0 && size <= 256, "large induction relation");
    auto number = [&](unsigned i) { return from_integer(i, count.type()); };
    auto position = [&](bool right, exprt delta)
    {
      auto rd = pin("rd", right);
      return plus_exprt(rd, typecast_exprt::conditional_cast(delta, rd.type()));
    };
    exprt::operandst terms{
      equal_exprt(count, pin("count", true)),
      binary_relation_exprt(count, ID_le, number(size))};
    for(bool right : {false, true})
      terms.push_back(equal_exprt(pin("wr", right), position(right, count)));
    for(unsigned i = 0; i < size; ++i)
    {
      index_exprt lhs(pin("memory"), position(false, number(i)));
      index_exprt rhs(memory, position(true, number(i)));
      terms.push_back(implies_exprt(
        binary_relation_exprt(number(i), ID_lt, count), equal_exprt(lhs, rhs)));
    }
    if(r.integrated())
    {
      strings locals;
      for(auto &entry : r.parent.at("state").as_object())
        if(string(entry.key()).find('.') == string::npos)
          locals.emplace_back(entry.key());
      if(locals.size() == 1)
      {
        auto level = signal(scope + "." + locals.front());
        terms.push_back(equal_exprt(
          typecast_exprt::conditional_cast(level, count.type()), count));
        terms.push_back(same(scope, locals.front()));
      }
    }
    return ::conjunction(terms);
  }
  exprt obligation()
  {
    auto &key = r.key;
    if(r.integrated())
    {
      auto env = history("environment", clauses(a.external, true));
      if(key == "queue_parent")
        return implies_exprt(
          env,
          ::conjunction(
            {history(
               "guarantee", and_exprt(clauses(a.baseline), clauses(a.guards))),
             observations(),
             queue_relation()}));
      if(key == "composed")
        return implies_exprt(env, observations());
      if(key == "parent_guarantee")
        return implies_exprt(
          env,
          history(
            "guarantee", and_exprt(clauses(a.baseline), clauses(a.guards))));
      for(size_t i = 0; i < max<size_t>(1, a.covers.size()); ++i)
        if(key == "never_parent_" + to_string(i))
          return implies_exprt(env, not_exprt(goal(i)));
      throw invalid_argument("unknown parent obligation");
    }
    auto base = history("base", clauses(a.baseline));
    auto accepted = history("accepted", clauses(a.guards));
    if(key == "forward_implies" || key == "reverse_implies")
    {
      auto alt = history("alternative", clauses(a.compare));
      return implies_exprt(
        base,
        key == "forward_implies" ? implies_exprt(accepted, alt)
                                 : implies_exprt(alt, accepted));
    }
    for(size_t i = 0; i < a.guards.size(); ++i)
      if(key == "redundant_" + to_string(i))
      {
        auto rest = a.guards;
        rest.erase(rest.begin() + i);
        return implies_exprt(
          and_exprt(base, history("rest", clauses(rest))), accepted);
      }
    exprt::operandst initials;
    for(auto &name : a.initial)
      initials.push_back(same(local, name));
    auto related = latch("related", bool_typet{});
    update(
      related, if_exprt(first, ::conjunction(initials), related), true_exprt());
    exprt::operandst terms{observations()};
    if(key == "queue_local")
      terms.push_back(queue_relation());
    if(key == "state_invariant")
      for(auto &state : r.info.at("state").as_object())
        if(r.other.at("state").as_object().contains(state.key()))
          terms.push_back(same(local, string(state.key())));
    require(
      key == "conditional" || key == "unconditional" ||
        key == "state_invariant" || key == "queue_local",
      "unknown obligation");
    return implies_exprt(
      ::conjunction(
        {related,
         base,
         key == "unconditional" ? exprt(true_exprt()) : accepted}),
      ::conjunction(terms));
  }

public:
  productt(
    const requestt &r,
    transition_systemt &system,
    message_handlert &handler)
    : r(r),
      a(r.a),
      system(system),
      table(system.symbol_table),
      handler(handler),
      top(r.integrated() ? a.parent_top : a.top),
      scope("Verilog::$root." + top),
      local(r.integrated() ? scope + "." + a.instance : scope),
      design(r.integrated() ? r.parent : r.info)
  {
  }
  ebmc_propertiest build(transition_systemt *candidate)
  {
    auto start = latch("first", bool_typet{});
    first = start;
    if(candidate)
    {
      compose(*candidate);
      auto reset = signal(scope + "." + a.reset);
      // The first step is a shared reset. Further reset inputs are free.
      // An initial constraint on a primary input is not a latch init and
      // is lost by some bit-level backends. Drive the reset pin instead.
      system.trans_expr.visit_post(
        [&](exprt &e)
        {
          if(e.id() == ID_symbol && e.get(ID_identifier) == reset.identifier())
            e = if_exprt(
              first,
              typecast_exprt::conditional_cast(
                from_integer(a.active_low ? 0 : 1, unsignedbv_typet(1)),
                reset.type()),
              reset);
        });
    }
    update(start, false_exprt(), true_exprt());
    if(candidate)
      check("vrs_product." + r.key, obligation());
    else
    {
      check(
        top + ".vrs_safe", and_exprt(clauses(a.baseline), clauses(a.guards)));
      for(size_t i = 0; i < max<size_t>(1, a.covers.size()); ++i)
        check(top + ".vrs_hit" + to_string(i), not_exprt(goal(i)));
    }
    table.get_writeable_ref(system.main_symbol->name).value = system.trans_expr;
    return std::move(properties);
  }
};
} // namespace
ebmc_propertiest product(
  const requestt &request,
  transition_systemt &ref,
  transition_systemt *other,
  message_handlert &handler)
{
  return productt(request, ref, handler).build(other);
}
} // namespace native
