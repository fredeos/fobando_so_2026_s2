# =============================================================================
# Makefile tools and build mode
# =============================================================================
CC := gcc
MPICC ?= mpicc
MPIRUN ?= mpirun
MODE ?= debug

ESP_IDF := idf.py

# =============================================================================
# Compiler flags
# =============================================================================
CFLAGS := -Wall -Wextra -Wpedantic \
          -std=c17 \
          -D_POSIX_C_SOURCE=200809L \
          -MMD -MP \
          -Iinclude \
          -Ithird_party

ifeq ($(MODE),release)
    CFLAGS += -O2
else
    CFLAGS += -O0 -g3
endif

# =============================================================================
# Linker
# =============================================================================
LDLIBS := -pthread -lm -lcrypto

# =============================================================================
# Makefile variables
# =============================================================================
PORT ?= /dev/ttyUSB0

IDF_ACTIVATE ?= $(HOME)/esp/esp-idf/export.sh

PICO_SDK_PATH ?= $(HOME)/pico-sdk
export PICO_SDK_PATH

# =============================================================================
# Directories
# =============================================================================
SRC_DIR := src
OUT_DIR := output
BUILD_DIR := build
INCLUDE_DIR := include

COMMON_SRC := $(SRC_DIR)/common
3PARTY_SRC := third_party

CLIENT_SRC := $(SRC_DIR)/client
CLIENT_OUT := $(OUT_DIR)/client
CLIENT_BUILD := $(BUILD_DIR)/client

SERVER_SRC := $(SRC_DIR)/server
SERVER_OUT := $(OUT_DIR)/server
SERVER_BUILD := $(BUILD_DIR)/server

ESP_SRC := $(SRC_DIR)/firmware/esp32
ESP_BUILD := $(BUILD_DIR)/esp32

# =============================================================================
# Sources, objects and dependencies
# =============================================================================
# << Server sources, objects and dependencies >>

# Compilar únicamente fuente y módulos comunes
SERVER_SRC_DIRS := $(wildcard \
    $(SERVER_SRC) \
    $(COMMON_SRC) \
	$(SRC_DIR)/distributed \
	$(SRC_DIR)/image-filters \
	$(SRC_DIR)/serial \
	$(3PARTY_SRC))

SERVER_SOURCES := $(foreach dir,$(SERVER_SRC_DIRS),\
    $(shell find $(dir) -type f -name '*.c'))
SERVER_SOURCES := $(filter-out $(SRC_DIR)/distributed/main.c,$(SERVER_SOURCES))

SERVER_OBJS := $(patsubst \
    $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(filter $(SRC_DIR)/%.c,$(SERVER_SOURCES))) \
    $(patsubst \
    $(3PARTY_SRC)/%.c,$(BUILD_DIR)/$(3PARTY_SRC)/%.o,$(filter $(3PARTY_SRC)/%.c,$(SERVER_SOURCES)))

SERVER_DEPS := $(sort \
    $(SERVER_OBJS:.o=.d))

# << Client sources, objects and dependencies >>

# Compilar únicamente fuente y módulos comunes
CLIENT_SRC_DIRS := $(wildcard \
    $(CLIENT_SRC) \
    $(COMMON_SRC) \
	$(SRC_DIR)/image-filters \
	$(SRC_DIR)/serial \
	$(3PARTY_SRC))

CLIENT_SOURCES := $(foreach dir,$(CLIENT_SRC_DIRS),\
    $(shell find $(dir) -type f -name '*.c'))

CLIENT_OBJS := $(patsubst \
    $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(filter $(SRC_DIR)/%.c,$(CLIENT_SOURCES))) \
    $(patsubst \
    $(3PARTY_SRC)/%.c,$(BUILD_DIR)/$(3PARTY_SRC)/%.o,$(filter $(3PARTY_SRC)/%.c,$(CLIENT_SOURCES)))

CLIENT_DEPS := $(sort \
    $(CLIENT_OBJS:.o=.d))


# =============================================================================
# Generic rules
# =============================================================================
.PHONY: clean dirs

dirs:
	@mkdir -p $(BUILD_DIR) $(OUT_DIR)

