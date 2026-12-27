/*******************************************************************\

Module: Direct tests of variant ownership and scoped expression edits

\*******************************************************************/

#include <util/arith_tools.h>
#include <util/bitvector_types.h>
#include <util/config.h>

#include <ebmc/ebmc_error.h>
#include <langapi/mode.h>
#include <verilog/verilog_ebmc_language.h>
#include <verilog/verilog_language.h>
#include <vro/cost.h>
#include <vro/optimization.h>
#include <vro/transformation.h>
#include <vro/variant.h>

#include <cassert>
#include <sstream>

static transition_systemt make_copy()
{
  transition_systemt original;
  symbolt module{"top", typet(ID_module), ID_Verilog};
  original.main_symbol = &original.symbol_table.insert(module).first;
  const symbol_exprt a("a", bool_typet{}), b("b", bool_typet{});
  auto relation = original.trans_expr;
  relation.invar() =
    and_exprt(equal_exprt(a, and_exprt(a, b)), equal_exprt(b, and_exprt(a, b)));
  vro::set_relation(original, std::move(relation));
  auto copy = vro::clone_design(original);
  assert(copy.main_symbol != original.main_symbol);
  return copy;
}

// A faulty optimisation must fail the independent product proof even
// when its own sufficient-condition generator incorrectly returns true.
class faulty_optimizert final : public vro::optimizert
{
public:
  std::vector<vro::proposalt> discover(
    const vro::designt &design,
    const vro::target_filtert &,
    std::optional<unsigned>,
    const vro::range_findert &) const override
  {
    const auto state = design.system.state_variables().at(0);
    return {
      {"faulty",
       state.identifier(),
       32,
       8,
       *design.update(state),
       from_integer(0, unsignedbv_typet(8)),
       true_exprt(),
       true}};
  }
};

static void check_optimizer()
{
  const char *args[] = {
    "test", "--top", "guarded", "../../regression/vro/datapath.sv"};
  cmdlinet cmd;
  if(cmd.parse(4, args, "(top):") || config.set(cmd))
    throw ebmc_errort() << "Regression CLI failed";
  register_language(new_verilog_language);
  null_message_handlert ui;
  verilog_ebmc_languaget frontend(cmd, ui);
  const auto system = frontend.transition_system();
  assert(system);
  const auto reference = system->trans_expr;
  const technology_dbt tech("45nm");
  std::ostringstream log;
  const auto factory = ebmc_solver_factory(cmd);
  const auto rejected =
    vro::optimize(*system, faulty_optimizert{}, {}, factory, tech, ui, log);
  assert(rejected.accepted.empty());
  assert(rejected.model.trans_expr == reference);
  assert(log.str().find("equivalence: REFUTED") != std::string::npos);

  const auto accepted = vro::optimize(
    *system, vro::arithmetic_narrowingt{}, {}, factory, tech, ui, log);
  assert(accepted.accepted.size() == 1);
  assert(accepted.model.trans_expr != reference);
  assert(
    accepted.model.main_symbol ==
    accepted.model.symbol_table.lookup(system->main_symbol->name));
  assert(accepted.model.main_symbol->value == accepted.model.trans_expr);
  assert(system->trans_expr == reference);
  assert(vro::cost(accepted.model, tech).estimate.register_bits == 16);
}

int main()
{
  check_optimizer();
  const auto source = make_copy();
  assert(source.main_symbol == source.symbol_table.lookup("top"));
  const auto before = source.trans_expr;
  const auto expected = vro::definition(source, "a").operands().at(1);
  vro::replacementt edit{"a", {1}, expected, true_exprt()};
  const auto variant = vro::apply_replacement(source, edit);
  assert(variant.main_symbol == variant.symbol_table.lookup("top"));
  assert(variant.main_symbol->value == variant.trans_expr);
  assert(source.trans_expr == before);
  assert(vro::definition(variant, "a").operands().at(1).is_true());
  assert(vro::definition(variant, "b") == vro::definition(source, "b"));
  auto must_reject = [&](const vro::replacementt &bad)
  {
    try
    {
      vro::apply_replacement(variant, bad);
    }
    catch(const ebmc_errort &)
    {
      return;
    }
    assert(false);
  };
  must_reject(edit);
  edit.path = {4};
  must_reject(edit);
}
