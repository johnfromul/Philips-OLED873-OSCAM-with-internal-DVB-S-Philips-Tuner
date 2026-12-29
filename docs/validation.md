# Validation record

## v1.1 on the reference OLED873

On 29 December 2026 the owner reported smooth picture and sound, successful standby and wake, and successful operation after a restart. The [prerequisites](prerequisites.md) describe the target platform.

A read-only check on the running TV found both daemons, a live watchdog, an active session and a successful 60-second startup check. The local DVBAPI connection was established. The listener itself was bound to all IPv4 interfaces. The two executables, control script, module metadata and both boot scripts matched the macOS working copy and the archived module payload by SHA-256.

The ARMv7 bridge rebuilt with NDK r30 matched the installed bridge byte for byte. The original module SHA-256 is `786711ab73da4e5a09fd1bf89deda34fcdeb090cea2efd8fbc22188b8ca14444`.

## Scope of the evidence

The physical standby test does not prove that the kernel entered deep suspend. A separate simulation reproduced a false stale-heartbeat decision with a clock offset of 46 seconds. No physical failure was induced on the TV. Other firmware, extended uptime and simultaneous tuner use require independent validation.