clean:
	rm -rf $(BUILD_DIR) $(OUT_DIR)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/$(3PARTY_SRC)/%.o: $(3PARTY_SRC)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# Server entry points and MPI modules need OpenMPI's compiler/include paths.
$(filter $(BUILD_DIR)/server/%.o $(BUILD_DIR)/distributed/%.o,$(SERVER_OBJS)): CC := $(MPICC)

$(BUILD_DIR)/distributed/%.o: $(SRC_DIR)/distributed/%.c
	@mkdir -p $(dir $@)
	$(MPICC) $(CFLAGS) -c $< -o $@

# =============================================================================
# Makefile server rules and variables
# =============================================================================
.PHONY: server-build server-debug server-release

server-build: $(SERVER_OBJS)
	$(MAKE) dirs
	@mkdir -p $(dir ${SERVER_OUT}) $(dir ${SERVER_BUILD})
	$(MPICC) $(CFLAGS) $^ -o $(SERVER_OUT) $(LDLIBS) -lpng -ljpeg

server-debug:
	$(MAKE) MODE=debug server-build

server-release:
	$(MAKE) MODE=release server-build

# =============================================================================
# Makefile client rules and variables
# =============================================================================
.PHONY: client-build client-debug client-release

client-build: $(CLIENT_OBJS) $(BUILD_DIR)/server/image_codec.o screen-library
	$(MAKE) dirs
	@mkdir -p $(dir ${CLIENT_OUT}) $(dir ${CLIENT_BUILD})
	$(CC) $(CFLAGS) $(CLIENT_OBJS) $(BUILD_DIR)/server/image_codec.o $(SCREEN_LIB_OUT) -o $(CLIENT_OUT) $(LDLIBS) -lpng -ljpeg

client-debug:
	$(MAKE) MODE=debug client-build

client-release:
	$(MAKE) MODE=release client-build

# =============================================================================
# Makefile dependency tracking
# =============================================================================
-include $(SERVER_DEPS) $(CLIENT_DEPS)

# =============================================================================
# Makefile ESP32 rules and variables
# =============================================================================
.PHONY: esp-config esp-build esp-flash

esp-config: dirs
	@mkdir -p $(dir ${ESP_BUILD})
	@echo "Setting up ESP device..."
	bash -c 'source "$(IDF_ACTIVATE)" && $(ESP_IDF) -C $(ESP_SRC) -B $(ESP_BUILD) set-target esp32'
	@echo ""

esp-build:
	@mkdir -p $(dir ${ESP_BUILD})
	@echo "Building ESP32 project files..."
	bash -c 'source "$(IDF_ACTIVATE)" && $(ESP_IDF) -C $(ESP_SRC) -B $(ESP_BUILD) build'
	@echo "[DONE]"
	@echo ""

esp-flash:
	@echo "Flashing ESP32..."
	bash -c 'source "$(IDF_ACTIVATE)" && $(ESP_IDF) -C $(ESP_SRC) -B $(ESP_BUILD) -p $(PORT) flash'
	@echo "[DONE]"
	@echo ""

# ==================================
# Encrypted TCP entry points in the existing client/server programs
# ==================================
TCP_PORT ?= 5000
TCP_HOST ?= 127.0.0.1
IMAGE ?= images/images.jpeg
TCP_CLIENT_BIN := $(CLIENT_OUT)
TCP_SERVER_BIN := $(SERVER_OUT)

# Pass paths as environment values, preserving spaces and shell metacharacters.
export DIPS_TCP_IMAGE = $(IMAGE)
export DIPS_TCP_PORT = $(TCP_PORT)
export DIPS_TCP_HOST = $(TCP_HOST)

.PHONY: tcp-build tcp-server tcp-client tcp-demo

tcp-build: client-build server-build

# Keep the original commands as aliases to the integrated pipeline.
tcp-server: cluster-server
tcp-client: cluster-client
tcp-demo: cluster-demo

# TCP -> parallel resize -> parallel filter -> authenticated PNG response.
MPI_NP ?= 4
FILTER ?= blur
# RESIZE=original preserves dimensions and skips the parallel resize stage.
RESIZE ?= 128x160
BLOCK_ROWS ?= 16
RESULT ?= $(OUT_DIR)/processed.png
CLUSTER_HOSTS ?=

