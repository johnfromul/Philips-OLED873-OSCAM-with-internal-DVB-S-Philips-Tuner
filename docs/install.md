# Installing v1.2 or upgrading from v1.1

Check the [TV model, firmware and prerequisites](prerequisites.md). The reference OLED873 passed the startup checks after an in-place upgrade from v1.1 to v1.2 and a reboot. The [validation record](validation.md) separates the TV results from the clean installation tested in the ARM virtual machine. For agent-assisted work, start with [AGENTS.md](../AGENTS.md).

## Choose a file

| Download | Intended use |
| --- | --- |
| [v1.2 English Magisk ZIP](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.2/oscam_tpm171e_magisk_v1.2-en.zip) | English comments in the two inactive example templates |
| [Original v1.2 Magisk ZIP](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.2/oscam_tpm171e_magisk_v1.2.zip) | Exact package used for the OLED873 upgrade and the ARM VM test |
| [Original v1.1 Magisk ZIP](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.1/oscam_tpm171e_magisk_v1.1.zip) | Hardware-tested rollback image with [known limitations](bridge-versions.md) |
| [All assets](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/tag/v1.2) | Separate executables, control script, runtime tarball, matching OSCam source and SHA-256 manifest |

**Install one ZIP only.** Verify its digest against [the release checksums](v1.2-SHA256SUMS). The two v1.2 ZIPs contain identical executables, scripts and configuration values. Their template comments and corresponding manifest entries differ.

## Upgrade procedure

1. Save a private backup of the existing `/data/adb/oscam/conf/` directory. Keep the v1.1 ZIP available for rollback. The downloadable packages contain no private configuration.
2. Transfer the intact v1.2 Magisk ZIP to the TV. In **Magisk → Modules → Install from storage**, select the file. Keep the existing module installed. Both versions use the same ID, `oscam_tpm171e`.
3. Check that the installer confirms the package. Reboot after installation. The v1.2 installer stages the module and delays runtime replacement until the supervisor starts.
4. Keep the screen on for about 90 seconds after Android finishes booting. Run [the status checks](operations.md). Look for `HEALTHY`, an active session, a watchdog PID, `Boot attempts: 0` and a **new** `60s soak PASSED` entry.
5. Check WebIf from a permitted LAN device. Open Play TV and verify picture, sound, programme changes and audio track changes. Repeat after extended standby and after a reboot.

For a new installation, complete your private configuration on the TV. The templates have no active reader. The default WebIf template allows broad private networks and sets no password. Restrict access before using it on a shared LAN.

## What happens to existing files

The module checks the payload before updating the runtime. Missing configuration files are seeded from the templates. Existing `oscam.user`, `oscam.server` and `oscam.dvbapi` files stay in place. The deployment script updates only `serverip` in the single `[dvbapi]` section of `oscam.conf`. The WebIf and global sections retain their settings.

The first required edit saves the original as `/data/adb/oscam/state/oscam.conf.pre-v1.2` with mode 0600. A missing or ambiguous `[dvbapi]` section stops startup. Review the file privately rather than sharing it in an issue. The service expects ports 9001 and 8888.

## Rollback

Stop the running v1.2 service with `ctl.sh stop`. The original v1.1 installer copies executables immediately. Install the original v1.1 ZIP through Magisk and reboot. If startup is unstable, disable the module in Magisk and reboot first.

The common OSCam binary supports the loopback setting, so a downgrade can retain it. Restoring the pre-upgrade file can reopen port 9001 to the LAN and discard later changes. Compare the files privately before deciding whether a full configuration rollback is necessary.
