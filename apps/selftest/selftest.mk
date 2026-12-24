# SPDX-License-Identifier: MPL-2.0
# NBT Manager's self test applications (apps/selftest, docs/self-test.md) on
# the NBT App SDK at NBT_SDK_DIR, built without the QNX SDP in their three
# forms, and for the desktop:
#   $(BUILD_DIR)/selftest/selftest-native        an ordinary QNX 6.5 program
#   $(BUILD_DIR)/selftest/selftest-guest.guest   nbt-runner's child process
#   $(BUILD_DIR)/selftest/selftest-module.so     a module for nbt-runner
#   $(BUILD_DIR)/selftest/selftest-host          the module's code on Linux
# Run from the manager's Makefile (make selftest-apps); tools/build_release.py
# packages and signs them (<form>.args) into the release. Their screens are the
# SDK's UI kit; `text` turns text/ into text.hpp, text.cpp and fonts/ (the
# SDK's ui_text.py and make_ui_fonts.py, Noto Sans CJK), which the tests check.
SHELL := /bin/bash
BUILD_DIR ?= build
override BUILD_DIR := $(abspath $(BUILD_DIR))
OUT := $(BUILD_DIR)/selftest
OBJ_DIR := $(OUT)/obj
PYTHON ?= python3
NBT_SDK_DIR ?= ../sdk
NBT_SDK_BUILD_DIR := $(BUILD_DIR)/sdk
include $(NBT_SDK_DIR)/nbt-sdk.mk
stamp = $(OBJ_DIR)/$(1).stamp

