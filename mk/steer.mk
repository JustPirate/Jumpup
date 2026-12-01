STEER_POLICY_OBJ := $(BUILD_DIR_MK)/src/steer/policy.o
STEER_POLICY_OBJ_PATH := $(BUILD_DIR_RAW)/src/steer/policy.o
STEER_BRIDGE_OBJ := $(BUILD_DIR_MK)/src/steer/steer_policy_bridge.o
STEER_BRIDGE_OBJ_PATH := $(BUILD_DIR_RAW)/src/steer/steer_policy_bridge.o
STEER_CORE_LIB := $(BUILD_DIR_MK)/libjumpup_steer_core.a
STEER_CORE_LIB_PATH := $(BUILD_DIR_RAW)/libjumpup_steer_core.a

STEER_PROBE_CLI_OBJ := $(BUILD_DIR_MK)/src/tools/jumpup_steer_probe_cli.o
STEER_PROBE_CLI_OBJ_PATH := $(BUILD_DIR_RAW)/src/tools/jumpup_steer_probe_cli.o
STEER_PROBE_COMMON_LIB := $(BUILD_DIR_MK)/libjumpup_steer_probe_common.a
STEER_PROBE_COMMON_LIB_PATH := $(BUILD_DIR_RAW)/libjumpup_steer_probe_common.a

STEER_PIC_TYPES_OBJ := $(BUILD_DIR_MK)/src/steer/pic_types.o
STEER_PIC_TYPES_OBJ_PATH := $(BUILD_DIR_RAW)/src/steer/pic_types.o
STEER_PIC_POLICY_OBJ := $(BUILD_DIR_MK)/src/steer/pic_policy.o
STEER_PIC_POLICY_OBJ_PATH := $(BUILD_DIR_RAW)/src/steer/pic_policy.o
STEER_PIC_BRIDGE_OBJ := $(BUILD_DIR_MK)/src/steer/pic_steer_policy_bridge.o
STEER_PIC_BRIDGE_OBJ_PATH := $(BUILD_DIR_RAW)/src/steer/pic_steer_policy_bridge.o
STEER_PIC_SHIM_OBJ := $(BUILD_DIR_MK)/src/steer/pic_shim.o
STEER_PIC_SHIM_OBJ_PATH := $(BUILD_DIR_RAW)/src/steer/pic_shim.o
STEER_SHIM := $(BUILD_DIR_MK)/libjumpup_steer.so

UNIT_TEST_SRCS += tests/unit/test_steer.cpp tests/unit/test_steer_bridge.cpp
UNIT_TEST_DEPS += $(STEER_CORE_LIB) $(STEER_PROBE_COMMON_LIB)
UNIT_TEST_DEP_PATHS += "$(STEER_CORE_LIB_PATH)" "$(STEER_PROBE_COMMON_LIB_PATH)"
UNIT_TEST_LIBS += "$(COMMON_LIB_PATH)" -ldl
EXTRA_TARGETS += $(STEER_SHIM)

$(STEER_POLICY_OBJ): src/steer/policy.cpp include/jumpup/steer/policy.hpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -c "$<" -o "$@"

$(STEER_BRIDGE_OBJ): src/steer/steer_policy_bridge.cpp include/jumpup/steer/steer_policy_bridge.hpp include/jumpup/steer/policy.hpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -c "$<" -o "$@"

$(STEER_CORE_LIB): $(STEER_POLICY_OBJ) $(STEER_BRIDGE_OBJ)
	@mkdir -p "$$(dirname "$@")"
	$(AR) rcs "$@" "$(STEER_POLICY_OBJ_PATH)" "$(STEER_BRIDGE_OBJ_PATH)"

$(STEER_PROBE_CLI_OBJ): src/tools/jumpup_steer_probe_cli.cpp src/tools/jumpup_steer_probe_types.hpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) -Isrc/tools $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -c "$<" -o "$@"

$(STEER_PROBE_COMMON_LIB): $(STEER_PROBE_CLI_OBJ)
	@mkdir -p "$$(dirname "$@")"
	$(AR) rcs "$@" "$(STEER_PROBE_CLI_OBJ_PATH)"

$(STEER_PIC_TYPES_OBJ): src/common/types.cpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -fPIC -fvisibility=hidden -c "$<" -o "$@"

$(STEER_PIC_POLICY_OBJ): src/steer/policy.cpp include/jumpup/steer/policy.hpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -fPIC -fvisibility=hidden -c "$<" -o "$@"

