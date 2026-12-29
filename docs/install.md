# Installing the original v1.1 build

[Check the model and prerequisites](prerequisites.md) before installation. This page describes the historical hardware-tested version.

> [!WARNING]
> The original listener on port 9001 binds to all IPv4 interfaces. The bridge records sensitive values and reader details in its logs. Use an isolated, trusted environment. Do not share the logs.

1. Open [v1.1 downloads](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/tag/v1.1). Get `oscam_tpm171e_magisk_v1.1.zip` and compare its SHA-256 with the [recorded checksum](v1.1-SHA256SUMS).
2. Keep a private, restorable copy of any existing TV configuration. If replacing a running installation, stop the existing service first. The original installer copies files immediately.
3. Transfer the intact module ZIP to the TV. Select **Magisk → Modules → Install from storage**, choose the ZIP and reboot after installation finishes.
4. Keep the screen on while Android finishes booting and allow about 90 seconds for startup. Run the [operator checks](operations.md). Test reception in Philips Play TV with your own authorized service.

The module ID is `oscam_tpm171e`. Persistent runtime files live in `/data/adb/oscam/`. The installer copies missing templates only. The bare runtime archive omits Magisk startup files. Do not flash a source archive or runtime tarball.