DIR := apps/selftest
THIS := $(DIR)/selftest.mk
SOURCES := main report probes diag_probe view text
HEADERS := $(DIR)/report.hpp $(DIR)/probes.hpp $(DIR)/view.hpp $(DIR)/text.hpp
FONTS := $(sort $(basename $(notdir $(wildcard $(DIR)/fonts/*.c))))
# The value after option $(2) in args file $(1), "" when it has none.
arg = $(shell awk 'f { print; exit } $$0 == "$(2)" { f = 1 }' $(1))
# A form's declared capabilities, which its bridge check expects granted.
caps = $(call arg,$(DIR)/$(1).args,--bridge-uses),$(or $(call arg,$(DIR)/$(1).args,--bridge-optional),$(call arg,$(DIR)/common.args,--bridge-optional))
# $(2) non-empty: the desktop build, a process of its own as the native form is.
form_defs = '-DNBT_SELFTEST_FORM="$(1)"' '-DNBT_SELFTEST_CAPS="$(call caps,$(1))"' \
	-DNBT_SELFTEST_INTERACTIVE=$(if $(filter module,$(1)),1,0) \
	-DNBT_SELFTEST_CHANNELS=$(if $(filter native,$(1))$(2),1,0) \
	-DNBT_SELFTEST_CRASH=$(if $(filter guest,$(1)),1,0)
APP_CXXFLAGS := -O2 -std=c++11 -Wall -Wextra -Werror -fno-exceptions -fno-rtti $(NBT_SDK_UI_INC)
QNX_COMPILE = $(NBT_QNX_CXX) $(NBT_QNX_CXXFLAGS) $(NBT_QNX_SDK_INC) $(APP_CXXFLAGS)
MOD_COMPILE = $(NBT_MOD_CXX) $(NBT_MOD_CXXFLAGS) $(APP_CXXFLAGS)
HOST_CXX ?= g++
HOST_CC ?= gcc
HOST_COMPILE = $(HOST_CXX) $(NBT_SDK_INC) $(APP_CXXFLAGS) -g
# The fonts are C data.
FONT_CFLAGS := -std=gnu99 -O2 -w $(NBT_SDK_INC) $(NBT_SDK_UI_INC)
QNX_C_COMPILE = $(NBT_QNX_CC) $(NBT_QNX_CFLAGS) $(FONT_CFLAGS)
MOD_C_COMPILE = $(NBT_MOD_CC) $(NBT_MOD_CFLAGS) $(FONT_CFLAGS)
HOST_C_COMPILE = $(HOST_CC) $(FONT_CFLAGS)
# The SPDX licence of the objects: the code's and the fonts' (OFL-1.1).
APP_LICENSE := MPL-2.0 AND OFL-1.1

NATIVE := $(OUT)/selftest-native
GUEST := $(OUT)/selftest-guest.guest
MODULE := $(OUT)/selftest-module.so
HOST := $(OUT)/selftest-host
code = $(foreach s,$(SOURCES),$(OBJ_DIR)/$(1)/$(s).o)
objs = $(call code,$(1)) $(foreach f,$(FONTS),$(OBJ_DIR)/$(1)/fonts/$(f).o)

.PHONY: all qnx host check text vm-test
all: qnx host
qnx: $(NATIVE) $(GUEST) $(MODULE)
host: $(HOST)

# One rule per form for the fonts, built alike for each.
$(OBJ_DIR)/native/fonts/%.o: $(DIR)/fonts/%.c $(call stamp,qnx) | nbt-sdk-qnx
	@mkdir -p $(dir $@)
	@$(QNX_C_COMPILE) -c $< -o $@
$(OBJ_DIR)/guest/fonts/%.o: $(DIR)/fonts/%.c $(call stamp,mod) | nbt-sdk-mod
	@mkdir -p $(dir $@)
	@$(MOD_C_COMPILE) -c $< -o $@
$(OBJ_DIR)/module/fonts/%.o: $(DIR)/fonts/%.c $(call stamp,mod) | nbt-sdk-mod
	@mkdir -p $(dir $@)
	@$(MOD_C_COMPILE) -c $< -o $@
$(OBJ_DIR)/host/fonts/%.o: $(DIR)/fonts/%.c
	@mkdir -p $(dir $@)
	@$(HOST_C_COMPILE) -c $< -o $@

$(call code,native): $(OBJ_DIR)/native/%.o: $(DIR)/%.cpp $(HEADERS) $(THIS) $(DIR)/native.args $(call stamp,qnx) | nbt-sdk-qnx
	@mkdir -p $(dir $@)
	$(QNX_COMPILE) $(call form_defs,native) -c $< -o $@

$(NATIVE)-unstripped: $(call objs,native) $(NBT_SDK_UI_QNX_LIBS)
	$(call nbt_qnx_link,$@,$(filter %.o %.a,$^),$(NBT_SDK_QNX_LDLIBS))

$(NATIVE): $(NATIVE)-unstripped
	$(NBT_LLVM_BIN)/llvm-strip -o $@ $<

$(call code,guest) $(call code,module): $(OBJ_DIR)/%.o: $(HEADERS) $(THIS) $(call stamp,mod) | nbt-sdk-mod
$(call code,guest): $(OBJ_DIR)/guest/%.o: $(DIR)/%.cpp $(DIR)/guest.args
	@mkdir -p $(dir $@)
	$(MOD_COMPILE) $(call form_defs,guest) -c $< -o $@
$(call code,module): $(OBJ_DIR)/module/%.o: $(DIR)/%.cpp $(DIR)/module.args
	@mkdir -p $(dir $@)
	$(MOD_COMPILE) $(call form_defs,module) -c $< -o $@

$(GUEST): $(call objs,guest) $(NBT_SDK_MOD_DEPS)
	$(call nbt_guest_link,$@,$(call objs,guest),$(APP_LICENSE))

$(MODULE): $(call objs,module) $(NBT_SDK_MOD_DEPS)
	$(call nbt_module_link,$@,$(call objs,module),$(APP_LICENSE))

$(call code,host): $(OBJ_DIR)/host/%.o: $(DIR)/%.cpp $(HEADERS) $(THIS) $(DIR)/module.args
	@mkdir -p $(dir $@)
	$(HOST_COMPILE) $(call form_defs,module,host) -c $< -o $@

$(HOST): $(call objs,host) $(NBT_SDK_UI_HOST_LIBS)
	$(HOST_CXX) $(filter %.o,$^) $(NBT_SDK_UI_HOST_LIBS) $(NBT_SDK_HOST_LDLIBS) -o $@

# The texts and their Chinese, Japanese and Korean characters (Noto Sans CJK: a
# distribution's fonts-noto-cjk), committed; tests/test_self_test.py checks them.
NOTO_CJK ?= /usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc
text:
	$(PYTHON) $(NBT_SDK_ROOT)/tools/ui_text.py --catalog $(DIR)/text --header $(DIR)/text.hpp \
		--source $(DIR)/text.cpp --namespace selftest --guard NBT_SELFTEST_TEXT_HPP --all
	$(PYTHON) $(NBT_SDK_ROOT)/tools/make_ui_fonts.py --catalog $(DIR)/text --out $(DIR)/fonts \
		--kit-latin --cjk "$(NOTO_CJK)" --prefix selftest_fonts

# The car runs QNX 6.5.0 SP1: the program's imports must exist there; libKD
# calls its kdMain. (The module and the guest were checked when linked.)
QNX65_SP1_SYSROOT ?= $(HOME)/src/tools/qnx-6.5sp1-tools/sdk/target/qnx6
check: qnx
	@$(NBT_LLVM_BIN)/llvm-nm -D --defined-only $(NATIVE)-unstripped | grep -qw kdMain \
		|| { echo "$(NATIVE): kdMain is not exported"; exit 1; }
	@if test -d "$(QNX65_SP1_SYSROOT)"; then \
		$(PYTHON) $(NBT_SDK_ROOT)/tools/check_qnx_imports.py --sysroot "$(QNX65_SP1_SYSROOT)" \
			--readelf $(NBT_MOD_READELF) $(NATIVE)-unstripped; \
	else echo "skipped: no QNX 6.5.0 SP1 sysroot at $(QNX65_SP1_SYSROOT)"; fi

# The screens as the car draws them (NEON LVGL, misaligned accesses refused), in
# the QNX 6.5 VM: the native program's and the module's health checks draw each
# one (QNX_ENV and QNX_SCREEN_LIBDIR for nbt-runner).
vm-test: $(NATIVE) $(MODULE) $(NBT_SDK_RUNNER)
	QEMU_RUN_SECS=120 QEMU_KEEP_LOG=$(OUT)/vm.log $(NBT_SDK_VM_RUN) \
		-c "NBT_LAUNCH=check NBT_DATA_DIR=/dev/shmem selftest-native &" -c "waitfor /none 10" \
		-c "slay -s TERM selftest-native" -c "waitfor /none 2" \
		-c "NBT_LAUNCH=check NBT_DATA_DIR=/dev/shmem nbt-runner --nbt-payload /proc/boot/selftest-module.so &" \
		-c "waitfor /none 15" -c "slay -s TERM nbt-runner" -c "waitfor /none 3" \
		-x 'page done [0-9a-f]{8}' $^
	@test "$$(grep -c 'page done [0-9a-f]\{8\}' $(OUT)/vm.log)" -ge 2 \
		|| { echo "vm-test: not every form drew its screens ($(OUT)/vm.log)"; exit 1; }

# The stamps, now that every flag is set (the SDK's nbt-stamp.mk).
$(call nbt_stamp,$(call stamp,qnx),$(QNX_COMPILE),,$(NBT_TOOLCHAIN)/VERSION)
$(call nbt_stamp,$(call stamp,mod),$(MOD_COMPILE),,$(NBT_TOOLCHAIN)/VERSION)
