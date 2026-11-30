MNL_CFLAGS := $(shell $(PKG_CONFIG) --cflags libmnl)
MNL_LIBS := $(shell $(PKG_CONFIG) --libs libmnl)
NFTABLES_CFLAGS := $(shell $(PKG_CONFIG) --cflags libnftables)
NFTABLES_LIBS := $(shell $(PKG_CONFIG) --libs libnftables)

ROUTE_HDRS := \
	include/jumpup/common/types.hpp \
	include/jumpup/route/types.hpp \
	include/jumpup/route/netlink_codec.hpp \
	include/jumpup/route/nftables_builder.hpp \
	include/jumpup/route/route_manager.hpp \
	include/jumpup/route/cli.hpp

ROUTE_CORE_SRCS := \
	src/route/types.cpp \
	src/route/netlink_codec.cpp \
	src/route/nftables_builder.cpp \
	src/route/route_manager.cpp \
	src/route/cli.cpp

ROUTE_LINUX_SRCS := \
	src/route/mnl_netlink_client.cpp \
	src/route/libnftables_client.cpp \
	src/route/proc_sysctl_client.cpp \
	src/route/linux_factory.cpp

ROUTE_CORE_OBJS := $(patsubst %.cpp,$(BUILD_DIR_MK)/%.o,$(ROUTE_CORE_SRCS))
ROUTE_CORE_OBJ_QUOTED := $(foreach src,$(ROUTE_CORE_SRCS),"$(BUILD_DIR_RAW)/$(patsubst %.cpp,%.o,$(src))")
ROUTE_LINUX_OBJS := $(patsubst %.cpp,$(BUILD_DIR_MK)/%.o,$(ROUTE_LINUX_SRCS))
ROUTE_LINUX_OBJ_QUOTED := $(foreach src,$(ROUTE_LINUX_SRCS),"$(BUILD_DIR_RAW)/$(patsubst %.cpp,%.o,$(src))")

ROUTE_CORE_LIB := $(BUILD_DIR_MK)/libjumpup_route_core.a
ROUTE_CORE_LIB_PATH := $(BUILD_DIR_RAW)/libjumpup_route_core.a
ROUTE_LIB := $(BUILD_DIR_MK)/libjumpup_route.a
ROUTE_LIB_PATH := $(BUILD_DIR_RAW)/libjumpup_route.a

ROUTE_CLI_OBJ := $(BUILD_DIR_MK)/src/tools/jumpup_route_cli.o
ROUTE_CLI_OBJ_PATH := $(BUILD_DIR_RAW)/src/tools/jumpup_route_cli.o
ROUTE_CLI_BIN := $(BUILD_DIR_MK)/jumpup_route_cli

$(BUILD_DIR_MK)/src/route/%.o: src/route/%.cpp $(ROUTE_HDRS)
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) $(MNL_CFLAGS) $(NFTABLES_CFLAGS) -c "$<" -o "$@"

$(ROUTE_CORE_LIB): $(ROUTE_CORE_OBJS)
	@mkdir -p "$$(dirname "$@")"
	$(AR) rcs "$@" $(ROUTE_CORE_OBJ_QUOTED)

$(ROUTE_LIB): $(ROUTE_LINUX_OBJS)
	@mkdir -p "$$(dirname "$@")"
	$(AR) rcs "$@" $(ROUTE_LINUX_OBJ_QUOTED)

$(ROUTE_CLI_OBJ): src/tools/jumpup_route_cli.cpp $(ROUTE_HDRS)
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -c "$<" -o "$@"

$(ROUTE_CLI_BIN): $(ROUTE_CLI_OBJ) $(ROUTE_LIB) $(ROUTE_CORE_LIB) $(COMMON_LIB)
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_LINK_FLAGS) $(LDFLAGS) "$(ROUTE_CLI_OBJ_PATH)" "$(ROUTE_LIB_PATH)" "$(ROUTE_CORE_LIB_PATH)" "$(COMMON_LIB_PATH)" $(MNL_LIBS) $(NFTABLES_LIBS) -o "$@"

UNIT_TEST_SRCS += tests/unit/test_route.cpp
UNIT_TEST_DEPS += $(ROUTE_CORE_LIB)
UNIT_TEST_DEP_PATHS := "$(ROUTE_CORE_LIB_PATH)" $(UNIT_TEST_DEP_PATHS)
UNIT_TEST_LIBS += $(MNL_LIBS)
EXTRA_TARGETS += $(ROUTE_CLI_BIN)

$(BUILD_DIR_MK)/tests/unit/test_route.o: $(ROUTE_HDRS)
