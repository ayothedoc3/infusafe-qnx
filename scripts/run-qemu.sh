#!/bin/sh
# Copyright 2026 InfuSafe-QNX contributors
# SPDX-License-Identifier: Apache-2.0
# Build a QNX 8 x86_64 QEMU image and boot it headless.
# Requires a sourced qnxsdp-env.sh. Does not download or vendor the SDP.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
STAGE="$ROOT/build/qnx-stage"
IMG="${INFUSAFE_IMAGE_DIR:-$HOME/infusafe-qnx-image}"

if ! command -v mkqnximage >/dev/null 2>&1; then
    echo "mkqnximage is not on PATH. Source qnxsdp-env.sh from QNX SDP 8.0 first." >&2
    exit 1
fi
if [ -z "${QNX_HOST:-}" ]; then
    echo "QNX_HOST is unset. Source qnxsdp-env.sh before running this script." >&2
    exit 1
fi

make -C "$ROOT"

mkdir -p "$STAGE" "$IMG/local/snippets"
for b in pumpd dersd safetyd alarmd faultctl logverify hog pumpctl; do
    cp "$ROOT/build/$b" "$STAGE/$b"
done
cp "$ROOT/data/drug_library.jsonl" "$STAGE/drug_library.jsonl"
cp "$ROOT/qnx/image/snippets/"* "$IMG/local/snippets/"

cd "$IMG"
# --extra-dirs is searched for snippets. Copying into local/snippets is
# what actually attaches them to this image project. Both are done.
#
# --repos REPLACES mkqnximage's default search path ("$QNX_STAGE_nto:$QNX_TARGET").
# Passing only the staging directory makes every SDP file "missing"
# (toybox, libc++, devs-vtnet_pci.so ...), so the SDP paths are appended
# here. They are single-quoted on purpose: mkqnximage expands them.
REPOS="$STAGE:"'$QNX_STAGE_nto:$QNX_TARGET'

if [ "${INFUSAFE_QEMU_USERNET:-0}" = 1 ]; then
    # No libvirt/br0 on this host (mkqnximage --run wants a bridge).
    # Build the image, then boot it with QEMU user-mode networking:
    # guest ssh on 127.0.0.1:2222, alarmd status on 127.0.0.1:9000.
    mkqnximage --type=qemu --arch=x86_64 --graphics=no \
        --extra-dirs="$ROOT/qnx/image" --repos="$REPOS" "$@"
    ACCEL="-cpu max"
    if [ -w /dev/kvm ]; then
        ACCEL="-enable-kvm -cpu host"
    fi
    exec qemu-system-x86_64 -smp "${INFUSAFE_QEMU_CPUS:-2}" $ACCEL -m 1G \
        -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
        -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22,hostfwd=tcp:127.0.0.1:9000-:9000 \
        -device virtio-net-pci,netdev=net0 \
        -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
        -kernel output/ifs.bin -nographic -monitor none \
        -serial file:output/qemu-serial.log -pidfile output/qemu.pid
fi

exec mkqnximage \
    --type=qemu \
    --arch=x86_64 \
    --extra-dirs="$ROOT/qnx/image" \
    --repos="$REPOS" \
    --run=-h \
    "$@"
