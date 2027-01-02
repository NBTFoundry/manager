# SPDX-License-Identifier: MPL-2.0
# The QNX environment puts ARM compiler wrappers first on PATH.
ifeq ($(origin CC),default)
CC := gcc
endif
CC ?= gcc
ifeq ($(origin CXX),default)
CXX := g++
endif
CXX ?= g++
export CC CXX

CPPFLAGS += -Iinclude -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
# The NBT App SDK checkout (sdk.ref; CI checks that commit out): nbt-runner,
# the test applications, and the GUI's LVGL with its configuration and text
# core (the SDK's UI kit, its docs/ui.md), built into $(BUILD_DIR)/sdk. Its
# headers come after ours: both have nbt/sdk/*.h and some nbt/*/ headers.
NBT_SDK_DIR ?= $(abspath ../sdk)
export NBT_SDK_DIR
CPPFLAGS += -idirafter $(NBT_SDK_DIR)/include
LVGL_DIR = $(NBT_SDK_DIR)/third_party/lvgl
LVGL_CPPFLAGS = -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -I$(NBT_SDK_DIR)/ui/lvgl -isystem $(LVGL_DIR)
CPPFLAGS += $(LVGL_CPPFLAGS)
CFLAGS ?= -O2 -g
CXXFLAGS ?= -O2 -g
NBT_CFLAGS = -std=c99 -Wall -Wextra -Werror -Wno-deprecated-declarations -fstack-protector-all
NBT_CXXFLAGS = -std=c++11 -fno-exceptions -fno-rtti -fstack-protector-all -fstack-usage -Wall -Wextra -Werror -Wshadow -Wformat=2 -Wcast-align -Wconversion -Wsign-conversion -Wno-deprecated-declarations
LDLIBS += -lcrypto -lz
# The SDK's UI kit (its pages, QR code and frame areas) and text core
# (nbt/ui/text.hpp, behind src/gui/text.cpp): a program takes what it uses.
SDK_UI_LIB = $(BUILD_DIR)/sdk/lib/libnbt-ui-host.a
SDK_TEXT_LIB = $(BUILD_DIR)/sdk/lib/libnbt-ui-text-host.a
# The original NBT's display (nbt/app/video_kd.hpp): the GUI's screen and the display probe.
SDK_KD_LIB = $(BUILD_DIR)/sdk/lib/libnbt-kd-host.a
SDK_KIT_LIBS = $(SDK_UI_LIB) $(SDK_TEXT_LIB) $(SDK_KD_LIB)
LDLIBS += $(SDK_KIT_LIBS)
# The head unit's CPU for the QNX builds, as QNX names its target folders: armle-v7 (NBT Evo) or
# x86 (the original NBT, docs/original-nbt.md), built in build/x86 by default.
QNX_CPU ?= armle-v7
ifeq ($(filter armle-v7 x86,$(QNX_CPU)),)
$(error QNX_CPU=$(QNX_CPU): armle-v7 or x86)
endif
ifeq ($(QNX_CPU),x86)
BUILD_DIR ?= build/x86
endif
BUILD_DIR ?= build
# Always absolute: dependency files name their targets as built, and a
# relative and an absolute spelling of one object never match (dev32's kit,
# built with an absolute BUILD_DIR, would have kept stale objects).
override BUILD_DIR := $(abspath $(BUILD_DIR))
DIST_DIR ?= dist
OBJ_DIR ?= $(BUILD_DIR)/obj
override OBJ_DIR := $(abspath $(OBJ_DIR))
# Each kind of object rebuilds when its compiler or flags change (stamp.mk;
# the stamps are written at the end of this file).
include stamp.mk
stamp = $(OBJ_DIR)/$(1).stamp

MANAGER_VERSION ?=
MANAGER_SEQUENCE ?=
MANAGER_COMPAT ?=
MANAGER_SIGNING_KEY ?=
MANAGER_PUBLIC_KEY ?=
# The apps public key bundled with the manager: every application package is
# signed with its private half (tools/embed_key.py, src/package/apps_key.cpp).
APPS_PUBLIC_KEY ?=
# The desktop installer is the sibling NBTFoundry/installer checkout; only
# installer-release and windows-kit use it.
CARGO ?= cargo
NBT_INSTALLER_DIR ?= $(abspath ../installer)
INSTALLER_TARGET_DIR ?= $(abspath $(BUILD_DIR))/installer
export BUILD_DIR DIST_DIR MANAGER_VERSION MANAGER_SEQUENCE MANAGER_COMPAT
export MANAGER_SIGNING_KEY MANAGER_PUBLIC_KEY APPS_PUBLIC_KEY CARGO NBT_INSTALLER_DIR
export INSTALLER_TARGET_DIR

.PHONY: all host release verify-sdkless installer-release test clean simulator run-simulator qnx qnx-plugin qnx-capture qnx-runner qnx-check vm-test test-apps selftest-apps selftest-host selftest-vm-test plugin-resources windows-kit kit check-cxx check-static-init stack-report pre-commit format fuzz FORCE tsan test-asan
all: release

# The whole kit procedure from a clean commit: QNX checks, kit, copy to the
# exchange folder and checksums there (tools/make_kit.py; KIT_ARGS=--no-copy).
kit:
	python3 tools/make_kit.py $(KIT_ARGS)

release:
	python3 tools/build_release.py check
	$(MAKE) host qnx qnx-plugin qnx-capture qnx-runner
ifneq ($(QNX_CPU),x86)
	$(MAKE) selftest-apps
endif
	QNX_CPU=$(QNX_CPU) python3 tools/build_release.py package

# The desktop installer with dist/manager.nbtr embedded (NBT_INSTALLER_DIR).
installer-release:
	python3 tools/build_release.py installer

windows-kit:
	python3 tools/build_windows_kit.py

check-cxx:
	python3 tools/check_cxx.py

check-static-init: host
	python3 tools/check_static_init.py

stack-report: host
	python3 tools/stack_report.py

format:
	python3 tools/pre_commit.py --format

pre-commit:
	python3 tools/pre_commit.py --all

NBT_SRC = $(sort $(wildcard src/*.cpp src/*/*.cpp))
NBT_LIB_C = src/capture/control.c src/capture/classifier.c src/capture/diag.c src/capture/route.c src/capture/key.c src/capture/back.c src/capture/number_keys.c
# zstd's decoder (third_party/zstd, BSD-3-Clause): compressed packages and
# releases (NBTMGR2, NBTRLS4). Built into the libraries below, so a program
# links it only when it decompresses.
ZSTD_DIR = third_party/zstd/lib
ZSTD_SRC = $(addprefix $(ZSTD_DIR)/,common/debug.c common/entropy_common.c common/error_private.c \
	common/fse_decompress.c common/xxhash.c common/zstd_common.c decompress/huf_decompress.c \
	decompress/zstd_ddict.c decompress/zstd_decompress.c decompress/zstd_decompress_block.c)
ZSTD_DEFS = -DZSTD_DISABLE_ASM -DZSTD_LEGACY_SUPPORT=0 -DZSTD_NO_TRACE -DZSTD_STRIP_ERROR_STRINGS -DXXH_NAMESPACE=ZSTD_
ZSTD_HOST_OBJ = $(patsubst $(ZSTD_DIR)/%.c,$(OBJ_DIR)/host/zstd/%.o,$(ZSTD_SRC))
CPPFLAGS += -isystem $(ZSTD_DIR)
HOST_OBJ = $(patsubst %.cpp,$(OBJ_DIR)/host/%.o,$(NBT_SRC)) $(patsubst %.c,$(OBJ_DIR)/host/%.o,$(NBT_LIB_C)) $(ZSTD_HOST_OBJ)
TESTING_OBJ = $(patsubst %.cpp,$(OBJ_DIR)/testing/%.o,$(NBT_SRC)) $(patsubst %.c,$(OBJ_DIR)/testing/%.o,$(NBT_LIB_C)) $(ZSTD_HOST_OBJ)
HOST_LIB = $(BUILD_DIR)/libnbt.a
TESTING_LIB = $(BUILD_DIR)/libnbt-testing.a

$(BUILD_DIR):
	mkdir -p $@

# Rewritten only when the bundled key changes.
$(BUILD_DIR)/apps-key.inc: FORCE | $(BUILD_DIR)
	python3 tools/embed_key.py '$(APPS_PUBLIC_KEY)' $@
