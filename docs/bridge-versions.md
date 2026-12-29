# Bridge releases

Both versions use OSCam 2.26.12-12099, Magisk ID `oscam_tpm171e` and the ARMv7 Android ABI. The module version is separate from the DVBAPI protocol version.

| Detail | [v1.1](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/tag/v1.1) | [v1.2](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/tag/v1.2) |
| --- | --- | --- |
| Magisk version code | 2 | 3 |
| Startup on the OLED873 | Passed after reboot | Passed after upgrade and reboot |
| Picture, sound and wake on the OLED873 | Owner-confirmed | Awaiting owner confirmation |
| Internal listener | All IPv4 interfaces on the reference TV | `127.0.0.1:9001` |
| Heartbeat | `CLOCK_MONOTONIC` compared with boot time | `CLOCK_BOOTTIME` matched to `/proc/uptime` |
| Manual start | Starts daemons only | Restores session and watchdog |
| Logging | Includes sensitive values and reader details | Omits these values from new bridge lines |
| Installer | Copies executables immediately | Checks payload and deploys after reboot |
| Checksums | [v1.1](v1.1-SHA256SUMS) | [v1.2](v1.2-SHA256SUMS) |

## v1.2 · Standby and supervision

The bridge and shell now agree about time spent in suspend. A gap between power samples gets a fresh grace period. The heartbeat writer publishes only complete records. A shared logging lock serializes output and rotation. The supervisor checks process identity, rejects a second watchdog and restores supervision after a manual restart.

The wake-up fix addresses a failure reproduced in a clock simulation. The owner did not report a physical standby failure. [Read the evidence and remaining hardware checks](validation.md).

## v1.1 · Hardware-tested baseline

The original module combines the native MTAL bridge, delayed Magisk startup, a 60-second observation period, a volatile heartbeat, standby handling and a reboot guard. The owner verified picture, sound, standby, wake and reboot. The byte-for-byte package is retained as a fallback.

Both releases include an additional English package. The original ZIPs retain the historical comments in the sample configuration. The English editions preserve the runtime files and settings.
