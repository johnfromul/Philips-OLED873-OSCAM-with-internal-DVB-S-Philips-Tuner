# License and provenance

The original OLED873 bridge, scripts, tests and documentation are distributed under [GPL-3.0-or-later](LICENSE), except where separate notices apply.

## OSCam

Both the runtime and Magisk distributions include the same OSCam 2.26.12-12099 ARMv7 executable. OSCam is distributed under the GNU GPL version 3 or later. Original copyright and license notices, including `COPYING`, are retained in the corresponding source archive.

- [Upstream project](https://git.streamboard.tv/common/oscam) at commit [2df23a3653db5d7c2fc88733cfbfbc97964b388a](https://git.streamboard.tv/common/oscam/-/commit/2df23a3653db5d7c2fc88733cfbfbc97964b388a).
- The [local changes](patches/oscam-12099-tpm171e.patch) in the 29 December 2026 build affect the feature selection in `config.h` and the little-endian configuration of `cscrypt/sha1.c`.
- [Matching OSCam sources](https://github.com/johnfromul/Philips-OLED873-OSCAM-with-internal-DVB-S-Philips-Tuner/releases/download/v1.1/oscam-2.26.12-12099-tpm171e-source.tar.gz) are attached to each release. They already contain those changes. The optional wiki submodule is disabled. See [build instructions](docs/build.md).
- The tagged GitHub source for each release contains the bridge and module source. The build downloads and Git source archives are separate artifacts.

## Platform components

The TV supplies its own MediaTek runtime. This project does not redistribute Philips firmware, vendor libraries, the Android runtime, Magisk, the NDK or the test VM image. No Philips or MediaTek endorsement is implied. Use the software with equipment and services you are authorized to use.