APPS_KEY_OBJ = $(foreach kind,host testing qnx,$(OBJ_DIR)/$(kind)/src/package/apps_key.o)
$(APPS_KEY_OBJ): $(BUILD_DIR)/apps-key.inc
$(APPS_KEY_OBJ): CPPFLAGS += -I$(BUILD_DIR)
$(APPS_KEY_OBJ): QNX_CXXFLAGS += -I$(BUILD_DIR)

$(ZSTD_DIR)/zstd.h:
	@echo "zstd is missing: run 'git submodule update --init'" >&2; exit 1

$(OBJ_DIR)/host/zstd/%.o: $(ZSTD_DIR)/%.c $(ZSTD_DIR)/zstd.h $(call stamp,host)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(ZSTD_DEFS) -fstack-protector-all -w -MD -MP -c $< -o $@

$(OBJ_DIR)/host/%.o: %.cpp $(call stamp,host)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(NBT_CXXFLAGS) -MD -MP -c $< -o $@

$(OBJ_DIR)/testing/%.o: %.cpp $(call stamp,host)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(NBT_CXXFLAGS) -DNBT_TESTING -MD -MP -c $< -o $@

$(OBJ_DIR)/host/%.o: %.c $(call stamp,host)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NBT_CFLAGS) -MD -MP -c $< -o $@

$(OBJ_DIR)/testing/%.o: %.c $(call stamp,host)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NBT_CFLAGS) -DNBT_TESTING -MD -MP -c $< -o $@

# Each program links the SDK's kit after them (LDLIBS); a newer one rebuilds
# them, so the programs relink.
$(HOST_LIB): $(HOST_OBJ) $(SDK_KIT_LIBS) | $(BUILD_DIR)
	rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

$(TESTING_LIB): $(TESTING_OBJ) $(SDK_KIT_LIBS) | $(BUILD_DIR)
	rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

LAUNCHER_TESTING_OBJ = $(filter-out $(OBJ_DIR)/testing/src/gui/ui_renderer.o $(OBJ_DIR)/testing/src/gui/gui_session.o,$(TESTING_OBJ))
LAUNCHER_TESTING_LIB = $(BUILD_DIR)/libnbt-launcher-testing.a

$(LAUNCHER_TESTING_LIB): $(LAUNCHER_TESTING_OBJ) $(SDK_KIT_LIBS) | $(BUILD_DIR)
	rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

# The release image builds two host programs, nbt-verify-release (nbt-apply-patch links VERIFY_LIB), and has no GL
# headers for the kit's host library, which it does not use: it links our
# objects from an archive that needs only the text core.
HOST_CORE_LIB = $(BUILD_DIR)/libnbt-core.a

$(HOST_CORE_LIB): $(HOST_OBJ) $(SDK_TEXT_LIB) | $(BUILD_DIR)
	rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

LVGL_CFLAGS = $(CFLAGS) -fstack-protector-all -w
LVGL_DEPS = $(NBT_SDK_DIR)/ui/lvgl/lv_conf.h $(NBT_SDK_DIR)/ui/lvgl/nbt_lvgl_neon.h $(LVGL_DIR)/lvgl.h

$(LVGL_DIR)/lvgl.h:
	@echo "No LVGL in $(NBT_SDK_DIR): run 'git submodule update --init third_party/lvgl' there" >&2; exit 1

# LVGL itself, built by the SDK (libnbt-lvgl, its NEON blending on the car).
SDK_LIB = $(BUILD_DIR)/sdk/lib
SDK_MAKE = $(MAKE) --no-print-directory -C "$(NBT_SDK_DIR)" BUILD_DIR=$(BUILD_DIR)/sdk QNX_ENV="$(QNX_ENV)" \
	QNX_CPU=$(QNX_CPU)
$(SDK_LIB)/libnbt-lvgl-host.a: $(LVGL_DEPS) FORCE
	+$(SDK_MAKE) $@
$(SDK_LIB)/libnbt-lvgl-qnx-sdp.a: $(LVGL_DEPS) FORCE
	+$(SDK_MAKE) $@
$(SDK_LIB)/libnbt-ui-text-host.a $(SDK_LIB)/libnbt-ui-text-qnx-sdp.a: FORCE
	+$(SDK_MAKE) $@
# The kit's pages (nbt/ui/renderer.hpp) the GUI draws with; its fonts are the
# GUI's own (nbt_font, also the kit's set: no libnbt-ui-fonts).
$(SDK_LIB)/libnbt-ui-host.a $(SDK_LIB)/libnbt-ui-qnx-sdp.a: $(LVGL_DEPS) FORCE
	+$(SDK_MAKE) $@
$(SDK_LIB)/libnbt-kd-host.a $(SDK_LIB)/libnbt-kd-qnx-sdp.a: FORCE
	+$(SDK_MAKE) $@

