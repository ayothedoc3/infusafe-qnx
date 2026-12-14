# Building InfuSafe-QNX

**Simulation only. Not a medical device.**

Two builds share the sources under `src/` and `include/`.

- **QNX 8.0, x86_64, QEMU.** `qcc -Vgcc_ntox86_64`. This is the image
  the hackathon entry runs. It needs a licensed QNX Software Development
  Platform on the machine. The SDP is not in this repository and must
  not be added to it.
- **Linux host.** `gcc -Wall -Wextra -Werror` plus `port/linux/`. This
  is what GitHub Actions runs. It is how you develop without the SDP.
  Timings are indicative.

## Linux, no SDP

```sh
sudo apt-get install build-essential python3   # if gcc is missing
make
make test
make evidence
```

`make test` builds the services, runs the C unit tests (dose limits,
alarm priority, hash chain, supervisor decision, the shim), runs
`examples/watchdog.c`, and runs the Python tests for the evidence
report and for the presence of the QNX calls.

`make evidence` runs `faultctl` and writes:

- `results/linux_host_results.json`
- `results/evidence.md`
- `results/evidence.html`

`scripts/run-host.sh` starts `alarmd`, `dersd`, `safetyd`, `pumpd`, and
the dashboard. Open `http://127.0.0.1:8080`. The page only reads status.
`scripts/stop-host.sh` stops those processes.

```sh
./scripts/run-host.sh
./build/pumpctl program insulin_regular 1 5 20
./build/pumpctl start
./build/pumpctl status
./build/pumpctl program insulin_regular 1 50 20 --confirm   # hard limit, exit 1
./scripts/stop-host.sh
```

On this host `SCHED_FIFO` is usually forbidden. `run-host.sh` and
`faultctl` widen `INFUSAFE_HB_DEADLINE_MS`, `INFUSAFE_LIVE_FRESH_MS`,
and `INFUSAFE_SELF_OK_MS`. Leave those unset when you boot QNX so
`include/infusafe/limits.h` (50 ms, 80 ms, 40 ms) is what runs.

## QNX SDP 8.0 and QEMU

1. Install QNX SDP 8.0 and source the environment. The script name in
   the SDP is `qnxsdp-env.sh`:

   ```sh
   source /path/to/qnxsdp-env.sh
   echo "$QNX_HOST"
   ```

2. Build. The top-level Makefile switches to `mk/qnx.mk` when
   `QNX_HOST` is set.

   ```sh
   make clean
   make
   ```

   The compiler line is `qcc -Vgcc_ntox86_64` with
   `-Wc,-std=c11 -Wc,-Wall -Wc,-Wextra -Wc,-Werror`. `ar` must be the
   `ar` that `qnxsdp-env.sh` put on `PATH` (it can archive the ntox86_64
   objects). The link line uses `-lsocket`. If the linker reports that
   `-lsocket` does not exist, QNX 8 has already moved sockets into libc:
   delete `-lsocket` from `LDFLAGS` in `mk/qnx.mk` and link again.

3. Stage and boot a headless x86_64 image. `scripts/run-qemu.sh` copies
   the binaries and `drug_library.jsonl` into `build/qnx-stage`, copies
   `qnx/image/snippets/*` into the image project's `local/snippets`, and
   runs:

   ```sh
   mkqnximage \
     --type=qemu \
     --arch=x86_64 \
     --extra-dirs=$REPO/qnx/image \
     --repos=$REPO/build/qnx-stage \
     --run=-h
   ```

   `--extra-dirs` is the search path mkqnximage uses for snippets.
   `--repos` is the search path for the basenames named in
   `system_files.infusafe` and `data_files.infusafe`. The script also
   copies snippets into `local/snippets`, which is the directory the
   image project actually includes. The default image directory is
   `$HOME/infusafe-qnx-image`. Override it with `INFUSAFE_IMAGE_DIR`.

   `--run=-h` boots headless. The image users are `root` and `qnxuser`;
   the password is the same as the username. Do not treat that image as
   a secure appliance. mkqnximage's own documentation says the same.

4. Find the guest address and get a shell:

   ```sh
   mkqnximage --getip
   ssh root@<guest-ip>
   ```

   On the guest:

   ```sh
   uname -a
   pidin
   ls /system/bin/pumpd /system/xbin/pumpd
   ```

   `post_start.infusafe` starts the four services from `/system/bin` or,
   if that directory has no `pumpd`, from `/system/xbin`.
   `definitions.infusafe` sets `__BIN_PATH__` to `bin` only when the
   image has not defined it. SDP 8.0.2 uses `/system/bin`.

