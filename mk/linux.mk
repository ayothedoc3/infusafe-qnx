# Linux host build. The QNX sources are not compiled here; port/linux
# supplies the Neutrino calls they share with the daemons.

CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -Werror -D_GNU_SOURCE -Iinclude -Iport/linux/include -pthread
LDFLAGS ?= -pthread -lm

BUILD := build

LIB_SRCS := \
	src/lib/dose.c \
	src/lib/alarm.c \
	src/lib/sha256.c \
	src/lib/hashlog.c \
	src/lib/plant.c \
	src/lib/supervisor.c \
	src/lib/prio.c

.PHONY: all test suite evidence clean dirs

BINS := $(BUILD)/pumpd $(BUILD)/dersd $(BUILD)/safetyd $(BUILD)/alarmd \
	$(BUILD)/faultctl $(BUILD)/logverify $(BUILD)/hog $(BUILD)/pumpctl \
	$(BUILD)/watchdog

all: dirs $(BUILD)/test_dose $(BUILD)/test_alarm $(BUILD)/test_hashchain \
	$(BUILD)/test_supervisor $(BUILD)/test_ipc $(BINS)

dirs:
	@mkdir -p $(BUILD)

$(BUILD)/libinfusafe.a: $(LIB_SRCS) | dirs
	$(CC) $(CFLAGS) -c src/lib/dose.c -o $(BUILD)/dose.o
	$(CC) $(CFLAGS) -c src/lib/alarm.c -o $(BUILD)/alarm.o
	$(CC) $(CFLAGS) -c src/lib/sha256.c -o $(BUILD)/sha256.o
	$(CC) $(CFLAGS) -c src/lib/hashlog.c -o $(BUILD)/hashlog.o
	$(CC) $(CFLAGS) -c src/lib/plant.c -o $(BUILD)/plant.o
	$(CC) $(CFLAGS) -c src/lib/supervisor.c -o $(BUILD)/supervisor.o
	$(CC) $(CFLAGS) -c src/lib/prio.c -o $(BUILD)/prio.o
	ar rcs $@ $(BUILD)/dose.o $(BUILD)/alarm.o $(BUILD)/sha256.o $(BUILD)/hashlog.o \
		$(BUILD)/plant.o $(BUILD)/supervisor.o $(BUILD)/prio.o

$(BUILD)/unit.o: tests/unit.c tests/unit.h | dirs
	$(CC) $(CFLAGS) -Itests -c tests/unit.c -o $@

$(BUILD)/test_dose: tests/test_dose.c $(BUILD)/unit.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -Itests -o $@ tests/test_dose.c $(BUILD)/unit.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/test_alarm: tests/test_alarm.c $(BUILD)/unit.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -Itests -o $@ tests/test_alarm.c $(BUILD)/unit.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/test_hashchain: tests/test_hashchain.c $(BUILD)/unit.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -Itests -o $@ tests/test_hashchain.c $(BUILD)/unit.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/test_supervisor: tests/test_supervisor.c $(BUILD)/unit.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -Itests -o $@ tests/test_supervisor.c $(BUILD)/unit.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/shim.o: port/linux/src/shim.c | dirs
	$(CC) $(CFLAGS) -c port/linux/src/shim.c -o $@

$(BUILD)/test_ipc: tests/test_ipc.c $(BUILD)/unit.o $(BUILD)/shim.o
	$(CC) $(CFLAGS) -Itests -o $@ tests/test_ipc.c $(BUILD)/unit.o $(BUILD)/shim.o $(LDFLAGS)

$(BUILD)/ipc.o: src/lib/ipc.c | dirs
	$(CC) $(CFLAGS) -c src/lib/ipc.c -o $@

$(BUILD)/pump_client.o: src/lib/pump_client.c | dirs
	$(CC) $(CFLAGS) -c src/lib/pump_client.c -o $@

$(BUILD)/pump_core.o: src/pumpd/pump_core.c | dirs
	$(CC) $(CFLAGS) -c src/pumpd/pump_core.c -o $@

$(BUILD)/pump_runtime.o: src/pumpd/pump_runtime.c | dirs
	$(CC) $(CFLAGS) -c src/pumpd/pump_runtime.c -o $@

$(BUILD)/platform_linux.o: src/pumpd/platform_linux.c | dirs
	$(CC) $(CFLAGS) -c src/pumpd/platform_linux.c -o $@

$(BUILD)/pumpd: src/pumpd/main.c $(BUILD)/platform_linux.o $(BUILD)/pump_runtime.o \
		$(BUILD)/pump_core.o $(BUILD)/ipc.o $(BUILD)/shim.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/pumpd/main.c $(BUILD)/platform_linux.o $(BUILD)/pump_runtime.o \
		$(BUILD)/pump_core.o $(BUILD)/ipc.o $(BUILD)/shim.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/dersd: src/dersd/main.c $(BUILD)/ipc.o $(BUILD)/shim.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/dersd/main.c $(BUILD)/ipc.o $(BUILD)/shim.o \
		$(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/safetyd: src/safetyd/main.c $(BUILD)/ipc.o $(BUILD)/shim.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/safetyd/main.c $(BUILD)/ipc.o $(BUILD)/shim.o \
		$(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/alarmd: src/alarmd/main.c $(BUILD)/shim.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/alarmd/main.c $(BUILD)/shim.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/faultctl: src/faultctl/main.c $(BUILD)/pump_client.o $(BUILD)/ipc.o $(BUILD)/shim.o \
		$(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/faultctl/main.c $(BUILD)/pump_client.o $(BUILD)/ipc.o \
		$(BUILD)/shim.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/logverify: src/logverify/main.c $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/logverify/main.c $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/hog: src/hog/main.c $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/hog/main.c $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/pumpctl: src/pumpctl/main.c $(BUILD)/pump_client.o $(BUILD)/ipc.o $(BUILD)/shim.o \
		$(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/pumpctl/main.c $(BUILD)/pump_client.o $(BUILD)/ipc.o \
		$(BUILD)/shim.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/watchdog: examples/watchdog.c $(BUILD)/shim.o
	$(CC) $(CFLAGS) -o $@ examples/watchdog.c $(BUILD)/shim.o $(LDFLAGS)

test: all
	@rm -f $(BUILD)/unit_results.jsonl
	@INFUSAFE_UNIT_JSONL=$(BUILD)/unit_results.jsonl $(BUILD)/test_dose
	@INFUSAFE_UNIT_JSONL=$(BUILD)/unit_results.jsonl $(BUILD)/test_alarm
	@INFUSAFE_UNIT_JSONL=$(BUILD)/unit_results.jsonl $(BUILD)/test_hashchain
	@INFUSAFE_UNIT_JSONL=$(BUILD)/unit_results.jsonl $(BUILD)/test_supervisor
	@INFUSAFE_UNIT_JSONL=$(BUILD)/unit_results.jsonl $(BUILD)/test_ipc
	@python3 -m unittest tests.test_evidence tests.test_qnx_sources
	@$(BUILD)/watchdog | grep -q disconnect_us

suite: all
	@mkdir -p results
	@$(BUILD)/faultctl --out results/linux_host_results.json

evidence: suite
	python3 tools/gen_evidence.py --results results/linux_host_results.json \
		--units $(BUILD)/unit_results.jsonl --out-dir results

clean:
	rm -rf $(BUILD)
