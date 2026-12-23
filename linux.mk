# SPDX-License-Identifier: MPL-2.0
# The EntryNav2 (Linux 3.12, ARMv7 hard-float; docs/entrynav2.md): the plugin,
# built with the NBT toolchain's Linux target. Everything goes to
# $(BUILD_DIR)/entrynav2, so one BUILD_DIR serves it and the QNX units.
#   make linux-plugin NBT_TOOLCHAIN=<toolchain with armv7a-nbt/linux>
# No file of the unit is needed.
LINUX_BUILD = $(BUILD_DIR)/entrynav2
LINUX_OBJ_DIR = $(OBJ_DIR)/entrynav2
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

# --- the plugin: hidden symbols, no unwinding through iDrive ---
LINUX_PLUGIN_SOURCES = $(PLUGIN_SOURCES) plugin/hmi_threads_linux.cpp $(PLUGIN_SHARED_CXX) $(PLUGIN_SHARED_C)
LINUX_PLUGIN_OBJ = $(patsubst %,$(LINUX_OBJ_DIR)/plugin/%.o,$(LINUX_PLUGIN_SOURCES))
LINUX_PLUGIN_FLAGS = -fvisibility=hidden -fvisibility-inlines-hidden

$(LINUX_OBJ_DIR)/plugin/%.cpp.o: %.cpp $(call stamp,linux)
	@mkdir -p $(dir $@)
	$(LINUX_CXX) $(LINUX_CXXFLAGS) $(LINUX_PLUGIN_FLAGS) -c $< -o $@
$(LINUX_OBJ_DIR)/plugin/%.c.o: %.c $(call stamp,linux)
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
	$(LINUX_LD) $(NBT_LINUX_SOFLAGS) -soname libNbtManager.so -z defs --exclude-libs ALL -o $@ $^ $(NBT_LINUX_LDLIBS)

.PHONY: linux-plugin
linux-plugin: $(LINUX_UNSTRIPPED)/libNbtManager.so
	mkdir -p $(LINUX_BUILD)/NbtManager
	cp plugin/NbtManager.manifest plugin/NbtManager.xml $(LINUX_BUILD)/NbtManager/
	python3 plugin/make_resources.py $(LINUX_BUILD)/NbtManager
	$(LINUX_STRIP) -o $(LINUX_BUILD)/NbtManager/libNbtManager.so $<

# The plugin in BMW's framework libraries, for the unit's system in an emulator.
$(LINUX_BUILD)/plugin-host: tests/entrynav2_plugin_host.cpp plugin/framework.hpp $(LINUX_FRAMEWORK) $(call stamp,linux)
	$(LINUX_CXX) $(LINUX_CXXFLAGS) -MF $(LINUX_OBJ_DIR)/plugin-host.d -c $< -o $(LINUX_OBJ_DIR)/plugin-host.o
	$(LINUX_LD) $(NBT_LINUX_LDFLAGS) -o $@ $(LINUX_OBJ_DIR)/plugin-host.o $(LINUX_FRAMEWORK) $(NBT_LINUX_LDLIBS)

$(call nbt_stamp,$(call stamp,linux),$(if $(NBT_TOOLCHAIN),$(NBT_TOOLCHAIN) $(LINUX_CXXFLAGS) | $(LINUX_CFLAGS)))