5. Run the suite on the guest and bring the JSON back. Do not export
   the `INFUSAFE_*_MS` overrides.

   ```sh
   /system/bin/faultctl --out /data/infusafe/results.json
   /system/bin/logverify /data/infusafe/blackbox.log
   ```

   From the host:

   ```sh
   scp root@<guest-ip>:/data/infusafe/results.json results/qnx_qemu_results.json
   python3 tools/gen_evidence.py \
     --results results/qnx_qemu_results.json \
     --out-dir results/qnx
   ```

   Paste the measured times into the QEMU table in `README.md`.

6. Dashboard. `alarmd` listens on TCP port 9000 inside the guest. The
   supported path is to run `tools/infusafe_dash.py` on the host pointed
   at the guest IP:

   ```sh
   python3 tools/infusafe_dash.py --status-host <guest-ip> --status-port 9000 --port 8080
   ```

   libvirt's NAT, which is what `mkqnximage --type=qemu` uses, lets the
   host reach the guest IP directly. You do not need a port forward for
   that path.

   If you start QEMU yourself instead of `mkqnximage --run`, a user-mode
   network forward looks like:

   ```text
   -netdev user,id=n0,hostfwd=tcp::9000-:9000,hostfwd=tcp::8080-:8080
   ```

   QEMU without KVM is slower. Fault latencies from a TCG guest are
   indicative. Say that next to any number you publish. If `sshd` on a
   TCG guest fails during key exchange, the known workaround is
   `export OPENSSL_ia32cap=:0` in the guest before starting `sshd`. That
   is a QEMU issue, not an InfuSafe issue.

## Verified on QNX SDP 8.0 (14 Dec 2026)

First real build and boot, on QNX SDP 8.0 installed with
`qnxsoftwarecenter_clt` (baseline `com.qnx.qnx800` plus patch set 806,
target `QNX 8.0.0 2026/10/30`), into an x86_64 `mkqnximage --type=qemu`
image under QEMU TCG (no KVM). Results are in the README's QEMU table.

