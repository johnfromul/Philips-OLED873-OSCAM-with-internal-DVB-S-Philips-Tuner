# How the OLED873 integration works

Philips Play TV retains ownership of tuning, playback and decoding. The service is a native 32-bit process next to OSCam. It does not launch a replacement player, record the programme or stream the picture over the network.

## Components and boundaries

| Component | Responsibility |
| --- | --- |
| Philips Play TV and TV services | Select the programme and its audio track, maintain the live TV session and present audio and video |
| MediaTek runtime | Provide the device-specific tuner interface on this firmware |
| [Native bridge](../bridge/mtal_dvbapi_bridge.c) | Observe the live programme, track service and audio changes, translate between the vendor interface and the local DVBAPI session |
| OSCam | Run the owner-configured service and WebIf |
| [Magisk scripts](../magisk/) | Manage startup timing, supervision, shutdown and the boot guard |
| [Control script](../bin/ctl.sh) | Provide operator commands and local diagnostics |

## What changes during playback

The bridge follows the main live session. It distinguishes a service change from an audio track change. The latter can leave the video running. When the tuner goes idle, the underlying TV session may disappear even though the daemons remain healthy. On return, the bridge observes the current programme again.

The **heartbeat** records the bridge time, PID and connection state in RAM. The **session marker** is persisted under the service state directory for the next boot. These signals answer different questions. A healthy process can still coexist with an unavailable channel or an audio problem. Always validate the picture and sound separately.

## Why this has its own repository

The [OLED909 project](https://github.com/johnfromul/Philips-OLED909-OSCAM-with-internal-DVB-S-Philips-Tuner) targets Android TV 14 and uses a Java MediaCas supervisor. The OLED873 uses Android 8.0, a native MTAL bridge and a different vendor interface. No OLED909 JAR, MediaCas recovery hook or ARM64 binary belongs in this module.

The validation scope is the main live TV session. Picture-in-picture, concurrent recording, tuner sharing, other models and other firmware builds remain unverified.
