# Philips OLED873 OSCAM with internal DVB-S Philips Tuner

A native ARMv7 bridge for the **Philips 65OLED873/12**, its internal DVB-S tuner and the original **Philips Play TV** application. The TV continues to tune channels and play picture and sound. A Magisk module starts OSCam and the MediaTek bridge after Android boots and supervises them across standby.

**Hardware-tested baseline · 29 December 2026.** The owner reported smooth picture and sound, standby and wake, and a successful reboot. The installed executables and scripts match the v1.1 release.

## Bridge builds

**Privacy notice.** This historical build writes sensitive values and reader identifiers to the bridge log. Port 9001 listens on all IPv4 interfaces. Treat logs as private and restrict network access.

[Download the v1.1 Magisk ZIP](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.1/oscam_tpm171e_magisk_v1.1.zip) · [ARMv7 runtime bundle](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.1/Philips-OLED873-v1.1-armeabi-v7a.tar.gz) · [SHA-256 checksums](docs/v1.1-SHA256SUMS) · [Release history](docs/bridge-versions.md)

The Magisk ZIP includes both executables, the control script and the configuration templates. For a standard installation, **download only the Magisk ZIP**. The runtime bundle contains the bare executables and control script for inspection or comparison. GitHub's automatic source archives are for developers.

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
| [docs/](docs/) | Setup, firmware, architecture, validation and recovery |

## Quick host build

On Apple Silicon macOS with Android NDK r30, Python 3 and GitHub CLI, run these commands from a checkout of v1.1.

```sh
mkdir -p build/downloads
gh release download v1.1 --dir build/downloads
(cd build/downloads && shasum -a 256 -c SHA256SUMS)
cp build/downloads/oscam bin/oscam
chmod 755 bin/oscam
python3 tools/build.py
```

[Build notes](docs/build.md) cover the corresponding OSCam source archive and host toolchain. Each release includes the original OSCam binary, the bridge, `ctl.sh`, the installable ZIP and checksums.

## Configuration and access

WebIf uses `http://TV_IP:8888/`. The stock template permits loopback and broad private LAN ranges and sets no WebIf password. Review access controls and configure authentication before use on a shared network. Keep the service off the public internet. The module preserves existing WebIf settings. The bridge connects via localhost, but the original listener also accepts traffic on other IPv4 interfaces.

## License and provenance

Project code and documentation are available under [GPL-3.0-or-later](LICENSE). OSCam retains its own GPL notices. See [third-party notices and corresponding source](THIRD_PARTY_NOTICES.md).