export DIPS_CLUSTER_NP = $(MPI_NP)
export DIPS_CLUSTER_HOSTS = $(CLUSTER_HOSTS)
export DIPS_CLUSTER_FILTER = $(FILTER)
export DIPS_CLUSTER_RESIZE = $(RESIZE)
export DIPS_CLUSTER_ROWS = $(BLOCK_ROWS)
export DIPS_CLUSTER_RESULT = $(RESULT)
export DIPS_CLUSTER_MPIRUN = $(MPIRUN)
export DIPS_CLUSTER_SERVER = $(abspath $(SERVER_OUT))
export DIPS_CLUSTER_CLIENT = $(abspath $(CLIENT_OUT))

.PHONY: cluster-build cluster-demo cluster-server cluster-client distributed-build
cluster-build: client-build server-build

cluster-demo: cluster-build
	@bash scripts/cluster-demo.sh

cluster-server: server-build
	@$(MPIRUN) --oversubscribe -np "$$DIPS_CLUSTER_NP" --map-by slot \
		$${DIPS_CLUSTER_HOSTS:+--host "$$DIPS_CLUSTER_HOSTS"} -x DIPS_AES_KEY \
		"$(abspath $(SERVER_OUT))" "$$DIPS_TCP_PORT"

cluster-client: client-build
	@"$(CLIENT_OUT)" "$$DIPS_TCP_HOST" "$$DIPS_TCP_PORT" "$$DIPS_TCP_IMAGE" \
		--filter "$$DIPS_CLUSTER_FILTER" --resize "$$DIPS_CLUSTER_RESIZE" \
		--block-rows "$$DIPS_CLUSTER_ROWS" --output "$$DIPS_CLUSTER_RESULT"

DISTRIBUTED_OBJS := $(BUILD_DIR)/distributed/main.o $(BUILD_DIR)/distributed/distributed.o \
    $(BUILD_DIR)/distributed/mpi_transport.o $(BUILD_DIR)/image-filters/filters.o \
    $(BUILD_DIR)/common/crypto.o $(BUILD_DIR)/common/image_job.o
-include $(DISTRIBUTED_OBJS:.o=.d)
distributed-build: $(OUT_DIR)/distributed
$(OUT_DIR)/distributed: $(DISTRIBUTED_OBJS)
	@mkdir -p "$(OUT_DIR)"
	$(MPICC) $(CFLAGS) $^ -o "$@" -lcrypto -lm

# Preserve the JSON serializer/parser demonstration from p2.
.PHONY: json-demo
json-demo: client-build
	@"$(CLIENT_OUT)" --json-demo

# =============================================================================
# Imported Linux driver and host libraries (firmware rules above are preserved)
# =============================================================================
KDIR ?= /lib/modules/$(shell uname -r)/build
SCREEN_LIB_OUT := $(OUT_DIR)/libscreen.a
SCREEN_DRIVER_OUT := $(OUT_DIR)/libscreen_driver.a
SCREEN_DRIVER_OBJECTS := $(BUILD_DIR)/driver/screen_driver.o \
    $(BUILD_DIR)/serial/serial.o $(BUILD_DIR)/common/protocol/protocol_misc.o \
    $(BUILD_DIR)/common/protocol/protocol_tx.o $(BUILD_DIR)/common/protocol/protocol_rx.o \
    $(BUILD_DIR)/common/conversion.o $(BUILD_DIR)/common/json/json_parse.o \
    $(BUILD_DIR)/common/json/json_parse_utils.o $(BUILD_DIR)/third_party/coreJSON/core_json.o
SCREEN_PUBLIC_OBJECT := $(BUILD_DIR)/screen/screen.o
-include $(SCREEN_DRIVER_OBJECTS:.o=.d) $(SCREEN_PUBLIC_OBJECT:.o=.d) $(BUILD_DIR)/driver/screen_driver_demo.d

.PHONY: screen-kernel-build screen-kernel-info screen-kernel-ping screen-driver-library screen-library screen-driver-demo
screen-kernel-build:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)/kernel/esp_screen" MO="$(CURDIR)/$(BUILD_DIR)/esp-screen-kernel" modules

screen-kernel-info:
	@mkdir -p "$(OUT_DIR)"
	$(CC) $(CFLAGS) tools/esp_screen_info.c -o "$(OUT_DIR)/esp-screen-info"

