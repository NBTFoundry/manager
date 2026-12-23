# SPDX-License-Identifier: MPL-2.0
# The EntryNav2 (Linux 3.12, ARMv7 hard-float; docs/entrynav2.md): the
# manager's programs and plugin, built with the NBT toolchain's Linux target.
# Everything goes to $(BUILD_DIR)/entrynav2, so one BUILD_DIR serves it and the
# QNX units.
#   make linux (or linux-plugin) NBT_TOOLCHAIN=<toolchain with armv7a-nbt/linux>
# No file of the unit is needed.
LINUX_BUILD = $(BUILD_DIR)/entrynav2
LINUX_OBJ_DIR = $(OBJ_DIR)/entrynav2
# Outside OBJ_DIR as the QNX plugin's: check-static-init covers the programs, and
# the plugin's focus sender has a constructor on every unit.
LINUX_PLUGIN_OBJ_DIR = $(BUILD_DIR)/plugin-obj-entrynav2
LINUX_UNSTRIPPED = $(LINUX_BUILD)/unstripped
NBT_LINUX = $(NBT_TOOLCHAIN)/armv7a-nbt/linux
-include $(if $(NBT_TOOLCHAIN),$(NBT_LINUX)/target.mk)
LINUX_CC = $(NBT_TOOLCHAIN)/bin/clang
LINUX_CXX = $(NBT_TOOLCHAIN)/bin/clang++
LINUX_LD = $(NBT_TOOLCHAIN)/bin/ld.lld
LINUX_STRIP = $(NBT_TOOLCHAIN)/bin/llvm-strip
# The unit is named at build time, as a CPU names the others.
LINUX_FLAGS = -O2 -g -DNBT_ENTRYNAV2=1 -Wall -Wextra -Werror -fstack-protector-all \
	-ffile-prefix-map=$(CURDIR)/= -Iinclude -idirafter $(NBT_SDK_DIR)/include -MMD -MP
LINUX_CXXFLAGS = $(NBT_LINUX_CXXFLAGS) $(LINUX_FLAGS) -std=c++11 -fno-exceptions -fno-rtti
LINUX_CFLAGS = $(NBT_LINUX_CFLAGS) $(LINUX_FLAGS) -std=c99

# --- the plugin: hidden symbols, no unwinding through iDrive; stays mapped once loaded, as its
# last thread may still be returning when iDrive closes it ---
LINUX_PLUGIN_SOURCES = $(PLUGIN_SOURCES) plugin/hmi_threads_linux.cpp $(PLUGIN_SHARED_CXX) $(PLUGIN_SHARED_C)
LINUX_PLUGIN_OBJ = $(patsubst %,$(LINUX_PLUGIN_OBJ_DIR)/%.o,$(LINUX_PLUGIN_SOURCES))
LINUX_PLUGIN_FLAGS = -fvisibility=hidden -fvisibility-inlines-hidden

$(LINUX_PLUGIN_OBJ_DIR)/%.cpp.o: %.cpp $(call stamp,linux)
	@mkdir -p $(dir $@)
	$(LINUX_CXX) $(LINUX_CXXFLAGS) $(LINUX_PLUGIN_FLAGS) -c $< -o $@
$(LINUX_PLUGIN_OBJ_DIR)/%.c.o: %.c $(call stamp,linux)
	@mkdir -p $(dir $@)
	$(LINUX_CC) $(LINUX_CFLAGS) -fvisibility=hidden -c $< -o $@

# Link stubs of the two framework libraries: the functions called, no code (plugin/framework).
LINUX_FRAMEWORK = $(addprefix $(LINUX_OBJ_DIR)/framework/,libAppFramework.A.so libCoreFramework.A.so)
$(LINUX_OBJ_DIR)/framework/%.so: plugin/framework/%.syms $(call stamp,linux)
	@mkdir -p $(dir $@)
	(echo .text; sed -n 's/^_Z.*/.globl &\n.type &, %function\n&: bx lr/p' $<) > $@.s
	$(LINUX_CC) $(NBT_LINUX_ARCH) -c $@.s -o $@.o
	$(LINUX_LD) -shared -soname $(notdir $@) -o $@ $@.o

