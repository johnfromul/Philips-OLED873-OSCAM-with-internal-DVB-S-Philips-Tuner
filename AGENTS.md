# Working on the Philips OLED873 project

This guide covers the entire repository. Use English for project files and public release notes. Start with the [README](README.md) and the [validation record](docs/validation.md). Keep repository work separate from changes to a live TV. A documentation task requires no device access.

## Before touching a TV

1. Establish whether the owner wants a status check, an upgrade, a new installation or recovery. Start with read-only checks. If the requested version is already active and healthy, report that before considering a reinstall.
2. Select the authorized device explicitly. Use `adb -s "$TV"` for every device command. Follow the [platform checks](docs/prerequisites.md) and confirm the intended Philips 65OLED873/12, TPM171E, ARMv7, working Magisk and internal tuner. The reference TV runs Android 8.0. Stop on a device mismatch. OLED909 packages are incompatible.
3. Check the active module under `/data/adb/modules/oscam_tpm171e/`, any staged update under `/data/adb/modules_update/` and the [service status](docs/operations.md). A reboot can activate other pending updates. Resolve conflicts before proceeding.
4. For an upgrade, make and verify a private backup of `/data/adb/oscam/conf/` outside the checkout. Compare files locally on the TV without printing their contents. An on-device backup will not survive a data wipe. For a clean installation, the owner supplies the private configuration separately.

Keep live configuration, raw logs, credentials, device identifiers, local addresses and proprietary runtime files out of commits, issues and chat. Report only relevant status, timings and redacted errors. Earlier logs can contain sensitive values even after an upgrade.

## Install or upgrade v1.2

Use the [installation guide](docs/install.md) and **one** Magisk ZIP from the [v1.2 release](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/tag/v1.2). No separate OSCam or bridge installation is needed.

| Release asset | Use |
| --- | --- |
| `oscam_tpm171e_magisk_v1.2.zip` | Reproduce the upgrade verified on the reference OLED873. |
| `oscam_tpm171e_magisk_v1.2-en.zip` | Use English comments in the two example templates. The executables and scripts match the original. |

Verify the exact filename and SHA-256 against [the release manifest](docs/v1.2-SHA256SUMS). A local build can reuse the original filename with different bytes. Keep downloads separate from build output. Stop if the checksum differs.

Use Magisk to stage the intact package. For an authorized ADB installation, check that the installed Magisk version supports `--install-module`. Otherwise use the Magisk app. Preserve the existing module and private configuration. Confirm installer success before rebooting. Tell the owner when service will be interrupted. Reboot only within the authorized maintenance task.

## Verify after reboot

Keep the TV awake for about 90 seconds after Android finishes booting. Reconnect to the same device and run the [read-only status commands](docs/operations.md).

| Check | Expected result |
| --- | --- |
| Active module | `module.prop` reports `version=v1.2` and `versionCode=3`. Compare the running executables and installed `ctl.sh` with the release hashes. |
| Supervision | `health-check` returns `HEALTHY`. Confirm a live watchdog, `Session active`, `Boot attempts: 0` and a **new** `60s soak PASSED` for this boot in `guard-status`. |
| Network | DVBAPI listens only on `127.0.0.1:9001`. WebIf uses port 8888 with the owner's access policy. Test from a permitted host without printing the response body. |
| Upgrade | Compare existing files with the backup. The expected migration changes only `serverip` under `[dvbapi]` in `oscam.conf`. Preserve WebIf settings. |

Report the installed version, backup location, checks passed and anything still unverified. A healthy service cannot confirm picture or sound. Record actual playback, channel changes and standby/wake separately, with the owner's observations where needed.

## If a check fails

Use the [troubleshooting guide](docs/troubleshooting.md). Preserve guard history. Avoid repeated reboots or clearing counters to obtain a passing result. During an authorized recovery, disable an unstable module in Magisk before another boot. Follow the [rollback procedure](docs/install.md#rollback) for v1.1. Its installer replaces executables immediately, so stop v1.2 first. Review any configuration restore privately to avoid reopening port 9001.

## Repository checks

- For documentation changes, verify relative links, release filenames and claims against the recorded evidence. Run `git diff --check` and review the staged files.
- For runtime or packaging changes, follow the [build notes](docs/build.md) and run `python3 tests/test_release.py` after building the package. Run the optional VM harness only in its documented environment. Never run the scripts in `tests/vm/` on a TV.
- Keep generated binaries and private files out of Git. Publish release artifacts separately. Leave existing release assets and tags intact for documentation updates.