| Open question | Answer on SDP 8.0 |
| --- | --- |
| `procmgr_event_notify_add` / `PROCMGR_EVENT_PROCESS_DEATH` / `SYSMGR_COID` | All declared by `<sys/procmgr.h>`, `<sys/neutrino.h>` and `<sys/siginfo.h>` as included; no `<sys/sysmgr.h>` needed. The register-then-notify sequence runs: safetyd prints `PROCMGR_EVENT_PROCESS_DEATH armed`, and after `SIGKILL` of pumpd it logs `proc death pulse pid <n>`. `_PULSE_CODE_COIDDEATH` on the `_NTO_CHF_COID_DISCONNECT` channel arrives first and is what trips the stop. `ConnectServerInfo(0, coid, NULL)` compiles as written. |
| devctl reply layout | `struct _io_devctl_reply` is `zero, ret_val, nbytes, zero2` followed by the data, which is what `reply_out` writes (`_RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + n)`). Program, start, status, fault and reset round-trip correctly from `faultctl`/`pumpctl`. The one compile error was the handler's third parameter: `resmgr_io_funcs_t.devctl` takes `RESMGR_OCB_T *` (`void *` by default), not `iofunc_ocb_t *`; `-Werror=incompatible-pointer-types` rejected the old signature. Fixed in `platform_qnx.c`. |
| Is `-lsocket` separate? | Yes. `target/qnx/x86_64/lib/libsocket.so` (`.so.4`) exists in SDP 8.0 and the link with `-lsocket` succeeds. Leave it in `mk/qnx.mk`. |
| `ar` | The host `/usr/bin/ar` archived the ntox86_64 objects without complaint. |
| `mkqnximage --repos` | `--repos` **replaces** the default `$QNX_STAGE_nto:$QNX_TARGET`. With only the staging directory the build fails with `toybox doesn't exist` / `Failed to create system partition`. `scripts/run-qemu.sh` now appends `'$QNX_STAGE_nto:$QNX_TARGET'`. |
| `__BIN_PATH__` in `system_files` | `/${__BIN_PATH__}/pumpd` preprocesses to `/${bin}/pumpd`, which mkqnx6fsimg treats as an (empty) environment variable. The snippet now uses `__BIN_PATH__/pumpd` like the stock files; binaries land in `/system/bin`. |
| CPU starvation on SMP | A single `hog` thread never starved pumpd on a 2-vCPU guest (pumpd moved to the idle core; scenario timed out). `hog` now spins one thread per online CPU. `faultctl` also raises itself to priority 26 while it polls, so the observer is not starved by the fault it injects (its devctl then runs pumpd's resource manager at 26 through message-driven priority inheritance). Before that change the end-to-end figure was just the hog's 800 ms run time. |
| Bare CLI install | `-installBaseline com.qnx.qnx800` alone gives a host-only tree; mkqnximage then reports `Host file ... missing` for toybox, libc++, ssh and the virtio net driver. Installing `com.qnx.qnx800.patchset806` (plus `com.qnx.qnx800.target.net.openSSH`, `com.qnx.qnx800.osr.toybox`) fills the target. Mirror first with `-mirrorBaseline qnx800` (the id is `qnx800`, not `com.qnx.qnx800`). |

Found on the first real run, fixed in the tree:

- Cold-start process death: the first fault after boot had no interlock
  connection, and `safetyd` retried the dead name for 200 ms before
  raising the alarm (`detect_to_safe_us=210015`). It now makes one attempt
  for `SUP_PROCESS_DEATH` (315 µs measured on a cold start).
- Run `faultctl` by its full path, `/system/bin/faultctl`. It finds its
  sibling binaries from `argv[0]`, so a bare `faultctl` on `PATH` fails
  with `exec ./alarmd: No such file or directory`.

Running the suite in the guest:

- `post_start.infusafe` starts the four services at boot. `faultctl`
  spawns its own copies, so stop the boot copies first or every
  supervisor scenario times out (`name_attach: File exists`):
  `slay -f pumpd safetyd dersd alarmd`.
- `faultctl` starts `dersd -d data/drug_library.jsonl` relative to the
  current directory. Run it from a directory with `data` pointing at the
  library: `mkdir -p /tmp/run && cd /tmp/run && ln -sf /data/infusafe data`.
- Without libvirt or `br0` on the host, `INFUSAFE_QEMU_USERNET=1
  ./scripts/run-qemu.sh` builds the image and boots it with user-mode
  networking: `ssh -p 2222 root@127.0.0.1` (password `root`), alarmd
  status on `127.0.0.1:9000`. OpenSSH worked on the TCG guest without the
  `OPENSSL_ia32cap` workaround.

## What the QNX compile is likely to argue about

The Linux CI cannot see the SDP headers. These are the spots to look at
on the first `make` under `qnxsdp-env.sh`.

| Symptom | Where to look |
| --- | --- |
| `procmgr_event_notify_add`, `PROCMGR_EVENT_PROCESS_DEATH`, `SIGEV_MAKE_UPDATEABLE`, or `SYSMGR_COID` undeclared | `src/safetyd/main.c` includes `<sys/procmgr.h>` and `<sys/siginfo.h>`. On some 8.0 drops `SYSMGR_COID` is in `<sys/sysmgr.h>`. Add that include. The register-then-notify sequence matches the QNX 8 process-death sample. |
| `ConnectServerInfo` undeclared | Same file, `coid_death_thread`. It is declared in `<sys/neutrino.h>`. If the prototype wants a `struct _server_info *` rather than `NULL`, pass a local `struct _server_info`. The stale-pulse check is `!= coid`. |
| `_DCMD_MISC` or `__DIOTF` missing | `include/infusafe/qnx_devctl.h` includes `<devctl.h>` and `<sys/dcmd_all.h>`. |
| devctl reply looks empty or corrupt | `io_devctl` in `platform_qnx.c` copies the input out of the union before it writes `_DEVCTL_DATA(msg->o)`. Do not memset the union while still reading `msg->i`. |
| `cannot find -lsocket` | Drop `-lsocket` in `mk/qnx.mk`. |
| `qcc` rejects `-std=c11` | The flag is passed as `-Wc,-std=c11`. If a newer qcc accepts `-std=c11` directly, either form is fine. |
| `PTHREAD_PRIO_INHERIT` missing | `src/lib/prio.c` already falls back to a default mutex. On QNX the protocol is supported; a warning here means the feature macro is hidden. `_QNX_SOURCE` is set in `mk/qnx.mk`. |
| `mkqnximage` does not see the binaries | `--repos` must be the staging directory of basenames, not the repo root. `system_files` lines are `pumpd=pumpd`, not a relative path. |
| `__BIN_PATH__` expands to the wrong directory | `definitions.infusafe` only defines it when it is unset. `post_start.infusafe` tries `/system/bin` and then `/system/xbin`. |
| Resource manager fails to attach | Something else already owns `/dev/pump0`. The dispatch loop is the main thread of `pumpd` at I/O priority 22. |

`platform_qnx.c` is not compiled on Linux. `tests/test_qnx_sources.py`
checks that the QNX calls are still in the tree so a Linux-only edit
cannot quietly delete them.

## Clean

```sh
make clean
```

That removes `build/` only. It does not touch an image project under
`$HOME/infusafe-qnx-image`. `mkqnximage --wipe` in that directory removes
the image.