$(LINUX_UNSTRIPPED)/libNbtManager.so: $(LINUX_PLUGIN_OBJ) $(LINUX_FRAMEWORK)
	@mkdir -p $(dir $@)
	$(LINUX_LD) $(NBT_LINUX_SOFLAGS) -soname libNbtManager.so -z nodelete -z defs --exclude-libs ALL -o $@ $^ $(NBT_LINUX_LDLIBS)

.PHONY: linux-plugin
linux-plugin: $(LINUX_UNSTRIPPED)/libNbtManager.so
	mkdir -p $(LINUX_BUILD)/NbtManager
	cp plugin/NbtManager.manifest plugin/NbtManager.xml $(LINUX_BUILD)/NbtManager/
	python3 plugin/make_resources.py $(LINUX_BUILD)/NbtManager
	$(LINUX_STRIP) -o $(LINUX_BUILD)/NbtManager/libNbtManager.so $<

# --- the manager: launcher, GUI, worker and the release check, as `make qnx` builds them ---
LINUX_INC = $(LVGL_CPPFLAGS) -isystem $(ZSTD_DIR)
LINUX_MANAGER_OBJ = $(patsubst %,$(LINUX_OBJ_DIR)/manager/%.o,$(NBT_SRC) $(NBT_LIB_C)) \
	$(patsubst $(ZSTD_DIR)/%.c,$(LINUX_OBJ_DIR)/zstd/%.o,$(ZSTD_SRC))
LINUX_LIB = $(LINUX_BUILD)/libnbt.a

$(LINUX_OBJ_DIR)/manager/%.cpp.o: %.cpp $(call stamp,linux)
	@mkdir -p $(dir $@)
	$(LINUX_CXX) $(LINUX_CXXFLAGS) $(LINUX_INC) $(LINUX_OWN) -c $< -o $@
$(LINUX_OBJ_DIR)/manager/%.c.o: %.c $(call stamp,linux)
	@mkdir -p $(dir $@)
	$(LINUX_CC) $(LINUX_CFLAGS) $(LINUX_INC) -c $< -o $@
$(LINUX_OBJ_DIR)/zstd/%.o: $(ZSTD_DIR)/%.c $(ZSTD_DIR)/zstd.h $(call stamp,linux)
	@mkdir -p $(dir $@)
	$(LINUX_CC) $(NBT_LINUX_CFLAGS) -O2 -mfpu=neon -std=c99 -fstack-protector-all -w $(ZSTD_DEFS) -MMD -MP -c $< -o $@
$(LINUX_OBJ_DIR)/fonts/%.o: src/gui/fonts/%.c $(LVGL_DEPS) $(call stamp,linux)
	@mkdir -p $(dir $@)
	$(LINUX_CC) $(NBT_LINUX_CFLAGS) -O2 -std=c99 -w $(LVGL_CPPFLAGS) -idirafter $(NBT_SDK_DIR)/include -MMD -MP -c $< -o $@
$(LINUX_OBJ_DIR)/manager/src/package/apps_key.cpp.o: $(BUILD_DIR)/apps-key.inc
$(LINUX_OBJ_DIR)/manager/src/package/apps_key.cpp.o: LINUX_OWN = -I$(BUILD_DIR)
$(LINUX_OBJ_DIR)/manager/apps/manager/main.cpp.o: $(BUILD_DIR)/manager-version
$(LINUX_OBJ_DIR)/manager/apps/manager/main.cpp.o: LINUX_OWN = $(if $(MANAGER_VERSION),'-DNBT_MANAGER_VERSION="$(MANAGER_VERSION)"')

