CXX ?= g++
AR ?= ar
PKG_CONFIG ?= pkg-config

WARN_CXXFLAGS := -std=c++20 -Wall -Wextra -Wpedantic
CXXFLAGS ?= -O2 -g
CPPFLAGS += -Iinclude

SANITIZE ?= 0
ASAN ?= 0
SANITIZER_COMPILE_FLAGS :=
SANITIZER_LINK_FLAGS :=
ifneq ($(filter 1 yes true ON on,$(SANITIZE) $(ASAN)),)
SANITIZER_COMPILE_FLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer
SANITIZER_LINK_FLAGS := -fsanitize=address,undefined
endif

empty :=
space := $(empty) $(empty)

BUILD_DIR ?= build
BUILD_DIR_RAW := $(patsubst $(CURDIR)/%,%,$(BUILD_DIR))
BUILD_DIR_MK := $(subst $(space),\$(space),$(BUILD_DIR_RAW))

COMMON_LIB := $(BUILD_DIR_MK)/libjumpup_common.a
COMMON_OBJ := $(BUILD_DIR_MK)/src/common/types.o
TEST_BIN := $(BUILD_DIR_MK)/tests/unit/jumpup_unit_tests
TEST_ALIAS := $(BUILD_DIR_MK)/tests/unit/test_common

COMMON_LIB_PATH := $(BUILD_DIR_RAW)/libjumpup_common.a
COMMON_OBJ_PATH := $(BUILD_DIR_RAW)/src/common/types.o
TEST_BIN_PATH := $(BUILD_DIR_RAW)/tests/unit/jumpup_unit_tests

UNIT_TEST_SRCS := tests/unit/test_common.cpp
UNIT_TEST_DEPS := $(COMMON_LIB)
UNIT_TEST_DEP_PATHS := "$(COMMON_LIB_PATH)"
UNIT_TEST_LIBS :=
EXTRA_TARGETS :=

-include mk/route.mk
-include mk/steer.mk

UNIT_TEST_OBJS := $(patsubst %.cpp,$(BUILD_DIR_MK)/%.o,$(UNIT_TEST_SRCS))
UNIT_TEST_OBJ_QUOTED := $(foreach src,$(UNIT_TEST_SRCS),"$(BUILD_DIR_RAW)/$(patsubst %.cpp,%.o,$(src))")

GTEST_CFLAGS := $(shell $(PKG_CONFIG) --cflags gtest gtest_main)
GTEST_LIBS := $(shell $(PKG_CONFIG) --libs gtest gtest_main)

.PHONY: all test clean
.DEFAULT_GOAL := all

all: $(COMMON_LIB) $(TEST_BIN) $(TEST_ALIAS) $(EXTRA_TARGETS)

$(COMMON_OBJ): src/common/types.cpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -c "$<" -o "$@"

$(COMMON_LIB): $(COMMON_OBJ)
	@mkdir -p "$$(dirname "$@")"
	$(AR) rcs "$@" "$(COMMON_OBJ_PATH)"

$(BUILD_DIR_MK)/tests/unit/%.o: tests/unit/%.cpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) $(GTEST_CFLAGS) -c "$<" -o "$@"

$(TEST_BIN): $(UNIT_TEST_OBJS) $(UNIT_TEST_DEPS)
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_LINK_FLAGS) $(LDFLAGS) $(UNIT_TEST_OBJ_QUOTED) $(UNIT_TEST_DEP_PATHS) $(UNIT_TEST_LIBS) $(GTEST_LIBS) -pthread -o "$@"

$(TEST_ALIAS): $(TEST_BIN)
	@mkdir -p "$$(dirname "$@")"
	ln -sf jumpup_unit_tests "$@"

test: all
	"$(TEST_BIN_PATH)"

clean:
	rm -rf "$(BUILD_DIR_RAW)"
