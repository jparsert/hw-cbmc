SRC = ast.cpp main.cpp verification/ppa.cpp $(wildcard search/*.cpp) verification/engine.cpp verification/game.cpp verification/product.cpp verification/driver.cpp interface.cpp narrowing.cpp proposals.cpp $(wildcard transformations/*.cpp assumptions/*.cpp)

# Link the same implementation as EBMC, excluding its standalone entry point.
OBJ += $(addprefix ../fastppa/,estimate.o fastppa_estimator.o fastppa_frontend.o technology_db.o) \
       $(filter-out ../ebmc/main.o,$(wildcard ../ebmc/*.o ../ebmc/cegar/*.o)) \
       $(CPROVER_DIR)/goto-programs/xml_expr.o \
       $(foreach lib,util big-int langapi solvers,$(CPROVER_DIR)/$(lib)/$(lib)$(LIBEXT)) \
       $(foreach lib,temporal-logic trans-netlist trans-word-level aiger btor smvlang verilog vhdl ic3,../$(lib)/$(lib)$(LIBEXT)) \
       ../old-ic3/libold-ic3.a ../old-ic3/minisat/build/release/lib/libminisat.a

include ../config.inc
include ../common
LIBS += -lboost_json -lcrypto

CLEANFILES = vrs$(EXEEXT)

all: vrs$(EXEEXT)

vrs$(EXEEXT): $(OBJ)
	$(LINKBIN)

.PHONY: test
test: vrs$(EXEEXT)
	sh test.sh

.PHONY: formal-test
formal-test: test
	EBMC="$${EBMC:-$(abspath ../ebmc/ebmc)}" python3 tests/formal.py
	python3 tests/verification.py
	python3 tests/native_product.py
	python3 tests/coordinator.py
	python3 tests/context.py
	python3 tests/discovery.py
	python3 tests/optimizations.py
	python3 tests/ppa.py