screen-kernel-ping:
	@mkdir -p "$(OUT_DIR)"
	$(CC) $(CFLAGS) tools/esp_screen_ping.c -o "$(OUT_DIR)/esp-screen-ping"

screen-driver-library: $(SCREEN_DRIVER_OBJECTS)
	@mkdir -p "$(OUT_DIR)"
	ar rcs $(SCREEN_DRIVER_OUT) $(SCREEN_DRIVER_OBJECTS)

screen-library: $(SCREEN_PUBLIC_OBJECT) screen-driver-library
	ar rcs $(SCREEN_LIB_OUT) $(SCREEN_PUBLIC_OBJECT) $(SCREEN_DRIVER_OBJECTS)

screen-driver-demo: $(BUILD_DIR)/driver/screen_driver_demo.o screen-driver-library
	$(CC) $(CFLAGS) $(BUILD_DIR)/driver/screen_driver_demo.o -L$(OUT_DIR) -lscreen_driver -o $(OUT_DIR)/screen-driver-demo

.PHONY: screen-protocol-test screen-library-test
screen-protocol-test:
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Ikernel/esp_screen -fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/esp_screen_protocol_test.c kernel/esp_screen/protocol.c \
		src/common/protocol/protocol_misc.c src/common/conversion.c \
		-o "$(BUILD_DIR)/tests/esp-screen-protocol-test"
	"$(BUILD_DIR)/tests/esp-screen-protocol-test"

screen-library-test: screen-library
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/screen_library_test.c src/screen/screen.c src/driver/screen_driver.c \
		src/serial/serial.c src/common/protocol/protocol_misc.c \
		src/common/protocol/protocol_tx.c src/common/protocol/protocol_rx.c \
		src/common/conversion.c src/common/json/json_parse.c \
		src/common/json/json_parse_utils.c third_party/coreJSON/core_json.c \
		-Wl,--wrap=open,--wrap=close,--wrap=ioctl -o "$(BUILD_DIR)/tests/screen-library-test"
	"$(BUILD_DIR)/tests/screen-library-test"

# Real firmware serial adapter/FSM/task body connected to the kernel engine.
# Hardware, FreeRTOS scheduling and the ESP-IDF UART internals are simulated.
.PHONY: screen-firmware-link-test
screen-firmware-link-test:
	python3 tests/extract_firmware_protocol_task.py
	$(CC) $(CFLAGS) -Itests/stubs -I$(ESP_SRC)/main/serial -I$(ESP_SRC)/main/adapters -Ikernel/esp_screen -Ibuild/tests \
		-fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/esp_screen_firmware_link_test.c $(ESP_SRC)/main/serial/serial.c \
		$(ESP_SRC)/main/adapters/screen_receiver.c $(ESP_SRC)/main/adapters/screen_transfer.c \
		$(ESP_SRC)/main/adapters/screen_lcd.c $(ESP_SRC)/main/adapters/screen_buttons.c \
		kernel/esp_screen/protocol.c src/common/protocol/protocol_tx.c \
		src/common/protocol/protocol_rx.c src/common/protocol/protocol_misc.c \
		src/common/conversion.c src/driver/screen_driver.c src/screen/screen.c \
		src/common/json/json_parse.c src/common/json/json_parse_utils.c third_party/coreJSON/core_json.c \
		-Wl,--wrap=open,--wrap=close,--wrap=ioctl -o "$(BUILD_DIR)/tests/esp-screen-firmware-link-test"
	@for fragment in 1 2 7 32 64 256; do \
		for idle in 0 100 2000; do \
			"$(BUILD_DIR)/tests/esp-screen-firmware-link-test" $$fragment $$idle || exit $$?; \
		done; \
	done

.PHONY: screen-hardware-test-build
screen-hardware-test-build: screen-library
	$(CC) $(CFLAGS) tools/esp_screen_hardware_test.c $(SCREEN_LIB_OUT) \
		-o "$(OUT_DIR)/esp-screen-hardware-test"

