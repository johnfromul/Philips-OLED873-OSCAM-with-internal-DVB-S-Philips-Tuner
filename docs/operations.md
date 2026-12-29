# Operating the service

Select the TV as shown in [prerequisites](prerequisites.md). The following commands only check status.

```sh
adb -s "$TV" shell "su -c '/data/adb/oscam/ctl.sh status'"
adb -s "$TV" shell "su -c '/data/adb/oscam/ctl.sh health-check'"
adb -s "$TV" shell "su -c '/data/adb/oscam/ctl.sh guard-status'"
```

| Command | Purpose |
| --- | --- |
| `status` | Inspect the daemon processes, listeners and bridge heartbeat |
| `health-check` | Return a success or failure status for the current sample |
| `guard-status` | Show the boot counter, watchdog, session and recent guard events |
| `stop` | Stop the supervisor and daemons. This interrupts live service. |
| `start` | Manually launch the daemons |
| `guard-reset` | Clear the protection history and re-enable a disabled module. Investigate the cause first. |
| `logs` | Show recent log lines locally. The v1.1 output may contain sensitive data. |
| `dump-pids` | Request a tuner diagnostic snapshot |

**v1.1 limitation.** A manual stop followed by start does not restore the watchdog or the boot session marker. Reboot for full supervision.

## Runtime paths

| Path | Contents |
| --- | --- |
| `/data/adb/modules/oscam_tpm171e/` | Magisk module, scripts and boot guard |
| `/data/adb/oscam/bin/` | ARMv7 executables |
| `/data/adb/oscam/conf/` | Private configuration, including reader and WebIf settings |
| `/data/adb/oscam/state/` | Session marker and unexpected reboot history |
| `/data/adb/oscam/guard.log` | Startup, standby and protection decisions |
| `/dev/.oscam_bridge_hb` | Volatile heartbeat timestamp, PID and connection state |
| `/dev/.oscam_watchdog.pid` | Volatile supervisor PID |

The boot guard disables automatic startup before a third attempt after two incomplete starts. Three consecutive unclean sessions or three unexpected restarts within 24 hours can also trigger it. A missing clean shutdown marker cannot establish the root cause of a reboot.

WebIf is available over plain HTTP at `http://TV_IP:8888/` subject to the configured access controls. Review the allowlist and authentication on the TV. Keep it private.
