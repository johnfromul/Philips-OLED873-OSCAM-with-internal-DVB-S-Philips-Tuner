# Troubleshooting the OLED873

Start with [the read-only status commands](operations.md). Record the module version and elapsed time since boot. Check picture and sound in Play TV separately.

| Symptom | First check | Interpretation |
| --- | --- | --- |
| No startup | Magisk module status and `guard-status` | Android may still be starting or the guard may have disabled the module. |
| WebIf unavailable | Port 8888, configured address, LAN allowlist and authentication | A running OSCam process alone does not establish browser access. |
| Processes alive but no picture | Check ordinary TV reception, selected input and owner-managed service status | The heartbeat reports process state. It cannot verify audio or video. |
| Healthy before standby, stale after wake | Heartbeat age after the grace period | v1.1 compares different clock sources. Deep suspend may make a fresh heartbeat appear stale. |
| Watchdog missing after manual start | Supervisor PID and active session | For v1.1, reboot to restore supervision. In v1.2, inspect guard events before a controlled restart. |
| Repeated unexpected reboot entries | Guard history, power interruptions and restart timing | Preserve evidence before clearing counters. An unclean session can have more than one cause. |

## Reading v1.2 guard events

| Message | Meaning and next check |
| --- | --- |
| `60s soak PASSED` | The startup sample succeeded. Confirm that the event belongs to this boot. |
| `Wake or sampling gap` | The watchdog is allowing 60 seconds for recovery. |
| `heartbeat age out of range` | Compare the heartbeat age after wake. A manual check during standby can report an old timestamp. |
| `package, install or oscam.conf validation` | Verify the downloaded ZIP, storage and the single lowercase `[dvbapi]` section. |
| `FAIL-SAFE DISABLE` | Preserve the guard history and correct the underlying problem before resetting the guard. |

If startup becomes unstable, disable the module in Magisk and reboot. Avoid repeated service restarts while investigating. Preserve the private configuration before replacing anything.

For an issue report, include the TV model, firmware, release tag, exact action, elapsed time and a redacted guard event. Do not post raw logs, account files, control words, channel databases, device identifiers or firmware dumps.