.PHONY: screen-receiver-test
screen-receiver-test: screen-driver-library
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Werror -I$(ESP_SRC)/main/adapters \
		-fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/screen_receiver_test.c $(ESP_SRC)/main/adapters/screen_receiver.c \
		$(SCREEN_DRIVER_OUT) -Wl,--wrap=open,--wrap=close,--wrap=ioctl \
		-o "$(BUILD_DIR)/tests/screen-receiver-test"
	"$(BUILD_DIR)/tests/screen-receiver-test"

.PHONY: screen-panel-test
screen-panel-test:
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Werror -Itests/stubs -I$(ESP_SRC)/main \
		-fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/st7735s_draw_test.c $(ESP_SRC)/main/controllers/st7735s.c \
		-o "$(BUILD_DIR)/tests/st7735s-draw-test"
	"$(BUILD_DIR)/tests/st7735s-draw-test"

.PHONY: screen-transfer-test
screen-transfer-test: screen-driver-library
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Werror -I$(ESP_SRC)/main/adapters \
		-fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/screen_transfer_test.c $(ESP_SRC)/main/adapters/screen_receiver.c \
		$(ESP_SRC)/main/adapters/screen_transfer.c $(SCREEN_DRIVER_OUT) \
		-o "$(BUILD_DIR)/tests/screen-transfer-test"
	"$(BUILD_DIR)/tests/screen-transfer-test"

.PHONY: screen-lcd-test screen-lcd-demo
screen-lcd-test: screen-driver-library
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Werror -Itests/stubs -I$(ESP_SRC)/main \
		-fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/screen_lcd_test.c $(ESP_SRC)/main/adapters/screen_lcd.c \
		$(ESP_SRC)/main/controllers/hd44780u.c $(SCREEN_DRIVER_OUT) -o "$(BUILD_DIR)/tests/screen-lcd-test"
	"$(BUILD_DIR)/tests/screen-lcd-test"

screen-lcd-demo: screen-library
	$(CC) $(CFLAGS) tools/screen_lcd_demo.c $(SCREEN_LIB_OUT) -o "$(OUT_DIR)/screen-lcd-demo"

.PHONY: screen-buttons-test screen-buttons-demo
screen-buttons-test: screen-driver-library
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Werror -I$(ESP_SRC)/main/adapters \
		-fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/screen_buttons_test.c $(ESP_SRC)/main/adapters/screen_buttons.c \
		$(SCREEN_DRIVER_OUT) -o "$(BUILD_DIR)/tests/screen-buttons-test"
	"$(BUILD_DIR)/tests/screen-buttons-test"

screen-buttons-demo: screen-library
	$(CC) $(CFLAGS) tools/screen_buttons_demo.c $(SCREEN_LIB_OUT) -o "$(OUT_DIR)/screen-buttons-demo"

.PHONY: client-menu-test client-screen-test-build
client-menu-test:
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/client_menu_test.c src/client/image_menu.c src/client/image_catalog.c \
		-o "$(BUILD_DIR)/tests/client-menu-test"
	"$(BUILD_DIR)/tests/client-menu-test"

client-screen-test-build:
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/client_screen_integration_test.c src/client/screen_client.c \
		src/client/image_transform.c \
		src/client/image_menu.c src/client/image_catalog.c src/client/tcp_client.c \
		src/server/image_codec.c src/common/tcp.c src/common/crypto.c src/common/image_job.c \
		src/image-filters/filters.c src/common/json/json_parse.c src/common/json/json_parse_utils.c \
		third_party/coreJSON/core_json.c -o "$(BUILD_DIR)/tests/client-screen-integration-test" \
		-lpng -ljpeg -lcrypto -lm

.PHONY: client-screen-test
client-screen-test: client-screen-test-build client-build server-build
	python3 tests/run_client_screen_integration.py

.PHONY: json-string-test
json-string-test:
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/json_string_test.c src/common/json/json_parse_utils.c \
		-o "$(BUILD_DIR)/tests/json-string-test"
	"$(BUILD_DIR)/tests/json-string-test"

.PHONY: client-image-transform-test
client-image-transform-test:
	@mkdir -p "$(BUILD_DIR)/tests"
	$(CC) $(CFLAGS) -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
		tests/client_image_transform_test.c src/client/image_transform.c \
		-o "$(BUILD_DIR)/tests/client-image-transform-test"
	"$(BUILD_DIR)/tests/client-image-transform-test"
