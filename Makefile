GREEN=$(shell printf '\033[32m')
RED=$(shell printf '\033[31m')
RESET=$(shell printf '\033[0m')

XED_KIT=xed-install-base-2026-12-07-lin-x86-64

INC_DIR=inc
INC_SUBDIRS=$(shell find $(INC_DIR) -type d)
INC_FLAGS+=$(addprefix -I,$(INC_SUBDIRS))
INC_FLAGS+=-I../xed/kits/$(XED_KIT)/include/xed

SRC_DIR=src
SOURCES+=$(SRC_DIR)/kmod.c
SOURCES+=$(SRC_DIR)/main.c
SOURCES+=$(SRC_DIR)/x_elf.c
SOURCES+=$(SRC_DIR)/proc.c
SOURCES+=$(SRC_DIR)/xed.c
SOURCES+=$(SRC_DIR)/intel_pt.c

LIB_DIR=../xed/kits/$(XED_KIT)/lib

BUILD_DIR=build

OBJECTS=$(SOURCES:$(SRC_DIR)/%.c=$(BUILD_DIR)/%.o)
DEPS=$(OBJECTS:%.o=%.d)
TARGET=myperf

CAT=/usr/bin/cat

CC=gcc

CPP_FLAGS+=-DEN_MTC
#CPP_FLAGS+=-DEN_RET_COMPRESSION
CPP_FLAGS+=-DEN_VMLINUX
#CPP_FLAGS+=-DEN_VMLINUX_WIDE
CPP_FLAGS+=-DEN_PMU
#CPP_FLAGS+=-DEN_PTRACE_UNWIND
#CPP_FLAGS+=-DEN_PTRACE_BRK
#CPP_FLAGS+=-DEN_SW_UTIL
#CPP_FLAGS+=-DEN_INTEL_PT_ONLINE

INTEL_PT_TYPE_FILE=/sys/bus/event_source/devices/intel_pt/type
ifneq ($(wildcard $(INTEL_PT_TYPE_FILE)),)
INTEL_PT_TYPE=$(shell $(CAT) $(INTEL_PT_TYPE_FILE))u
else
$(error $(RED)$(INTEL_PT_TYPE_FILE) not found$(RESET))
endif
$(info INTEL_PT_TYPE_FILE=$(INTEL_PT_TYPE_FILE))
$(info INTEL_PT_TYPE=$(INTEL_PT_TYPE))

$(info $(GREEN))
ifneq ($(filter -DEN_RET_COMPRESSION, $(CPP_FLAGS)), )
$(info -DEN_RET_COMPRESSION is set in CPP_FLAGS)
endif
ifneq ($(filter -DEN_VMLINUX, $(CPP_FLAGS)), )
$(info -DEN_VMLINUX is set in CPP_FLAGS)
ifneq ($(filter -DEN_VMLINUX_WIDE, $(CPP_FLAGS)), )
$(info -DEN_VMLINUX_WIDE is set in CPP_FLAGS)
endif
else
ifneq ($(filter -DEN_VMLINUX_WIDE, $(CPP_FLAGS)), )
$(error -DEN_VMLINUX is not set in CPP_FLAGS)
endif
endif

ifneq ($(filter -DEN_PMU, $(CPP_FLAGS)), )
$(info -DEN_PMU is set in CPP_FLAGS)

$(info $(RESET))
PERF_ATTR_TYPE_FILE=/sys/bus/event_source/devices/cpu_atom/type
ifneq ($(wildcard $(PERF_ATTR_TYPE_FILE)),)
PERF_ATTR_TYPE=$(shell $(CAT) $(PERF_ATTR_TYPE_FILE))u
else
$(error $(RED)$(PERF_ATTR_TYPE) not found$(RESET))
endif
$(info PERF_ATTR_TYPE_FILE=$(PERF_ATTR_TYPE_FILE))
$(info PERF_ATTR_TYPE=$(PERF_ATTR_TYPE))
$(info $(GREEN))

SOURCES+=$(SRC_DIR)/pmu.c
endif
ifneq ($(filter -DEN_PTRACE_UNWIND, $(CPP_FLAGS)), )
SOURCES+=$(SRC_DIR)/x_dwarf.c
SOURCES+=$(SRC_DIR)/x_unwind.c
$(info -DEN_PTRACE_UNWIND is set in CPP_FLAGS)
endif
ifneq ($(filter -DEN_PTRACE_BRK, $(CPP_FLAGS)), )
SOURCES+=$(SRC_DIR)/brk.c
endif
$(info $(RESET))

CFLAGS=$(INC_FLAGS) $(CPP_FLAGS) -flto -Wno-unused-result -m64 -mavx -pedantic -Wall -Wextra -O3 -ggdb -std=gnu99 -D_GNU_SOURCE -MMD -MP
#CFLAGS+=-Wcast-qual -Wsign-conversion -Wshadow
#CFLAGS+=-fsanitize=leak
#CFLAGS+=-fsanitize=address
#CFLAGS+=-fsanitize=undefined
#CFLAGS+=-fsanitize=address
LDFLAGS=-Wl,-Map=$(TARGET).map

.PHONY: all
all: $(TARGET)
	@echo "Done"

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	$(COMPILE.c) $< -o $@

$(OBJECTS): $(MAKEFILE_LIST)

$(TARGET): $(OBJECTS)
	$(LINK.c) $^ -flto -ggdb -L$(LIB_DIR) -lxed -o $@

$(BUILD_DIR)/main.o: CPP_FLAGS+=-DINTEL_PT_TYPE=$(INTEL_PT_TYPE) -DPERF_ATTR_CLOCK_ID=20

ifneq ($(filter -DEN_PMU, $(CPP_FLAGS)), )
$(BUILD_DIR)/pmu.o: CPP_FLAGS+=-DPERF_ATTR_TYPE=$(PERF_ATTR_TYPE) -DPERF_ATTR_CLOCK_ID=20
endif

.PHONY: clean
clean:
	@rm -f $(BUILD_DIR)/* $(TARGET) $(TARGET).map
	@echo "Done"

-include $(DEPS)