$(STEER_PIC_BRIDGE_OBJ): src/steer/steer_policy_bridge.cpp include/jumpup/steer/steer_policy_bridge.hpp include/jumpup/steer/policy.hpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -fPIC -fvisibility=hidden -c "$<" -o "$@"

$(STEER_PIC_SHIM_OBJ): src/steer/shim.cpp include/jumpup/steer/policy.hpp include/jumpup/steer/steer_policy_bridge.hpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) -fPIC -fvisibility=hidden -c "$<" -o "$@"

$(STEER_SHIM): $(STEER_PIC_TYPES_OBJ) $(STEER_PIC_POLICY_OBJ) $(STEER_PIC_BRIDGE_OBJ) $(STEER_PIC_SHIM_OBJ)
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_LINK_FLAGS) $(LDFLAGS) -shared "$(STEER_PIC_TYPES_OBJ_PATH)" "$(STEER_PIC_POLICY_OBJ_PATH)" "$(STEER_PIC_BRIDGE_OBJ_PATH)" "$(STEER_PIC_SHIM_OBJ_PATH)" -ldl -Wl,--exclude-libs,ALL -o "$@"

$(BUILD_DIR_MK)/tests/unit/test_steer.o: CPPFLAGS += -Isrc/tools
$(BUILD_DIR_MK)/tests/unit/test_steer.o: include/jumpup/steer/policy.hpp src/tools/jumpup_steer_probe_types.hpp
$(BUILD_DIR_MK)/tests/unit/test_steer_bridge.o: include/jumpup/steer/steer_policy_bridge.hpp include/jumpup/steer/policy.hpp

STEER_HAVE_BOOST := $(wildcard /usr/include/boost/config.hpp)
STEER_HAVE_LT := $(shell $(PKG_CONFIG) --exists libtorrent-rasterbar 2>/dev/null && echo 1)
ifeq ($(and $(STEER_HAVE_BOOST),$(STEER_HAVE_LT),$(wildcard src/tools/jumpup_steer_probe.cpp)),)
else
STEER_LT_CFLAGS := $(shell $(PKG_CONFIG) --cflags libtorrent-rasterbar)
STEER_LT_LIBS := $(shell $(PKG_CONFIG) --libs libtorrent-rasterbar)
STEER_PROBE_MAIN_OBJ := $(BUILD_DIR_MK)/src/tools/jumpup_steer_probe.o
STEER_PROBE_MAIN_OBJ_PATH := $(BUILD_DIR_RAW)/src/tools/jumpup_steer_probe.o
STEER_PROBE_ENG_OBJ := $(BUILD_DIR_MK)/src/tools/jumpup_steer_probe_engine.o
STEER_PROBE_ENG_OBJ_PATH := $(BUILD_DIR_RAW)/src/tools/jumpup_steer_probe_engine.o
STEER_PROBE_BIN := $(BUILD_DIR_MK)/jumpup_steer_probe

EXTRA_TARGETS += $(STEER_PROBE_BIN)

$(STEER_PROBE_MAIN_OBJ): src/tools/jumpup_steer_probe.cpp src/tools/jumpup_steer_probe_types.hpp src/tools/jumpup_steer_probe_engine.hpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) -Isrc/tools $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) $(STEER_LT_CFLAGS) -c "$<" -o "$@"

$(STEER_PROBE_ENG_OBJ): src/tools/jumpup_steer_probe_engine.cpp src/tools/jumpup_steer_probe_types.hpp src/tools/jumpup_steer_probe_engine.hpp include/jumpup/common/types.hpp
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(CPPFLAGS) -Isrc/tools $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_COMPILE_FLAGS) $(STEER_LT_CFLAGS) -c "$<" -o "$@"

$(STEER_PROBE_BIN): $(STEER_PROBE_MAIN_OBJ) $(STEER_PROBE_ENG_OBJ) $(STEER_PROBE_COMMON_LIB) $(COMMON_LIB)
	@mkdir -p "$$(dirname "$@")"
	$(CXX) $(WARN_CXXFLAGS) $(CXXFLAGS) $(SANITIZER_LINK_FLAGS) $(LDFLAGS) "$(STEER_PROBE_MAIN_OBJ_PATH)" "$(STEER_PROBE_ENG_OBJ_PATH)" "$(STEER_PROBE_COMMON_LIB_PATH)" "$(COMMON_LIB_PATH)" $(STEER_LT_LIBS) -pthread -o "$@"
endif
