SRC = export.cpp main.cpp vro_parse_options.cpp design.cpp hierarchy.cpp interface.cpp contracts.cpp discovery.cpp inspect.cpp opportunities.cpp variant.cpp \
      transformation.cpp structural.cpp cost.cpp result.cpp optimization.cpp narrowing.cpp range_search.cpp operand_narrowing.cpp operand_specialization.cpp property_optimization.cpp bit_demand.cpp sharing.cpp finite_product.cpp branch_elimination.cpp observability.cpp \
      verification/candidate.cpp verification/context.cpp verification/product.cpp verification/equivalence.cpp

OBJ += ../ebmc/rtl_export$(OBJEXT) ../fastppa/estimate$(OBJEXT) ../fastppa/technology_db$(OBJEXT) \
       $(addprefix ../ebmc/,$(addsuffix $(OBJEXT),bmc joint_induction \
       ebmc_properties ebmc_solver_factory instrument_past show_formula_solver)) \
       $(CPROVER_DIR)/goto-programs/xml_expr$(OBJEXT) \
       $(CPROVER_DIR)/solvers/solvers$(LIBEXT) \
       ../trans-netlist/trans-netlist$(LIBEXT) \
       ../ebmc/transition_system$(OBJEXT) \
       ../ebmc/ebmc_language$(OBJEXT) \
       ../ebmc/show_modules$(OBJEXT) \
       ../ebmc/ebmc_version$(OBJEXT) \
       ../verilog/verilog$(LIBEXT) \
       ../temporal-logic/temporal-logic$(LIBEXT) \
       ../trans-word-level/trans-word-level$(LIBEXT) \
       $(CPROVER_DIR)/util/util$(LIBEXT) \
       $(CPROVER_DIR)/big-int/big-int$(LIBEXT) \
       $(CPROVER_DIR)/langapi/langapi$(LIBEXT)

include ../config.inc
include ../common

CLEANFILES = vro$(EXEEXT) variant-test$(EXEEXT) variant-test$(OBJEXT) variant-test.d
all: vro$(EXEEXT)

vro$(EXEEXT): $(OBJ)
	$(LINKBIN)

.PHONY: test
test: vro$(EXEEXT) variant-test$(EXEEXT)
	./variant-test$(EXEEXT)
	python3 ../../regression/vro/test.py

variant-test$(OBJEXT): ../../regression/vro/variant.cpp
	$(CXX) -c $(CP_CXXFLAGS) -o $@ $<

-include variant-test.d

variant-test$(EXEEXT): variant-test$(OBJEXT) $(filter-out main$(OBJEXT) vro_parse_options$(OBJEXT),$(OBJ))
	$(LINKBIN)
