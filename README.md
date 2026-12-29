# Philips OLED873 OSCAM with internal DVB-S Philips Tuner

A native ARMv7 bridge for the **Philips 65OLED873/12**, its internal DVB-S tuner and the original **Philips Play TV** application. The TV continues to tune channels and play picture and sound. A Magisk module starts OSCam and the MediaTek bridge after Android boots and supervises them across standby.

**The reference OLED873 successfully upgraded from v1.1 to v1.2.** After a reboot, both services started and passed the 60-second startup check. The watchdog continued monitoring them. WebIf responded from the LAN, and the internal DVBAPI listener was limited to `127.0.0.1:9001`.

The owner confirmed smooth picture and sound, standby, wake and restart on **v1.1**. Picture, sound and wake from extended standby still need owner confirmation on **v1.2**. See the [TV and lab results](docs/validation.md).

## Bridge builds

| Release | What changed | Evidence |
| --- | --- | --- |
| [v1.2](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/tag/v1.2) | Loopback-only DVBAPI, suspend-aware heartbeat, supervised manual restart and reduced logging | OLED873 upgrade and startup checks, 12 regression tests and an ARM VM with a simulated idle tuner |
| [v1.1](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/tag/v1.1) | Original Magisk startup, boot guard and native bridge | Owner-tested playback on the OLED873. Sensitive logging and a wildcard listener are known limitations. |

[Original v1.2 Magisk ZIP tested on the TV](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.2/oscam_tpm171e_magisk_v1.2.zip) · [English v1.2 Magisk ZIP](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.2/oscam_tpm171e_magisk_v1.2-en.zip) · [ARMv7 runtime bundle](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.2/Philips-OLED873-v1.2-armeabi-v7a.tar.gz) · [SHA-256 checksums](docs/v1.2-SHA256SUMS) · [Release history](docs/bridge-versions.md)

**Choose one Magisk ZIP.** Each includes OSCam, the bridge, the control script, the startup scripts and configuration templates. The English edition changes only comments in two templates and their manifest entries. Verify the checksum for the exact file you download. The runtime bundle and GitHub source archives are for developers.

## Target platform

| Item | Observed value |
| --- | --- |
| Model | **Philips 65OLED873/12** |
| Platform | **TPM171E / MediaTek MT5891** |
| Android TV | **8.0.0**, API 26 |
| OSCam | `2.26.12-12099@2df23a36`, ARMv7 Android PIE |
| Bridge | Native MTAL, DVBAPI protocol v2, `armeabi-v7a` |

See the [local compatibility checks](docs/prerequisites.md). The vendor interface can change across firmware versions. The target model and CPU architecture alone do not guarantee compatibility.

## Read this first

This is an experimental, firmware-specific integration. Start with a working tuner, an already rooted TV, Magisk and authorized ADB access. Use only services you are entitled to receive. No live reader, account credentials, firmware, control words or proprietary libraries are supplied.

The [OLED909 project](https://github.com/johnfromul/Philips-OLED909-OSCAM-with-internal-DVB-S-Philips-Tuner) targets a different Android version and MediaTek interface. Its binaries are incompatible with this setup. Other firmware, picture-in-picture and simultaneous recording have not been validated.

## Procedure

**Upgrading an existing TV?** Back up the private configuration first. The installer preserves existing reader, user and WebIf settings. **Starting from a clean TV?** The public packages contain no active reader. After a factory reset, you will need your own private settings and a working Magisk installation again.

For an agent-assisted installation, give the agent [AGENTS.md](AGENTS.md) and identify the intended TV. The guide covers device selection, backups, package verification, checks after reboot and recovery.

1. [Check the TV, firmware and prerequisites](docs/prerequisites.md).
2. [Install the Magisk module or upgrade an existing installation](docs/install.md).
3. [Check the supervisor, WebIf and boot guard](docs/operations.md).
4. [Verify reception and troubleshoot standby or startup failures](docs/troubleshooting.md).
5. [Review the validation record](docs/validation.md) or [build the software](docs/build.md).

## How it fits together

```mermaid
flowchart TD
    TV[Philips Play TV] --> Tuner[Internal DVB-S tuner]
    Tuner --> MTAL[MediaTek TV runtime]
    MTAL --> AV[Philips audio and video playback]
    MTAL <--> Bridge[Native ARMv7 bridge]
    Bridge <-->|Local DVBAPI session| OSCam[OSCam 2.26.12]
    OSCam <--> Reader[Owner-configured reader]
    OSCam --> Web[WebIf on port 8888]
    Boot[Magisk startup] --> Guard[Service watchdog]
    Guard -. monitors .-> OSCam
    Guard -. heartbeat .-> Bridge
```

The bridge follows the main live session, including programme and audio changes. The watchdog checks process health independently of the picture. See [architecture and design decisions](docs/architecture.md).

## Repository contents

| Path | Purpose |
| --- | --- |
| [bridge/](bridge/) | Native MTAL bridge source |
| [magisk/](magisk/) | Module metadata, installer, startup logic and boot protection |
| [bin/ctl.sh](bin/ctl.sh) | Control and diagnostics on the TV |
| [conf/](conf/) | Stock templates with no active reader |
| [patches/](patches/) | Local differences from pinned OSCam revision 12099 |
| [tools/](tools/) | Android cross-build and release packaging |
| [tests/](tests/) | Offline regression suite and QEMU integration harness |
| [docs/](docs/) | Setup, firmware, architecture, validation and recovery |

## Quick host build

On Apple Silicon macOS with Android NDK r30, Python 3 and GitHub CLI, run these commands from a checkout of v1.2.

```sh
mkdir -p build/downloads
gh release download v1.2 --dir build/downloads
(cd build/downloads && shasum -a 256 -c SHA256SUMS)
cp build/downloads/oscam bin/oscam
chmod 755 bin/oscam
python3 tools/build.py
```

[Build notes](docs/build.md) cover the corresponding OSCam source archive and host toolchain. Each release includes the original OSCam binary, the bridge, `ctl.sh`, the installable ZIP and checksums.

## Configuration and access

WebIf uses `http://TV_IP:8888/`. The stock template permits loopback and broad private LAN ranges and sets no WebIf password. Review access controls and configure authentication before use on a shared network. Keep the service off the public internet. The module preserves existing WebIf settings. v1.2 limits the internal DVBAPI listener to 127.0.0.1:9001.

## License and provenance

Project code and documentation are available under [GPL-3.0-or-later](LICENSE). OSCam retains its own GPL notices. See [third-party notices and corresponding source](THIRD_PARTY_NOTICES.md).
