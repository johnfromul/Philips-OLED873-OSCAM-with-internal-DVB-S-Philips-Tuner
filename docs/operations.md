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
| `start` | Start both daemons under the shared supervisor. A repeated start checks readiness. |
| `restart` | Wait for the old supervisor to exit, then start a new supervised session. |
| `guard-reset` | With the service stopped, clear the protection history and re-enable a disabled module. Investigate the cause first. |
| `logs` | Show guard events and log line counts. Prior logs can still contain private data. |
| `dump-pids` | Request a tuner diagnostic snapshot |

### Supervision in v1.2

The automatic start waits up to 120 seconds for Android and another 10 seconds for TV services. The first health decision comes after 60 seconds. A successful sample clears the boot counter. During normal operation the service checks every 30 seconds. Three consecutive failures while awake stop the daemons and disable autostart.

The bridge writes its heartbeat every five seconds. The permitted age is 45 seconds. Standby pauses automatic checks. Wake or an unexpected sampling gap starts a 60-second grace period. A manual health check still reports current conditions. An unknown power state defers automatic decisions.

Manual start waits up to 15 seconds for initial readiness. The separate 60-second observation still applies. A manual stop lasts until the next start or reboot. Resetting the guard discards its history and does not start the service automatically.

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