# The GUI's fonts in its languages (tools/make_fonts.py), built as LVGL is;
# nbt_font.c is their set for the SDK's kit (nbt/ui/font_set.h).
GUI_FONT_SRC = $(sort $(wildcard src/gui/fonts/*.c))

$(BUILD_DIR)/gui-fonts/%.o: src/gui/fonts/%.c $(LVGL_DEPS) $(call stamp,lvgl)
	@mkdir -p $(dir $@)
	$(CC) $(LVGL_CPPFLAGS) -idirafter $(NBT_SDK_DIR)/include -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE $(LVGL_CFLAGS) -MD -MP -c $< -o $@

$(BUILD_DIR)/libgui-fonts.a: $(patsubst src/gui/fonts/%.c,$(BUILD_DIR)/gui-fonts/%.o,$(GUI_FONT_SRC))
	rm -f $@
	$(AR) rcs $@ $^

# What the GUI draws with, in link order.
GUI_LVGL_LIBS = $(SDK_LIB)/libnbt-ui-host.a $(BUILD_DIR)/libgui-fonts.a $(SDK_LIB)/libnbt-lvgl-host.a
GUI_LVGL_QNX_LIBS = $(SDK_LIB)/libnbt-ui-qnx-sdp.a $(BUILD_DIR)/libgui-fonts-qnx.a \
	$(SDK_LIB)/libnbt-lvgl-qnx-sdp.a $(SDK_LIB)/libnbt-ui-text-qnx-sdp.a

HOST_BINS = phone-test most-monitor core-test bridge-test most-test target-test nbt-verify nbt-verify-release release-copy-probe manager-state-test manager-store-probe manager-stage-probe manager-setup-probe manager-plugin-probe manager-plugin-swap-probe manager-refresh-probe fs-probe transaction-probe frame-test ui-test hold-test app-return-test focus-loss-test controller-config-test log-test test-app-host session-test http-test process-probe manager-probe managerd-test client-probe ui-probe qr-probe most-input-probe manager-gui-host launcher-host
HOST_BINS += apple-mux-test touch-test app-log-test crash-report-test controller-feed-test gamepad-test usb-gamepad-test focus-test app-pause-test input-trace-test capture-test capture-shim-test capture-install-probe hmi-restart-test language-test theme-test redraw-test plugin-texts
HOST_BINS += phone-usb-probe usb-ownership-probe phone-usb-lifecycle-probe apple-port-probe
HOST_BINS += app-menu-test focus-order-test vmost-test
HOST_BINS += nbt-apply-patch
HOST_BINS += app-artwork-test presentation-probe spawn-started-probe
HOST_BINS += gateway-get-test return-chain-test plugin-life-test plugin-hold-test idrive-journeys phone-display-test start-guard-test display-deadline-test

host: $(addprefix $(BUILD_DIR)/,$(HOST_BINS)) $(BUILD_DIR)/libfake_dsi.so $(BUILD_DIR)/libfake_dsi_services.so $(BUILD_DIR)/libfake_dsi_base.so $(BUILD_DIR)/libfake_vmost.so $(BUILD_DIR)/libfake_usbdi.so $(BUILD_DIR)/libnbt-capture-observer.so $(BUILD_DIR)/libnbt-capture-active.so

define HOST_LINK
$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)
endef

$(BUILD_DIR)/usb-ownership-probe: $(OBJ_DIR)/host/tests/usb_ownership_probe.o $(HOST_LIB)
	$(HOST_LINK) -pthread

$(BUILD_DIR)/phone-usb-lifecycle-probe: $(OBJ_DIR)/testing/tests/phone_usb_lifecycle_probe.o $(OBJ_DIR)/testing/tests/positive_fcntl.o $(TESTING_LIB)
	$(HOST_LINK) -pthread -ldl -Wl,--wrap=fcntl

$(BUILD_DIR)/phone-usb-probe: $(OBJ_DIR)/testing/tests/phone_usb_probe.o $(OBJ_DIR)/testing/tests/positive_fcntl.o $(TESTING_LIB)
	$(HOST_LINK) -pthread -ldl -Wl,--wrap=fcntl

$(BUILD_DIR)/apple-port-probe: $(OBJ_DIR)/testing/tests/apple_port_probe.o $(TESTING_LIB)
	$(HOST_LINK) -pthread -ldl

$(BUILD_DIR)/apple-mux-test: $(OBJ_DIR)/host/tests/test_apple_mux.o $(HOST_LIB)
	$(HOST_LINK)

$(BUILD_DIR)/phone-test: $(OBJ_DIR)/host/tests/test_phone.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/bridge-test: $(OBJ_DIR)/host/tests/test_bridge.o $(HOST_LIB)
	$(HOST_LINK)

$(OBJ_DIR)/usb-shim/%.o: src/gamepad/%.cpp $(call stamp,host)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) -Itests/fake_usb -D__QNX__ $(CXXFLAGS) $(NBT_CXXFLAGS) -MD -MP -c $< -o $@
$(OBJ_DIR)/usb-shim/%.o: src/usb/%.cpp $(call stamp,host)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) -Itests/fake_usb -D__QNX__ $(CXXFLAGS) $(NBT_CXXFLAGS) -MD -MP -c $< -o $@
# Desktop builds of the USB code (src/usb) run on tests/fake_usb: libusbdi
# comes from NBT_TEST_USBDI_LIBRARY (tests/fake_usbdi.c) under NBT_TESTING.
$(OBJ_DIR)/host/src/usb/%.o $(OBJ_DIR)/testing/src/usb/%.o: CPPFLAGS += -Itests/fake_usb -DNBT_USB_FAKE
$(OBJ_DIR)/host/tests/test_usb_gamepad.o: tests/test_usb_gamepad.cpp $(call stamp,host)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) -Itests/fake_usb $(CXXFLAGS) $(NBT_CXXFLAGS) -MD -MP -c $< -o $@
$(BUILD_DIR)/usb-gamepad-test: $(OBJ_DIR)/host/tests/test_usb_gamepad.o $(OBJ_DIR)/usb-shim/usb_device.o $(OBJ_DIR)/usb-shim/usb_transport.o $(OBJ_DIR)/usb-shim/usb_discovery.o $(OBJ_DIR)/usb-shim/usb_configuration.o $(OBJ_DIR)/usb-shim/usbdi.o $(HOST_LIB)
	$(HOST_LINK) -pthread -ldl

$(BUILD_DIR)/gamepad-test: $(OBJ_DIR)/testing/tests/test_gamepad.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -pthread -ldl -lm
$(BUILD_DIR)/most-test: $(OBJ_DIR)/host/tests/test_most.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/gateway-get-test: $(OBJ_DIR)/host/tests/test_gateway_get.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/target-test: $(OBJ_DIR)/host/tests/test_target.o $(HOST_LIB)
	$(HOST_LINK)
# app-release.yml's verify job builds nbt-verify from a checkout without the
# SDK: from our objects outside the GUI and the car-screen display, none of
# which needs it (make verify-sdkless checks this).
VERIFY_LIB = $(BUILD_DIR)/libnbt-verify.a
$(VERIFY_LIB): $(filter-out $(OBJ_DIR)/host/src/gui/% $(OBJ_DIR)/host/src/display/%,$(HOST_OBJ)) | $(BUILD_DIR)
	rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)
$(BUILD_DIR)/nbt-verify: $(OBJ_DIR)/host/tools/verify.o $(VERIFY_LIB)
	$(CXX) $(LDFLAGS) -o $@ $^ $(filter-out $(SDK_KIT_LIBS),$(LDLIBS))
$(BUILD_DIR)/nbt-apply-patch: $(OBJ_DIR)/host/tools/apply_patch.o $(VERIFY_LIB)
	$(CXX) $(LDFLAGS) -o $@ $^ $(filter-out $(SDK_KIT_LIBS),$(LDLIBS))
verify-sdkless:
	$(MAKE) --no-print-directory NBT_SDK_DIR=$(BUILD_DIR)/no-sdk BUILD_DIR=$(BUILD_DIR)/verify-sdkless \
		OBJ_DIR=$(BUILD_DIR)/verify-sdkless/obj $(BUILD_DIR)/verify-sdkless/nbt-verify
$(BUILD_DIR)/nbt-verify-release: $(OBJ_DIR)/host/tools/verify_release.o $(HOST_CORE_LIB)
	$(CXX) $(LDFLAGS) -o $@ $^ $(filter-out $(SDK_UI_LIB) $(SDK_KD_LIB),$(LDLIBS))
$(BUILD_DIR)/release-copy-probe: $(OBJ_DIR)/host/tests/release_copy_probe.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/manager-state-test: $(OBJ_DIR)/host/tests/test_manager_state.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/frame-test: $(OBJ_DIR)/host/tests/test_frame.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/touch-test: $(OBJ_DIR)/host/tests/test_touch.o $(HOST_LIB)
	$(HOST_LINK)

$(BUILD_DIR)/hold-test: $(OBJ_DIR)/host/tests/test_hmi_hold.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/app-return-test: $(OBJ_DIR)/host/tests/test_app_return.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/plugin-life-test: $(OBJ_DIR)/testing/tests/test_plugin_life.o $(OBJ_DIR)/testing/plugin/plugin_life.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/plugin-hold-test: $(OBJ_DIR)/testing/tests/test_plugin_hold.o $(addprefix $(OBJ_DIR)/testing/plugin/,app_hold_poll.o app_return_poll.o hold_popup_poll.o) $(TESTING_LIB)
	$(HOST_LINK)
# The whole plugin and the whole capture shim in a scripted iDrive; only the sender's threads and the
# spawn are the scene's (tests/idrive_scene.hpp).
IDRIVE_SCENE_OBJ = $(addprefix $(OBJ_DIR)/testing/tests/,test_idrive_journeys.o idrive_scene.o car_files.o) $(patsubst %.cpp,$(OBJ_DIR)/testing/%.o,$(filter-out plugin/plugin_spawn.cpp plugin/hmi_threads.cpp,$(wildcard plugin/*.cpp)))
$(BUILD_DIR)/idrive-journeys: $(IDRIVE_SCENE_OBJ) $(TESTING_LIB) $(BUILD_DIR)/libnbt-capture-active.so $(BUILD_DIR)/libfake_dsi_base.so
	$(CXX) $(LDFLAGS) -Wl,-rpath,$(abspath $(BUILD_DIR)) -o $@ $^ $(LDLIBS) -pthread -ldl
$(BUILD_DIR)/phone-display-test: $(OBJ_DIR)/testing/tests/test_phone_display.o $(OBJ_DIR)/testing/plugin/phone_display.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/display-deadline-test: $(OBJ_DIR)/host/tests/test_display_deadline.o $(SDK_KD_LIB)
	$(CXX) $(LDFLAGS) -o $@ $^ -ldl -lpthread
$(BUILD_DIR)/start-guard-test: $(OBJ_DIR)/testing/tests/test_start_guard.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/focus-loss-test: $(OBJ_DIR)/host/tests/test_focus_loss.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/focus-test: $(OBJ_DIR)/host/tests/test_focus_sender.o $(HOST_LIB)
	$(HOST_LINK) -pthread
$(BUILD_DIR)/app-pause-test: $(OBJ_DIR)/host/tests/test_app_pause.o $(HOST_LIB)
	$(HOST_LINK) -pthread -ldl
$(BUILD_DIR)/input-trace-test: $(OBJ_DIR)/host/tests/test_input_trace.o $(HOST_LIB)
	$(HOST_LINK) -pthread
$(BUILD_DIR)/controller-feed-test: $(OBJ_DIR)/host/tests/test_controller_feed.o $(HOST_LIB)
	$(HOST_LINK) -pthread
$(BUILD_DIR)/controller-config-test: $(OBJ_DIR)/host/tests/test_controller_config.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/session-test: $(OBJ_DIR)/host/tests/test_session.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/http-test: $(OBJ_DIR)/host/tests/test_http.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/core-test: $(OBJ_DIR)/testing/tests/core_test.o $(TESTING_LIB)
	$(HOST_LINK) -pthread
$(BUILD_DIR)/qr-probe: $(OBJ_DIR)/host/tests/qr_probe.o $(HOST_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/most-monitor: $(OBJ_DIR)/host/apps/most-monitor/main.o $(HOST_LIB)
	$(HOST_LINK)

$(BUILD_DIR)/most-input-probe: $(OBJ_DIR)/host/tests/most_input_probe.o $(HOST_LIB)
	$(HOST_LINK) -pthread -ldl
$(BUILD_DIR)/nbt-simulator: $(OBJ_DIR)/testing/tools/simulator.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lX11 -lm

$(BUILD_DIR)/app-artwork-test: $(OBJ_DIR)/testing/tests/test_app_artwork.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm

$(BUILD_DIR)/presentation-probe: $(OBJ_DIR)/testing/tests/presentation_probe.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm

$(BUILD_DIR)/ui-test: $(OBJ_DIR)/host/tests/test_ui.o $(HOST_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm
$(BUILD_DIR)/app-menu-test: $(OBJ_DIR)/testing/tests/test_app_menu.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm
$(BUILD_DIR)/focus-order-test: $(OBJ_DIR)/testing/tests/test_focus_order.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm
$(BUILD_DIR)/language-test: $(OBJ_DIR)/host/tests/test_language.o $(HOST_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm
$(BUILD_DIR)/theme-test: $(OBJ_DIR)/testing/tests/test_theme.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm
$(BUILD_DIR)/redraw-test: $(OBJ_DIR)/testing/tests/test_redraw.o $(OBJ_DIR)/testing/tests/fake_screen.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm

$(BUILD_DIR)/manager-store-probe: $(OBJ_DIR)/testing/tests/manager_store_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/manager-stage-probe: $(OBJ_DIR)/testing/tests/manager_stage_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/manager-setup-probe: $(OBJ_DIR)/testing/tests/manager_setup_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/manager-plugin-probe: $(OBJ_DIR)/testing/tests/manager_plugin_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/manager-plugin-swap-probe: $(OBJ_DIR)/testing/tests/manager_plugin_swap_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/manager-refresh-probe: $(OBJ_DIR)/testing/tests/manager_refresh_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/fs-probe: $(OBJ_DIR)/testing/tests/fs_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/transaction-probe: $(OBJ_DIR)/testing/tests/transaction_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/log-test: $(OBJ_DIR)/testing/tests/test_log.o $(TESTING_LIB)
	$(HOST_LINK) -pthread
$(BUILD_DIR)/app-log-test: $(OBJ_DIR)/testing/tests/test_app_log.o $(TESTING_LIB)
	$(HOST_LINK) -pthread -Wl,--wrap=fstat,--wrap=write,--wrap=fsync,--wrap=lseek
$(BUILD_DIR)/crash-report-test: $(OBJ_DIR)/testing/tests/test_crash_report.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/process-probe: $(OBJ_DIR)/testing/tests/process_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/spawn-started-probe: $(OBJ_DIR)/testing/tests/spawn_started_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/manager-probe: $(OBJ_DIR)/testing/tests/manager_probe.o $(TESTING_LIB)
	$(HOST_LINK) -pthread -ldl
$(BUILD_DIR)/managerd-test: $(OBJ_DIR)/testing/apps/managerd/main.o $(TESTING_LIB)
	$(HOST_LINK) -pthread -ldl
$(BUILD_DIR)/client-probe: $(OBJ_DIR)/testing/tests/client_probe.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/ui-probe: $(OBJ_DIR)/testing/tests/ui_probe.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm
$(BUILD_DIR)/manager-gui-host: $(OBJ_DIR)/testing/apps/manager/main.o $(OBJ_DIR)/testing/tests/fake_screen.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -pthread -ldl -lm
$(BUILD_DIR)/launcher-host: $(OBJ_DIR)/testing/apps/manager/launcher.o $(LAUNCHER_TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/test-app-host: $(OBJ_DIR)/testing/tests/fake_app.o $(OBJ_DIR)/testing/tests/fake_screen.o $(TESTING_LIB)
	$(HOST_LINK) -pthread -ldl

$(BUILD_DIR)/libfake_dsi.so: tests/fake_dsi.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NBT_CFLAGS) -fPIC $< $(LDFLAGS) -shared -o $@
$(BUILD_DIR)/libfake_dsi_services.so: tests/fake_dsi_services.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NBT_CFLAGS) -fPIC $< $(LDFLAGS) -shared -pthread -o $@
$(BUILD_DIR)/libfake_dsi_base.so: tests/fake_dsi_base.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NBT_CFLAGS) -fPIC $< $(LDFLAGS) -shared -pthread -o $@
$(BUILD_DIR)/libfake_vmost.so: tests/fake_vmost.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NBT_CFLAGS) -fPIC $< $(LDFLAGS) -shared -pthread -o $@
$(BUILD_DIR)/vmost-test: $(OBJ_DIR)/host/tests/test_vmost.o $(HOST_LIB)
	$(HOST_LINK) -pthread -ldl
$(BUILD_DIR)/libfake_usbdi.so: tests/fake_usbdi.cpp tests/fake_usb/sys/usbdi.h | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) -Itests/fake_usb $(CXXFLAGS) $(NBT_CXXFLAGS) -fPIC $< $(LDFLAGS) -shared -pthread -o $@
$(BUILD_DIR)/libnbt-capture-observer.so: src/capture/control.c src/capture/classifier.c src/capture/route.c src/capture/key.c src/capture/shim_env.c src/capture/shim_diag.c src/capture/back.c src/capture/number_keys.c src/capture/shim_key.c src/capture/shim_back.c src/capture/shim.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NBT_CFLAGS) -DNBT_TESTING -DNBT_CAPTURE_OBSERVER=1 -fPIC -fvisibility=hidden $^ $(LDFLAGS) -shared -Wl,-z,defs -pthread -ldl -o $@
$(BUILD_DIR)/libnbt-capture-active.so: src/capture/control.c src/capture/classifier.c src/capture/route.c src/capture/key.c src/capture/shim_env.c src/capture/shim_diag.c src/capture/back.c src/capture/number_keys.c src/capture/shim_key.c src/capture/shim_back.c src/capture/shim.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NBT_CFLAGS) -DNBT_TESTING -DNBT_CAPTURE_OBSERVER=0 -fPIC -fvisibility=hidden $^ $(LDFLAGS) -shared -Wl,-z,defs -pthread -ldl -o $@
$(BUILD_DIR)/capture-test: $(OBJ_DIR)/testing/tests/test_capture.o $(OBJ_DIR)/testing/plugin/hmi_key.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/hmi-restart-test: $(OBJ_DIR)/testing/tests/test_hmi_restart.o $(TESTING_LIB)
	$(HOST_LINK)
$(BUILD_DIR)/capture-shim-test: $(OBJ_DIR)/testing/tests/test_capture_shim.o $(BUILD_DIR)/libfake_dsi_base.so $(TESTING_LIB)
	$(CC) $(LDFLAGS) -Wl,-rpath,$(abspath $(BUILD_DIR)) -o $@ $^ -pthread -ldl
$(BUILD_DIR)/return-chain-test: $(OBJ_DIR)/testing/tests/test_return_chain.o $(BUILD_DIR)/libfake_dsi_base.so $(TESTING_LIB)
	$(CXX) $(LDFLAGS) -Wl,-rpath,$(abspath $(BUILD_DIR)) -o $@ $^ -pthread -ldl
$(BUILD_DIR)/capture-install-probe: $(OBJ_DIR)/testing/tests/capture_install_probe.o $(TESTING_LIB)
	$(HOST_LINK)

simulator: $(BUILD_DIR)/nbt-simulator
run-simulator: $(BUILD_DIR)/nbt-simulator
	$(BUILD_DIR)/nbt-simulator $(SCALE)

# selftest-host after host (they share the SDK's libraries): no test of the self test is skipped.
test: host check-cxx verify-sdkless
	+$(MAKE) selftest-host
	$(BUILD_DIR)/usb-ownership-probe
	$(BUILD_DIR)/apple-mux-test
	$(BUILD_DIR)/phone-test
	$(BUILD_DIR)/core-test
	$(BUILD_DIR)/bridge-test
	$(BUILD_DIR)/most-test
	$(BUILD_DIR)/gateway-get-test
	$(BUILD_DIR)/gamepad-test
	$(BUILD_DIR)/controller-feed-test
	$(BUILD_DIR)/usb-gamepad-test
	$(BUILD_DIR)/hmi-restart-test
	$(BUILD_DIR)/target-test
	$(BUILD_DIR)/vmost-test
	$(BUILD_DIR)/manager-state-test
	$(BUILD_DIR)/frame-test
	$(BUILD_DIR)/ui-test
	$(BUILD_DIR)/app-menu-test
	$(BUILD_DIR)/focus-order-test
	$(BUILD_DIR)/app-artwork-test
	$(BUILD_DIR)/language-test
	$(BUILD_DIR)/theme-test
	$(BUILD_DIR)/redraw-test
	$(BUILD_DIR)/hold-test
	$(BUILD_DIR)/app-return-test
	$(BUILD_DIR)/focus-loss-test
	$(BUILD_DIR)/plugin-life-test
	$(BUILD_DIR)/plugin-hold-test
	$(BUILD_DIR)/phone-display-test
	$(BUILD_DIR)/start-guard-test
	$(BUILD_DIR)/display-deadline-test
	$(BUILD_DIR)/touch-test
	$(BUILD_DIR)/focus-test
	$(BUILD_DIR)/app-pause-test
	$(BUILD_DIR)/input-trace-test
	$(BUILD_DIR)/controller-config-test
	$(BUILD_DIR)/log-test
	$(BUILD_DIR)/app-log-test
	$(BUILD_DIR)/crash-report-test
	$(BUILD_DIR)/session-test
	$(BUILD_DIR)/http-test
	$(BUILD_DIR)/capture-test
	NBT_BUILD_DIR=$(abspath $(BUILD_DIR)) python3 tools/run_tests.py $(TEST_ARGS)

# The same under ASan and UBSan (README, "Sanitizers"), in a build folder of its own.
ASAN_FLAGS = -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie
test-asan:
	NBT_TEST_ASAN=1 ASAN_OPTIONS=detect_leaks=0:verify_asan_link_order=0 $(MAKE) BUILD_DIR=$(BUILD_DIR)/asan \
		CFLAGS='$(ASAN_FLAGS)' CXXFLAGS='$(ASAN_FLAGS)' LDFLAGS='-fsanitize=address,undefined -no-pie' \
		HOST_CXX='$(CXX) -fsanitize=address,undefined -no-pie' test

$(BUILD_DIR)/fuzz-test: $(OBJ_DIR)/testing/tests/fuzz.o $(TESTING_LIB) $(GUI_LVGL_LIBS)
	$(HOST_LINK) -lm

# The threads under ThreadSanitizer: the GUI's worker channel
# (src/gui/worker_channel.cpp; a request answered after 3.5 s while the UI loop
# keeps polling, five times), the worker's Wi-Fi Direct preparation
# (src/worker/wifi_direct_job.cpp; the Wi-Fi Direct session tests) and its job
# for verification and copies (src/worker/worker_job.cpp; the transaction
# tests). Any report fails.
TSAN_BUILD_DIR ?= $(BUILD_DIR)/tsan
tsan:
	$(MAKE) BUILD_DIR=$(TSAN_BUILD_DIR) \
		CFLAGS='-O1 -g -fsanitize=thread -fno-omit-frame-pointer' \
		CXXFLAGS='-O1 -g -fsanitize=thread -fno-omit-frame-pointer' \
		LDFLAGS='-fsanitize=thread' $(TSAN_BUILD_DIR)/client-probe $(TSAN_BUILD_DIR)/managerd-test \
		$(TSAN_BUILD_DIR)/transaction-probe $(TSAN_BUILD_DIR)/nbt-apply-patch $(TSAN_BUILD_DIR)/manager-probe \
		$(TSAN_BUILD_DIR)/libfake_dsi.so
	@set -e; rm -f $(TSAN_BUILD_DIR)/tsan-report.*; \
	export TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1 log_path=$(TSAN_BUILD_DIR)/tsan-report"; \
	for run in 1 2 3 4 5; do $(TSAN_BUILD_DIR)/client-probe keepalive && $(TSAN_BUILD_DIR)/client-probe stop; done; \
	cd tests && NBT_BUILD_DIR=$(TSAN_BUILD_DIR) python3 -m unittest -q test_wifi_direct test_transaction test_patch; \
	if ls $(TSAN_BUILD_DIR)/tsan-report.* >/dev/null 2>&1; then cat $(TSAN_BUILD_DIR)/tsan-report.*; exit 1; fi; \
	echo "tsan: OK"

FUZZ_BUILD_DIR ?= $(BUILD_DIR)/fuzz
FUZZ_SECONDS ?= 1
FUZZ_TARGETS = apple-mux diag gamepad-wire gamepad-gip gamepad-sony http phone-wire phone-signature phone-pair phone-context control package-header package-manifest release-manifest settings-schema settings-values controller-config installed-record journal most-codec most-joiner ccs most-policy files-policy bridge-requirement bridge-status wfd-most capture-control capture-stream starter-config language cds-policy net-policy bridge-hold zip-archive payload-note touch-frame most-tunnel zstd-stream patch-header patch-segments accessory-wire wifi-wire spp-wire tap-wire tap-policy tap-frame capture-wire capture-band hud-wire
fuzz:
	$(MAKE) BUILD_DIR=$(FUZZ_BUILD_DIR) \
		CFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie' \
		CXXFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie' \
		LDFLAGS='-fsanitize=address,undefined -no-pie' $(FUZZ_BUILD_DIR)/fuzz-test
	@set -e; for target in $(FUZZ_TARGETS); do \
		for input in tests/corpus/$$target/*; do \
			if test -f "$$input"; then \
				ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
					$(FUZZ_BUILD_DIR)/fuzz-test --replay $$target "$$input"; \
			fi; \
		done; \
		ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
			NBT_FUZZ_CORPUS_DIR=$(abspath tests/corpus) $(FUZZ_BUILD_DIR)/fuzz-test $$target $(FUZZ_SECONDS); \
	done

QCC ?= qcc
QNX_SCREEN_LIBDIR ?=
RHMI_LIBDIR ?=
export QCC QNX_SCREEN_LIBDIR RHMI_LIBDIR
# By QNX_CPU: qcc's variants, the binutils' prefix, the flags only ARM takes and the link flags.
# The PluginApp library lives in HmiMain3D, so it takes that process's C++ library: libstdc++ on
# Evo, Dinkum's libcpp-ne on the original NBT, whose loader is only known to read DT_HASH (its
# libraries carry no other).
ifeq ($(QNX_CPU),x86)
QNX_C_VARIANT = -Vgcc_ntox86
QNX_TOOLS = ntox86
QNX_PLUGIN_VARIANT = $(QNX_C_VARIANT)_cpp-ne
# (binutils 2.19 has no BMI2, nor has the Atom: zstd's run-time choice of it is left out.)
QNX_ZSTD_CPU = -DDYNAMIC_BMI2=0
QNX_LDFLAGS = -Wl,--hash-style=both
PLUGIN_RESOURCE_FLAGS = --original-nbt
# No QNX Screen on the original NBT (its libscreen is off the loader's path): the GUI links none.
QNX_GUI_SCREEN =
else
QNX_GUI_SCREEN = -L$(QNX_SCREEN_LIBDIR) -lscreen
QNX_C_VARIANT = -Vgcc_ntoarmv7le
QNX_TOOLS = ntoarmv7
QNX_NEON = -Wc,-mfpu=neon
QNX_ZSTD_CPU = $(QNX_NEON) -Wc,-mno-unaligned-access
QNX_PLUGIN_VARIANT = $(QNX_VARIANT)
endif
QNX_VARIANT = $(QNX_C_VARIANT)_gpp
# qcc passes gcc options it does not know only through -Wc. It pipes the
# compiler's output, so -auxbase-strip puts each .su file beside its object
# (stack-report) instead of in the current directory.
QNX_LVGL_CPPFLAGS = -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -I$(NBT_SDK_DIR)/ui/lvgl -Wc,-isystem,$(LVGL_DIR)
QNX_CXXFLAGS = $(QNX_VARIANT) -Wc,-std=c++11 -Wc,-fno-exceptions -Wc,-fno-rtti -fstack-protector-all -fstack-usage -Wc,-auxbase-strip,$@ -O2 -D_QNX_SOURCE -Wc,-Wall -Wc,-Wextra -Wc,-Werror -Iinclude -Wc,-idirafter,$(NBT_SDK_DIR)/include $(QNX_LVGL_CPPFLAGS) -Wc,-isystem,$(ZSTD_DIR)
QNX_AR ?= $(QNX_TOOLS)-ar
QNX_READELF ?= $(QNX_TOOLS)-readelf
QNX_NM ?= $(QNX_TOOLS)-nm
QNX_SIZE ?= $(QNX_TOOLS)-size
QNX_STRIP ?= $(QNX_TOOLS)-strip
# QNX binaries are linked here with their symbols, to read crash addresses;
# the stripped copies in BUILD_DIR are the ones packaged and shipped.
QNX_UNSTRIPPED = $(BUILD_DIR)/qnx-unstripped
QNX_EXECUTABLES = nbt-managerd-qnx nbt-manager-launcher nbt-manager-gui nbt-verify-release-qnx most-monitor-qnx
# qcc ignores -MMD/-MP (it once wrote a file named "-MP"), so no QNX object
# was rebuilt when a header changed: dev31 shipped a GUI whose objects
# disagreed on UiController's layout. The preprocessor takes them directly.
QNX_DEPFLAGS = -Wp,-MD,$(@:.o=.d) -Wp,-MP -Wp,-MT,$@
QNX_ZSTD_OBJ = $(patsubst $(ZSTD_DIR)/%.c,$(OBJ_DIR)/qnx/zstd/%.o,$(ZSTD_SRC))
QNX_OBJ = $(patsubst %.cpp,$(OBJ_DIR)/qnx/%.o,$(NBT_SRC)) $(patsubst %.c,$(OBJ_DIR)/qnx/%.o,$(NBT_LIB_C)) $(QNX_ZSTD_OBJ)
QNX_LIB = $(BUILD_DIR)/libnbt-qnx.a
# What QNX programs link: our library, then the SDK's kit and text core.
QNX_LIBS = $(QNX_LIB) $(SDK_LIB)/libnbt-ui-qnx-sdp.a $(SDK_LIB)/libnbt-ui-text-qnx-sdp.a
# The original NBT's display; NBT Evo's programs link nothing of it.
ifeq ($(QNX_CPU),x86)
QNX_LIBS += $(SDK_LIB)/libnbt-kd-qnx-sdp.a
endif

$(OBJ_DIR)/qnx/%.o: %.cpp $(call stamp,qnx)
	@mkdir -p $(dir $@)
	$(QCC) $(QNX_CXXFLAGS) $(QNX_DEPFLAGS) -c $< -o $@

QNX_C_COMPILE = $(QCC) -O2 $(QNX_C_VARIANT) -D_QNX_SOURCE -Wc,-std=c99 -Wc,-Wall -Wc,-Wextra -Wc,-Werror -fstack-protector-all -Iinclude
# LVGL with NEON on ARM (lv_conf.h: its blending), the same calling convention as
# the rest (softfp); gcc 4.8 does not vectorise on its own at -O2.
QNX_LVGL_COMPILE = $(QCC) -O2 $(QNX_C_VARIANT) $(QNX_NEON) -D_QNX_SOURCE -Wc,-std=c99 -fstack-protector-all -w $(QNX_LVGL_CPPFLAGS)

# zstd with NEON on ARM: its 8- and 16-byte copies are vld1/vst1 on bytes, which
# the car's strict alignment allows (other unaligned reads stay byte loads).
QNX_ZSTD_COMPILE = $(QCC) -O2 $(QNX_C_VARIANT) $(QNX_ZSTD_CPU) -D_QNX_SOURCE -Wc,-std=c99 -fstack-protector-all -w $(ZSTD_DEFS)

$(OBJ_DIR)/qnx/zstd/%.o: $(ZSTD_DIR)/%.c $(ZSTD_DIR)/zstd.h $(call stamp,qnx)
	@mkdir -p $(dir $@)
	$(QNX_ZSTD_COMPILE) $(QNX_DEPFLAGS) -c $< -o $@

$(OBJ_DIR)/qnx/%.o: %.c $(call stamp,qnx)
	@mkdir -p $(dir $@)
	$(QNX_C_COMPILE) $(QNX_DEPFLAGS) -c $< -o $@

$(QNX_LIB): $(QNX_OBJ) | $(BUILD_DIR)
	rm -f $@
	$(QNX_AR) rcs $@ $^

$(BUILD_DIR)/gui-fonts-qnx/%.o: src/gui/fonts/%.c $(LVGL_DEPS) $(call stamp,lvgl-qnx)
	@mkdir -p $(dir $@)
	$(QNX_LVGL_COMPILE) -Wc,-idirafter,$(NBT_SDK_DIR)/include -c $< -o $@

$(BUILD_DIR)/libgui-fonts-qnx.a: $(patsubst src/gui/fonts/%.c,$(BUILD_DIR)/gui-fonts-qnx/%.o,$(GUI_FONT_SRC))
	rm -f $@
	$(QNX_AR) rcs $@ $^

# The GUI's banner shows MANAGER_VERSION; the stamp changes only with its value.
$(BUILD_DIR)/manager-version: FORCE | $(BUILD_DIR)
	@echo '$(MANAGER_VERSION)' | cmp -s - $@ || echo '$(MANAGER_VERSION)' > $@
FORCE:
$(OBJ_DIR)/qnx/apps/manager/main-versioned.o: apps/manager/main.cpp $(BUILD_DIR)/manager-version $(call stamp,qnx)
	@mkdir -p $(dir $@)
	$(QCC) $(QNX_CXXFLAGS) $(if $(MANAGER_VERSION),'-DNBT_MANAGER_VERSION="$(MANAGER_VERSION)"') $(QNX_DEPFLAGS) -c $< -o $@

qnx: $(QNX_LIBS) $(QNX_TARGET)/$(QNX_CPU)/lib/libusbdi.a $(GUI_LVGL_QNX_LIBS) $(OBJ_DIR)/qnx/apps/managerd/main.o $(OBJ_DIR)/qnx/apps/manager/launcher.o $(OBJ_DIR)/qnx/apps/manager/main-versioned.o $(OBJ_DIR)/qnx/tools/verify_release.o $(OBJ_DIR)/qnx/apps/most-monitor/main.o | $(BUILD_DIR)
	test -n "$(QNX_SCREEN_LIBDIR)"
	mkdir -p $(QNX_UNSTRIPPED)
	$(QCC) $(QNX_VARIANT) $(QNX_LDFLAGS) -lang-c++ $(OBJ_DIR)/qnx/apps/managerd/main.o $(QNX_LIBS) $(QNX_TARGET)/$(QNX_CPU)/lib/libusbdi.a -lcrypto -lz -lsocket -o $(QNX_UNSTRIPPED)/nbt-managerd-qnx
	$(QCC) $(QNX_VARIANT) $(QNX_LDFLAGS) -lang-c++ $(OBJ_DIR)/qnx/apps/manager/launcher.o $(QNX_LIBS) -lcrypto -lz -o $(QNX_UNSTRIPPED)/nbt-manager-launcher
	$(QCC) $(QNX_VARIANT) $(QNX_LDFLAGS) -lang-c++ $(OBJ_DIR)/qnx/apps/manager/main-versioned.o $(QNX_LIBS) $(QNX_TARGET)/$(QNX_CPU)/lib/libusbdi.a $(GUI_LVGL_QNX_LIBS) $(QNX_GUI_SCREEN) -lcrypto -lsocket -lm -o $(QNX_UNSTRIPPED)/nbt-manager-gui
	$(QCC) $(QNX_VARIANT) $(QNX_LDFLAGS) -lang-c++ $(OBJ_DIR)/qnx/tools/verify_release.o $(QNX_LIBS) -lcrypto -o $(QNX_UNSTRIPPED)/nbt-verify-release-qnx
	$(QCC) $(QNX_VARIANT) $(QNX_LDFLAGS) -lang-c++ $(OBJ_DIR)/qnx/apps/most-monitor/main.o $(QNX_LIBS) -lsocket -lcrypto -o $(QNX_UNSTRIPPED)/most-monitor-qnx
	for name in $(QNX_EXECUTABLES); do $(QNX_STRIP) -o $(BUILD_DIR)/$$name $(QNX_UNSTRIPPED)/$$name || exit 1; done
	cp $(OBJ_DIR)/qnx/src/gui/worker_client.o $(BUILD_DIR)/client-qnx.o
	cp $(OBJ_DIR)/qnx/src/launcher/slot_state.o $(BUILD_DIR)/manager-state-qnx.o
	cp $(OBJ_DIR)/qnx/src/launcher/slot_store.o $(BUILD_DIR)/manager-store-qnx.o
	cp $(OBJ_DIR)/qnx/src/launcher/stager.o $(BUILD_DIR)/manager-stage-qnx.o
	cp $(OBJ_DIR)/qnx/src/launcher/manager_setup.o $(BUILD_DIR)/manager-setup-qnx.o
	cp $(OBJ_DIR)/qnx/src/launcher/plugin_installer.o $(BUILD_DIR)/manager-plugin-qnx.o

qnx-capture: | $(BUILD_DIR)
	mkdir -p $(QNX_UNSTRIPPED)
	$(QCC) -O2 $(QNX_C_VARIANT) -D_QNX_SOURCE -DNBT_CAPTURE_OBSERVER=0 -Wc,-std=c99 -Wc,-Wall -Wc,-Wextra -Wc,-Werror -fPIC -fvisibility=hidden -shared -Iinclude -Wl,-soname,libnbt-capture.so -Wl,-z,defs -Wl,--exclude-libs,ALL $(QNX_LDFLAGS) -o $(QNX_UNSTRIPPED)/libnbt-capture.so src/capture/control.c src/capture/classifier.c src/capture/route.c src/capture/key.c src/capture/shim_env.c src/capture/shim_diag.c src/capture/back.c src/capture/number_keys.c src/capture/shim_key.c src/capture/shim_back.c src/capture/shim.c
	$(QNX_STRIP) -o $(BUILD_DIR)/libnbt-capture.so $(QNX_UNSTRIPPED)/libnbt-capture.so

# nbt-runner, the release's runner component (NBTRLS3, docs/manager-release.md),
# built by the SDK checkout at NBT_SDK_DIR: CI checks out the commit sdk.ref
# names. Its own check: imports only what QNX 6.5.0 SP1 provides.
QNX_ENV ?=
# The kits' test application, built on the SDK at NBT_SDK_DIR without the QNX
# SDP: an ordinary QNX program and a module for nbt-runner (apps/test/test-app.mk).
test-apps: | $(BUILD_DIR)
	+$(MAKE) -f apps/test/test-app.mk BUILD_DIR=$(BUILD_DIR) NBT_SDK_DIR=$(NBT_SDK_DIR) check

# The self test's applications (docs/self-test.md), bundled with each release:
# a native program, a guest and a module (apps/selftest/selftest.mk);
# selftest-host builds the module's code for Linux (desktop runs).
selftest-apps: | $(BUILD_DIR)
	+$(MAKE) -f apps/selftest/selftest.mk BUILD_DIR=$(BUILD_DIR) NBT_SDK_DIR=$(NBT_SDK_DIR) check

selftest-host: | $(BUILD_DIR)
	+$(MAKE) -f apps/selftest/selftest.mk BUILD_DIR=$(BUILD_DIR) NBT_SDK_DIR=$(NBT_SDK_DIR) host

# Their screens in the QNX 6.5 VM (QNX_ENV, QNX_SCREEN_LIBDIR for nbt-runner).
selftest-vm-test: | $(BUILD_DIR)
	+$(MAKE) -f apps/selftest/selftest.mk BUILD_DIR=$(BUILD_DIR) NBT_SDK_DIR=$(NBT_SDK_DIR) \
		QNX_ENV="$(QNX_ENV)" QNX_SCREEN_LIBDIR="$(QNX_SCREEN_LIBDIR)" vm-test

# After the SDK's libraries: on the NBT both have the display's objects, and two builds of them at
# once left half an object in the library.
qnx-runner: | $(BUILD_DIR) $(filter $(SDK_LIB)/%,$(QNX_LIBS))
	test -n "$(QNX_ENV)" -a -n "$(QNX_SCREEN_LIBDIR)"
	$(MAKE) -C "$(NBT_SDK_DIR)" BUILD_DIR=$(BUILD_DIR)/sdk QNX_ENV="$(QNX_ENV)" QNX_CPU=$(QNX_CPU) \
		QNX_SCREEN_LIBDIR="$(QNX_SCREEN_LIBDIR)" nbt-runner runner-check
	mkdir -p $(QNX_UNSTRIPPED)
	cp $(BUILD_DIR)/sdk/nbt-runner $(QNX_UNSTRIPPED)/nbt-runner
	$(QNX_STRIP) -o $(BUILD_DIR)/nbt-runner $(BUILD_DIR)/sdk/nbt-runner

# (test-apps after qnx-runner: both build in $(BUILD_DIR)/sdk.)
# The renderer's partial redraws as the car runs them (NEON LVGL), in the QNX
# 6.5 VM (the SDK's tools/qnx65-vm), which refuses misaligned accesses as the
# head unit does.
# (The volume bar it draws holds a Screen window: the VM's libscreen is a stub.)
$(BUILD_DIR)/redraw-test-qnx: $(OBJ_DIR)/qnx/tests/test_redraw.o $(QNX_LIBS) $(GUI_LVGL_QNX_LIBS)
	test -n "$(QNX_SCREEN_LIBDIR)"
	$(QCC) $(QNX_VARIANT) $(QNX_LDFLAGS) -lang-c++ $^ -L$(QNX_SCREEN_LIBDIR) -lscreen -lm -o $@

# Each digest the desktop prints, the car's build must print too: the same pixels.
# Also an application host's start as the car runs it (spawn(): the start pipe
# reaches the host, tests/spawn_started_probe.cpp), with the car's pipe server.
vm-test: $(BUILD_DIR)/redraw-test-qnx $(BUILD_DIR)/redraw-test $(BUILD_DIR)/spawn-started-probe-qnx
	$(BUILD_DIR)/redraw-test --digests >$(BUILD_DIR)/redraw-digests.txt
	set --; while read -r line; do set -- "$$@" -x "$$line"; done <$(BUILD_DIR)/redraw-digests.txt; \
	QEMU_RUN_SECS=600 $(NBT_SDK_DIR)/tools/qnx65-vm/run.sh -c "redraw-test-qnx --digests" \
		-c "redraw-test-qnx" -c "pipe &" -c "waitfor /dev/pipe 4" \
		-c "spawn-started-probe-qnx /proc/boot/spawn-started-probe-qnx" \
		"$$@" -x 'redraw-test: OK' -x 'spawn started: OK' $< $(BUILD_DIR)/spawn-started-probe-qnx \
		$(QNX_TARGET)/$(QNX_CPU)/sbin/pipe

$(BUILD_DIR)/spawn-started-probe-qnx: $(OBJ_DIR)/qnx/tests/spawn_started_probe.o $(QNX_LIBS)
	$(QCC) $(QNX_VARIANT) -lang-c++ $^ -lsocket -o $@

# Exercise target ownership semantics: /dev/shmem differs from a host filesystem.
$(BUILD_DIR)/usb-ownership-probe-qnx: $(OBJ_DIR)/qnx/tests/usb_ownership_probe.o $(QNX_LIBS)
	$(QCC) $(QNX_VARIANT) -lang-c++ $^ -o $@

$(BUILD_DIR)/phone-usb-lifecycle-probe-qnx: $(OBJ_DIR)/qnx/tests/phone_usb_lifecycle_probe.o $(QNX_LIBS)
	$(QCC) $(QNX_VARIANT) -lang-c++ $^ $(QNX_TARGET)/$(QNX_CPU)/lib/libusbdi.a -lsocket -o $@

.PHONY: vm-usb-test
vm-usb-test: $(BUILD_DIR)/usb-ownership-probe-qnx $(BUILD_DIR)/phone-usb-lifecycle-probe-qnx
	QEMU_RUN_SECS=45 $(NBT_SDK_DIR)/tools/qnx65-vm/run.sh \
		-c "pipe &" -c "waitfor /dev/pipe 4" \
		-c "usb-ownership-probe-qnx" -c "usb-ownership-probe-qnx" \
		-c "phone-usb-lifecycle-probe-qnx" -x 'Manager USB lifecycle: PASS' \
		-x 'USB ownership: PASS' $^ $(QNX_TARGET)/$(QNX_CPU)/sbin/pipe

# The installed manager's worker, started as --open starts it, asked as the GUI asks it.
$(BUILD_DIR)/vm-manager-probe-qnx: $(OBJ_DIR)/qnx/tests/vm_manager_probe.o $(QNX_LIBS)
	$(QCC) $(QNX_VARIANT) $(QNX_LDFLAGS) -lang-c++ $^ -lcrypto -lz -lsocket -o $@

# The ARM VM's block drivers start only with it (tests/vm_manager_cache_nop.c).
$(BUILD_DIR)/vm-cache-nop.so: tests/vm_manager_cache_nop.c | $(BUILD_DIR)
	$(QCC) $(QNX_C_VARIANT) -O2 -Wc,-Wall -Wc,-Werror -fPIC -shared -Wl,-soname,vm-cache-nop.so -o $@ $<

# NBT Manager in the QNX 6.5 VM, QNX_CPU's (both units): a signed release
# installed as the installer installs it, started headless (--door), its
# worker asked over its channel, stopped (tests/vm_manager_test.sh).
.PHONY: vm-manager-test
vm-manager-test: qnx qnx-plugin qnx-capture qnx-runner $(BUILD_DIR)/vm-manager-probe-qnx $(if $(filter x86,$(QNX_CPU)),,$(BUILD_DIR)/vm-cache-nop.so)
	BUILD_DIR=$(BUILD_DIR) QNX_CPU=$(QNX_CPU) QNX_TARGET=$(QNX_TARGET) sh tests/vm_manager_test.sh

# (The test applications are built for Evo only: the applications' toolchain is ARM's.)
qnx-check: qnx qnx-plugin qnx-capture qnx-runner $(BUILD_DIR)/usb-ownership-probe-qnx $(BUILD_DIR)/phone-usb-lifecycle-probe-qnx
ifneq ($(QNX_CPU),x86)
	+$(MAKE) test-apps
	+$(MAKE) selftest-apps
endif
	QNX_CPU=$(QNX_CPU) QNX_READELF="$(QNX_READELF)" QNX_NM="$(QNX_NM)" QNX_SIZE="$(QNX_SIZE)" python3 tools/check_qnx_artifacts.py

# The text database the manager writes once App shortcut names are applied
# (nbt/model/plugin_texts.hpp), for the tests: with none assigned it is the
# release's file, byte for byte (tests/test_plugin_resources.py).
$(BUILD_DIR)/plugin-texts: $(OBJ_DIR)/host/tools/plugin_texts.o $(OBJ_DIR)/host/src/model/plugin_texts.o $(OBJ_DIR)/host/src/model/plugin_texts_name.o
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ -lz

# The original NBT's manifest and menu XML are Evo's, rewritten (make_resources.py --original-nbt).
plugin-resources: | $(BUILD_DIR)
	mkdir -p $(BUILD_DIR)/NbtManager
	cp plugin/NbtManager.manifest plugin/NbtManager.xml $(BUILD_DIR)/NbtManager/
	python3 plugin/make_resources.py $(PLUGIN_RESOURCE_FLAGS) $(BUILD_DIR)/NbtManager

# The PluginApp library (plugin/README.md): its own sources and the parts of src/ it shares with
# the manager, in link order, against the unit's framework libraries (RHMI_LIBDIR).
PLUGIN_SOURCES = plugin/plugin.cpp plugin/launcher_spawn.cpp plugin/plugin_spawn.cpp plugin/plugin_life.cpp plugin/phone_runtime.cpp plugin/phone_car_values.cpp plugin/phone_display.cpp plugin/focus_events.cpp plugin/hmi_threads.cpp plugin/car_language.cpp plugin/car_data.cpp plugin/shortcut.cpp plugin/entry_guard.cpp plugin/hmi_key.cpp plugin/app_hold_poll.cpp plugin/app_return_poll.cpp plugin/focus_loss_poll.cpp plugin/hold_popup_poll.cpp
PLUGIN_SHARED_CXX = src/storage/unit_storage.cpp src/storage/start_guard.cpp src/gui/phone_wake.cpp src/gui/phone_layer.cpp src/gui/shortcut_record.cpp src/gui/car_language.cpp src/gui/car_data_relay.cpp src/sdk/bridge_hold.cpp src/model/cds_policy.cpp src/model/net_policy.cpp src/gui/hmi_hold.cpp src/gui/hmi_focus.cpp src/gui/app_hold.cpp src/gui/app_return.cpp src/gui/focus_loss.cpp src/gui/focus_sender.cpp src/log/log.cpp src/platform/unit.cpp
PLUGIN_SHARED_C = src/capture/control.c src/capture/diag.c
PLUGIN_CXXFLAGS = -D_QNX_SOURCE -O2 -Wc,-std=c++11 -Wc,-fno-exceptions -Wc,-fno-rtti -Wc,-Wall -Wc,-Wextra -Wc,-Werror -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -Iinclude
PLUGIN_CFLAGS = -O2 -D_QNX_SOURCE -Wc,-std=c99 -Wc,-Wall -Wc,-Wextra -Wc,-Werror -fPIC -fvisibility=hidden -Iinclude
PLUGIN_OBJ_DIR = $(BUILD_DIR)/plugin-obj
PLUGIN_OWN_FLAGS = -D_QNX_SOURCE -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -fno-exceptions -fno-rtti -Iinclude

qnx-plugin: plugin-resources
	test -f "$(RHMI_LIBDIR)/libAppFramework.A.so"
	test -f "$(RHMI_LIBDIR)/libCoreFramework.A.so"
	mkdir -p $(PLUGIN_OBJ_DIR)/own $(QNX_UNSTRIPPED)
	for src in $(PLUGIN_SHARED_CXX); do $(QCC) $(QNX_PLUGIN_VARIANT) $(PLUGIN_CXXFLAGS) -c $$src -o $(PLUGIN_OBJ_DIR)/$$(basename $$src .cpp).o || exit 1; done
	# Its own sources as objects in own/ (qcc would leave temporary ones beside the sources,
	# where two builds at once collide), with the flags they always had.
	for src in $(PLUGIN_SOURCES); do $(QCC) $(QNX_PLUGIN_VARIANT) $(PLUGIN_OWN_FLAGS) -c $$src -o $(PLUGIN_OBJ_DIR)/own/$$(basename $$src .cpp).o || exit 1; done
	for src in $(PLUGIN_SHARED_C); do $(QCC) $(QNX_C_VARIANT) $(PLUGIN_CFLAGS) -c $$src -o $(PLUGIN_OBJ_DIR)/$$(basename $$src .c).o || exit 1; done
	$(QCC) $(QNX_PLUGIN_VARIANT) $(PLUGIN_OWN_FLAGS) -shared -Wl,-soname,libNbtManager.so -o $(QNX_UNSTRIPPED)/libNbtManager.so $(foreach src,$(PLUGIN_SOURCES),$(PLUGIN_OBJ_DIR)/own/$(basename $(notdir $(src))).o) $(foreach src,$(PLUGIN_SHARED_CXX) $(PLUGIN_SHARED_C),$(PLUGIN_OBJ_DIR)/$(basename $(notdir $(src))).o) $(RHMI_LIBDIR)/libAppFramework.A.so $(RHMI_LIBDIR)/libCoreFramework.A.so -Wl,--allow-shlib-undefined -Wl,-z,defs -Wl,--exclude-libs,ALL $(QNX_LDFLAGS) -lang-c++
	$(QNX_STRIP) -o $(BUILD_DIR)/NbtManager/libNbtManager.so $(QNX_UNSTRIPPED)/libNbtManager.so

# The EntryNav2 (Linux): its programs, with the NBT toolchain's Linux target.
include linux.mk

DEPS = $(shell find $(OBJ_DIR) -name '*.d' 2>/dev/null)
-include $(DEPS)

# The stamps, now that every flag is set. The QNX ones name the SDP the
# environment points at (QNX_HOST, QNX_TARGET); a run without it leaves them.
$(call nbt_stamp,$(call stamp,host),$(CPPFLAGS) $(CXXFLAGS) $(NBT_CXXFLAGS) | $(CFLAGS) $(NBT_CFLAGS),$(CC) $(CXX))
$(call nbt_stamp,$(call stamp,lvgl),$(LVGL_CPPFLAGS) $(LVGL_CFLAGS),$(CC))
# (Flags with commas go through a variable: $(call) splits its text at them.)
$(call nbt_stamp,$(call stamp,qnx),$(if $(QNX_HOST),$(QNX_HOST) $(QNX_TARGET) $(QCC) $(QNX_CXXFLAGS) | $(QNX_C_COMPILE)))
$(call nbt_stamp,$(call stamp,lvgl-qnx),$(if $(QNX_HOST),$(QNX_HOST) $(QNX_TARGET) $(QNX_LVGL_COMPILE)))

clean:
	rm -rf $(BUILD_DIR) obj
