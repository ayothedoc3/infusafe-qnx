# QNX 8.0 image build. Invoked when QNX_HOST is set (see the top Makefile).
# qcc -Vgcc_ntox86_64 targets the x86_64 QEMU image. This makefile does
# not add the host shim include path: the real <sys/neutrino.h> comes from the SDP.
#
# -lsocket: QNX 8 may fold sockets into libc. If the link fails with
# "cannot find -lsocket", drop the flag. -Werror is on so the same
# bar as the Linux CI applies; if a system header warns, BUILD.md says
# how to confirm it is the header and not this tree.

QCC     ?= qcc
QCC_ARCH ?= gcc_ntox86_64
CC      := $(QCC) -V$(QCC_ARCH)
CFLAGS  ?= -Wc,-std=c11 -Wc,-Wall -Wc,-Wextra -Wc,-Werror -D_QNX_SOURCE -Iinclude
LDFLAGS ?= -lsocket -lm

BUILD := build

.PHONY: all clean dirs

BINS := $(BUILD)/pumpd $(BUILD)/dersd $(BUILD)/safetyd $(BUILD)/alarmd \
	$(BUILD)/faultctl $(BUILD)/logverify $(BUILD)/hog $(BUILD)/pumpctl

all: dirs $(BINS)

dirs:
	@mkdir -p $(BUILD)

$(BUILD)/libinfusafe.a: \
		src/lib/dose.c src/lib/alarm.c src/lib/sha256.c src/lib/hashlog.c \
		src/lib/plant.c src/lib/supervisor.c src/lib/prio.c | dirs
	$(CC) $(CFLAGS) -c src/lib/dose.c -o $(BUILD)/dose.o
	$(CC) $(CFLAGS) -c src/lib/alarm.c -o $(BUILD)/alarm.o
	$(CC) $(CFLAGS) -c src/lib/sha256.c -o $(BUILD)/sha256.o
	$(CC) $(CFLAGS) -c src/lib/hashlog.c -o $(BUILD)/hashlog.o
	$(CC) $(CFLAGS) -c src/lib/plant.c -o $(BUILD)/plant.o
	$(CC) $(CFLAGS) -c src/lib/supervisor.c -o $(BUILD)/supervisor.o
	$(CC) $(CFLAGS) -c src/lib/prio.c -o $(BUILD)/prio.o
	ar rcs $(BUILD)/libinfusafe.a $(BUILD)/dose.o $(BUILD)/alarm.o \
		$(BUILD)/sha256.o $(BUILD)/hashlog.o $(BUILD)/plant.o \
		$(BUILD)/supervisor.o $(BUILD)/prio.o

$(BUILD)/ipc.o: src/lib/ipc.c | dirs
	$(CC) $(CFLAGS) -c src/lib/ipc.c -o $@

$(BUILD)/pump_client.o: src/lib/pump_client.c include/infusafe/qnx_devctl.h | dirs
	$(CC) $(CFLAGS) -c src/lib/pump_client.c -o $@

$(BUILD)/pump_core.o: src/pumpd/pump_core.c | dirs
	$(CC) $(CFLAGS) -c src/pumpd/pump_core.c -o $@

$(BUILD)/pump_runtime.o: src/pumpd/pump_runtime.c | dirs
	$(CC) $(CFLAGS) -c src/pumpd/pump_runtime.c -o $@

$(BUILD)/platform_qnx.o: src/pumpd/platform_qnx.c include/infusafe/qnx_devctl.h | dirs
	$(CC) $(CFLAGS) -c src/pumpd/platform_qnx.c -o $@

$(BUILD)/pumpd: src/pumpd/main.c $(BUILD)/platform_qnx.o $(BUILD)/pump_runtime.o \
		$(BUILD)/pump_core.o $(BUILD)/ipc.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/pumpd/main.c $(BUILD)/platform_qnx.o $(BUILD)/pump_runtime.o \
		$(BUILD)/pump_core.o $(BUILD)/ipc.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/dersd: src/dersd/main.c $(BUILD)/ipc.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/dersd/main.c $(BUILD)/ipc.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/safetyd: src/safetyd/main.c $(BUILD)/ipc.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/safetyd/main.c $(BUILD)/ipc.o $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/alarmd: src/alarmd/main.c $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/alarmd/main.c $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/faultctl: src/faultctl/main.c $(BUILD)/pump_client.o $(BUILD)/ipc.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/faultctl/main.c $(BUILD)/pump_client.o $(BUILD)/ipc.o \
		$(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/logverify: src/logverify/main.c $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/logverify/main.c $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/hog: src/hog/main.c $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/hog/main.c $(BUILD)/libinfusafe.a $(LDFLAGS)

$(BUILD)/pumpctl: src/pumpctl/main.c $(BUILD)/pump_client.o $(BUILD)/ipc.o $(BUILD)/libinfusafe.a
	$(CC) $(CFLAGS) -o $@ src/pumpctl/main.c $(BUILD)/pump_client.o $(BUILD)/ipc.o \
		$(BUILD)/libinfusafe.a $(LDFLAGS)

clean:
	rm -rf $(BUILD)
