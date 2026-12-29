# Bridge releases

## [v1.1 · Hardware-tested baseline](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/tag/v1.1)

The first published OLED873 build combines OSCam 2.26.12-12099, the native MTAL bridge and a Magisk module with delayed startup, a 60-second observation period, a RAM heartbeat, standby handling and a reboot guard.

The owner verified playback, standby, wake and reboot. The original package is kept intact for reproducibility. See [validation](validation.md) and [checksums](v1.1-SHA256SUMS).

Important limitations include sensitive bridge logging, a wildcard listener on port 9001, clock differences after deep suspend and incomplete supervision after a manual stop and start.
