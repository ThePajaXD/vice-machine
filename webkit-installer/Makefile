# Vice Machine WebKit Installer (VMCH00001) — Native PS5 ELF + PC Setup Host.
# Author: @ThePajaXD (MIT License)

PYTHON := python3
LOADER ?= build/upstream/ps5-webkit-remote-loader
INSTALLER_COMMON := $(LOADER)/installer/common
ifneq ($(wildcard $(INSTALLER_COMMON)/common.mk),)
include $(INSTALLER_COMMON)/common.mk
else
INSTALLER_COMMON_SRCS := $(addprefix $(INSTALLER_COMMON)/, \
    app_installer.c ps5_launcher.c log.c notification.c inflate.c \
    webkit_cleaner.c simulate_corrupt.c)
INSTALLER_COMMON_HEADERS := $(wildcard $(INSTALLER_COMMON)/*.h)
endif

SDK ?= $(or $(PS5_PAYLOAD_SDK),/opt/ps5-payload-sdk)
CC := "$(SDK)/bin/prospero-clang"
STRIP := "$(SDK)/bin/prospero-strip"
TARGET := $(SDK)/target
LOCAL_MHD_LIB := $(wildcard third_party/libmicrohttpd/lib/libmicrohttpd.a)
LOCAL_MHD_INC := $(if $(wildcard third_party/libmicrohttpd/include/microhttpd.h),-Ithird_party/libmicrohttpd/include,)
CFLAGS := -Os -Wall -ffunction-sections -fdata-sections -Iinclude -I$(INSTALLER_COMMON) $(LOCAL_MHD_INC) "-I$(TARGET)/include"
LDFLAGS := -Wl,--gc-sections
LIBS := $(if $(LOCAL_MHD_LIB),$(LOCAL_MHD_LIB),"$(TARGET)/lib/libmicrohttpd.a") "-L$(TARGET)/lib" -lpthread \
        -lSceNet -lSceNetCtl -lSceSsl -lSceHttp2 -lSceUserService -lSceSystemService -lSceAppInstUtil
SRCS := src/main.c src/http_server.c src/payload_fetcher.c $(INSTALLER_COMMON_SRCS)
ELF := installer.elf

export BUILD_TYPE ?= stable

ifndef BUILD_VERSION
BUILD_VERSION := $(shell $(PYTHON) tools/gen_version.py --print)
endif
export BUILD_VERSION

ifndef BUILD_TITLE
BUILD_TITLE := $(shell $(PYTHON) tools/gen_version.py --title)
endif

ELFLDR_TAG ?= v0.28.1-8e1af35
ELFLDR_VIRTUAL := shared/elfldr-ps5-$(ELFLDR_TAG).elf
RUNNER_ELF := build/vice_runner.elf
RUNNER_VIRTUAL := vice-runner-$(BUILD_VERSION).elf
HOST_PAYLOAD ?= $(ELF)
HOST_PAYLOAD_VIRTUAL ?= $(if $(filter-out installer.elf,$(notdir $(HOST_PAYLOAD))),$(notdir $(HOST_PAYLOAD)),ViceMachine_WebKit_v$(BUILD_VERSION).elf)

STAGE := frontend/dist
REGISTRY := include/file_registry.h include/file_registry.c
ICONS := assets/icon0.png assets/brand-icon.png assets/icon.ico
INSTALLER_LOGO := frontend/installer/logo.svg

SIMULATE ?= 0
ifneq ($(SIMULATE),0)
CFLAGS += -DINSTALLER_SIMULATE_CACHE_CORRUPTION=$(SIMULATE)
endif

all: $(ELF)

version:
	$(PYTHON) tools/gen_version.py

print-version:
	@echo $(BUILD_VERSION)

deps:
	./tools/download_deps.sh

icons: $(ICONS) $(INSTALLER_LOGO)

assets/icon0.png assets/brand-icon.png assets/icon.ico: assets/icon.svg tools/gen_icons.py
	$(PYTHON) tools/gen_icons.py

$(INSTALLER_LOGO): assets/icon.svg
	@mkdir -p $(dir $@)
	cp $< $@

$(RUNNER_ELF): version deps src/vice_runner.c include/vicemachine.h include/vmch_proc.h include/vmch_xml_patch.h
	@mkdir -p $(dir $@)
	$(CC) -Os -Wall -ffunction-sections -fdata-sections -Iinclude -I$(INSTALLER_COMMON) "-I$(TARGET)/include" $(LDFLAGS) -o $@ src/vice_runner.c "-L$(TARGET)/lib" -lSceSystemService -lSceUserService
	$(STRIP) $@
	$(PYTHON) tools/verify_ps5_elf.py $@

page: deps $(RUNNER_ELF)
	@mkdir -p build/autoloader
	$(PYTHON) tools/build_modular_page.py \
	    --output-dir build/autoloader \
	    --loader-dir $(LOADER) \
	    --title "$(BUILD_TITLE)" \
	    --version $(BUILD_VERSION) \
	    --elfldr-name $(notdir $(ELFLDR_VIRTUAL)) \
	    --elfldr-bin build/deps/elfldr.elf \
	    --payload-name $(RUNNER_VIRTUAL) \
	    --payload-bin $(RUNNER_ELF)

registry: version page icons $(INSTALLER_LOGO)
	rm -rf $(STAGE)
	@mkdir -p $(STAGE)/app/$(BUILD_VERSION) $(STAGE)/bootstrap
	cp -R frontend/installer/. $(STAGE)/
	cp assets/brand-icon.png $(STAGE)/brand-icon.png
	cp frontend/pointer/index.html $(STAGE)/app/index.html
	cp -R build/autoloader/. $(STAGE)/app/$(BUILD_VERSION)/
	cp ../profiles/config.json $(STAGE)/bootstrap/config.json
	cp ../profiles/defaults/payload_sources.json $(STAGE)/bootstrap/payload_sources.json
	cp ../profiles/defaults/ps5-fg-game-graphics.txt $(STAGE)/bootstrap/ps5-fg-game-graphics.txt
	cp ../profiles/defaults/qssr-settings.txt $(STAGE)/bootstrap/qssr-settings.txt
	cp ../profiles/*.txt $(STAGE)/bootstrap/
	@echo "$(BUILD_VERSION)" > $(STAGE)/VERSION
	$(PYTHON) tools/gen_file_registry.py $(STAGE) $(word 1,$(REGISTRY)) $(word 2,$(REGISTRY))

$(ELF): registry icons $(SRCS) $(wildcard include/*.h) $(INSTALLER_COMMON_HEADERS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SRCS) include/file_registry.c $(LIBS)
	$(STRIP) $@

host: $(HOST_PAYLOAD) deps assets/icon.ico
	@mkdir -p build/host
	$(PYTHON) tools/build_modular_page.py \
	    --output-dir build/host \
	    --loader-dir $(LOADER) \
	    --title "$(BUILD_TITLE)" \
	    --version $(BUILD_VERSION) \
	    --elfldr-name $(notdir $(ELFLDR_VIRTUAL)) \
	    --elfldr-bin build/deps/elfldr.elf \
	    --payload-name $(HOST_PAYLOAD_VIRTUAL) \
	    --payload-bin $(HOST_PAYLOAD) \
	    --ui-dir frontend/host
	$(PYTHON) $(LOADER)/tools/build_host.py \
	    --dir build/host \
	    --version $(BUILD_VERSION) --name "VICE MACHINE" --output vice-machine-webkit-host.py

test:
	$(PYTHON) tools/test_build.py
	$(PYTHON) -m py_compile tools/gen_version.py tools/gen_icons.py tools/build_modular_page.py tools/gen_file_registry.py tools/verify_ps5_elf.py

clean:
	rm -rf $(STAGE) build/autoloader build/host
	rm -f $(ELF) $(RUNNER_ELF) $(REGISTRY) include/vicemachine_version.h assets/param.json assets/icon0.png assets/brand-icon.png assets/icon.ico vice-machine-webkit-host.py

.PHONY: all version print-version deps icons page registry host test clean
