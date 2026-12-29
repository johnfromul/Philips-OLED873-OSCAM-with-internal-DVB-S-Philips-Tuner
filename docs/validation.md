# Validation record

## v1.2 on the reference OLED873

On 29 December 2026 the reference Philips 65OLED873/12 was upgraded in place from v1.1 using Magisk 25.2 and the [original v1.2 ZIP](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.2/oscam_tpm171e_magisk_v1.2.zip). Its SHA-256 matched the [published checksum](v1.2-SHA256SUMS). The TV rebooted once to activate the update.

| Check | Observation on the TV |
| --- | --- |
| Installed version | The active module reported `v1.2`, version code `3`. The payload manifest passed. The running OSCam and bridge executables and the installed control script matched the release hashes. |
| Configuration | The reader, user and preference files matched their private backups byte for byte. Only `serverip` in the `[dvbapi]` section of `oscam.conf` changed. WebIf settings were preserved. |
| Startup and supervision | The current boot recorded `60s soak PASSED`. The session was active, the boot counter returned to zero and subsequent checks reported `HEALTHY`. |
| Network | DVBAPI listened on `127.0.0.1:9001`. A separate computer on the permitted LAN received HTTP 200 from WebIf on port 8888. |
| Standby | About 33 minutes after startup, a status check reported `power=standby` with the same bridge and watchdog processes. |

During startup, OSCam reported `Network is unreachable` before the bridge made one automatic retry. Communication resumed once the network became available. No further bridge warnings or errors appeared during the observation period.

These checks establish service health after an upgrade. Picture and sound quality, wake from extended standby, a clean installation on physical hardware and long-term stability remain unverified for v1.2. The test did not establish the cause of the earlier unexpected TV restart or whether the update prevents it.

## v1.1 on the reference OLED873

On 29 December 2026 the owner reported smooth picture and sound, successful standby and wake, and successful operation after a restart. The [prerequisites](prerequisites.md) describe the target platform.

A read-only check on the running TV found both daemons, a live watchdog, an active session and a successful 60-second startup check. The local DVBAPI connection was established. The listener itself was bound to all IPv4 interfaces. The two executables, control script, module metadata and both boot scripts matched the macOS working copy and the archived module payload by SHA-256.

The ARMv7 bridge rebuilt with NDK r30 matched the installed bridge byte for byte. The original module SHA-256 is `786711ab73da4e5a09fd1bf89deda34fcdeb090cea2efd8fbc22188b8ca14444`.

### Scope of the v1.1 evidence

The physical standby test does not prove that the kernel entered deep suspend. A separate simulation reproduced a false stale-heartbeat decision with a clock offset of 46 seconds. No physical failure was induced on the TV. Other firmware, extended uptime and simultaneous tuner use require independent validation.

## v1.2 regression and virtual-machine tests

The [offline regression suite](../tests/test_release.py) passed all 12 tests against the original and English package builds. The tests cover the ZIP, manifest, file modes, configuration migration, boot history, log rotation, heartbeat validation and a suspend gap during initial observation. The actual heartbeat writer was compiled against a simulated clock with offsets up to eight hours.

The [ARM virtual-machine record](../tests/arm-vm.txt) covers the original v1.2 ZIP. Its deliberate failures exercise the watchdog. The harness ran the ARMv7 executables and Magisk scripts under QEMU with a compatible 64-bit Android SDK kernel, Android 8 runtime files and Magisk BusyBox 1.36.1. The installer environment, power reports and an idle tuner were simulated. Only loopback networking was enabled.

| Test | Result |
| --- | --- |
| Upgrade from v1.1 templates | A private pre-edit backup matched the original. The WebIf section and existing reader, user and preference files survived. |
| Listeners | DVBAPI bound to 127.0.0.1:9001. WebIf remained on 0.0.0.0:8888 with the test configuration. |
| Startup | A duplicate start kept the original supervisor PID. Reset while active was rejected. |
| Standby | Suspending the bridge made its heartbeat stale. The automatic guard paused, allowed recovery and resumed with healthy status. |
| Failure during normal operation | Terminating the bridge led to three strikes and a controlled disable. Guard reset, start, restart and stop then succeeded. |
| Clean installation | Startup passed. A lock inheritance problem discovered during testing was corrected. Stop took two seconds in the accelerated run and three seconds in a separate real-time run. |
| Damaged payload | The supervisor declined startup before replacing the known-good runtime. |

The template translations affect only comments and their manifest entries. The original and English builds have identical bridge, OSCam and control script hashes. The VM test does not establish physical picture or sound, real deep suspend, network access from a different machine or long-term stability on the MediaTek hardware.

### Repeating the optional VM test

The [harness](../tests/arm_vm.py) requires QEMU, NDK r30, an ARM64 Android kernel with 32-bit compatibility and a private runtime directory containing Magisk BusyBox, the Android linker and Android libc, libm and libdl. See the exact file list in the script. Supply these separately. The test guest files under `tests/vm/` are for a disposable RAM disk only. Never run them on the TV.

```sh
python3 tests/arm_vm.py --runtime "$ANDROID_TEST_ROOT" --kernel "$ANDROID_TEST_KERNEL" --fast
```

Omit `--fast` for real-time waits. The harness uses the local ZIP generated by the build tool. To repeat the archived run, place the verified original v1.2 ZIP at that path after building.