# A new archive each time, so no object stays behind.
$(LINUX_LIB): $(LINUX_MANAGER_OBJ)
	@mkdir -p $(dir $@)
	$(NBT_TOOLCHAIN)/bin/llvm-ar rcs $@.new $^
	mv $@.new $@
$(LINUX_BUILD)/libgui-fonts.a: $(patsubst src/gui/fonts/%.c,$(LINUX_OBJ_DIR)/fonts/%.o,$(GUI_FONT_SRC))
	@mkdir -p $(dir $@)
	$(NBT_TOOLCHAIN)/bin/llvm-ar rcs $@.new $^
	mv $@.new $@

LINUX_SDK_LIBS = $(addprefix $(SDK_LIB)/libnbt-,ui-linux.a ui-text-linux.a lvgl-linux.a kd-linux.a)
$(SDK_LIB)/libnbt-ui-linux.a: $(LVGL_DEPS) FORCE
	+$(SDK_MAKE) NBT_TOOLCHAIN="$(NBT_TOOLCHAIN)" linux-ui
$(filter-out %/libnbt-ui-linux.a,$(LINUX_SDK_LIBS)): $(SDK_LIB)/libnbt-ui-linux.a ;

# linux_program(name, its main object)
define linux_program
$(LINUX_UNSTRIPPED)/$(1): $(LINUX_OBJ_DIR)/manager/$(2).cpp.o $(LINUX_LIB) $(LINUX_BUILD)/libgui-fonts.a $(LINUX_SDK_LIBS)
	@mkdir -p $$(dir $$@)
	$(LINUX_LD) $$(NBT_LINUX_LDFLAGS) -o $$@ $$< --start-group $$(filter %.a,$$^) --end-group \
		$(if $(filter nbt-manager-gui,$(1)),-lwayland-client -lilmClient -lilmControl -lilmCommon) \
		-lcrypto -lz $$(NBT_LINUX_LDLIBS)
	$(LINUX_STRIP) -o $(LINUX_BUILD)/$(1) $$@
LINUX_PROGRAMS += $(LINUX_UNSTRIPPED)/$(1)
endef
$(eval $(call linux_program,nbt-managerd,apps/managerd/main))
$(eval $(call linux_program,nbt-manager-launcher,apps/manager/launcher))
$(eval $(call linux_program,nbt-manager-gui,apps/manager/main))
$(eval $(call linux_program,nbt-verify-release,tools/verify_release))
$(eval $(call linux_program,vm-manager-probe,tests/vm_manager_probe))

# nbt-runner, built by the SDK (its runner/linux.mk).
$(LINUX_BUILD)/nbt-runner: $(LINUX_SDK_LIBS) FORCE
	+$(SDK_MAKE) NBT_TOOLCHAIN="$(NBT_TOOLCHAIN)" linux-runner
	@mkdir -p $(dir $@)
	$(LINUX_STRIP) -o $@ $(BUILD_DIR)/sdk/nbt-runner-linux

.PHONY: linux
linux: linux-plugin $(LINUX_PROGRAMS) $(LINUX_BUILD)/nbt-runner

# The plugin in BMW's framework libraries, for the unit's system in an emulator.
$(LINUX_BUILD)/plugin-host: tests/entrynav2_plugin_host.cpp plugin/framework.hpp $(LINUX_FRAMEWORK) $(call stamp,linux)
	$(LINUX_CXX) $(LINUX_CXXFLAGS) -MF $(LINUX_OBJ_DIR)/plugin-host.d -c $< -o $(LINUX_OBJ_DIR)/plugin-host.o
	$(LINUX_LD) $(NBT_LINUX_LDFLAGS) -o $@ $(LINUX_OBJ_DIR)/plugin-host.o $(LINUX_FRAMEWORK) $(NBT_LINUX_LDLIBS)

$(call nbt_stamp,$(call stamp,linux),$(if $(NBT_TOOLCHAIN),$(NBT_TOOLCHAIN) $(LINUX_CXXFLAGS) | $(LINUX_CFLAGS)))
