# Building the OLED873 software

Use a checkout of the desired tag. The recorded host is Apple Silicon macOS with Git, Xcode command line tools, Python 3, GNU Make and Android NDK r30 (30.0.16248370). The target is 32-bit ARMv7, Android API 21, dynamically linked against Android's system runtime.

## Get the matching distribution

From the checkout root, set `TAG` to the checked-out release. These commands use the GitHub CLI.

```sh
TAG=v1.2
mkdir -p build/downloads
gh release download "$TAG" --dir build/downloads
(cd build/downloads && shasum -a 256 -c SHA256SUMS)
export ANDROID_NDK_HOME=/opt/homebrew/share/android-ndk
```

## Rebuild OSCam from the corresponding source

```sh
tar -xzf build/downloads/oscam-2.26.12-12099-tpm171e-source.tar.gz -C build
sh tools/build-oscam.sh
file build/oscam
```

The source archive contains the pinned tree with [the local changes](../patches/oscam-12099-tpm171e.patch) already applied. The host builds the WebIf generator with Clang. The NDK produces the Android executable. Build dates and generated configuration data can change the binary digest. The reference distribution uses the original TV-tested OSCam binary. The local rebuild remains separate in `build/oscam`.

## Build the bridge and Magisk package

```sh
cp build/downloads/oscam bin/oscam
chmod 755 bin/oscam
python3 tools/build.py
cmp bin/mtal_dvbapi_bridge build/downloads/mtal_dvbapi_bridge
python3 tests/test_release.py
```

The release packager pins the original OSCam executable and stock templates. Keep private settings outside the checkout. The bridge is compiled with `armv7a-linux-androideabi21-clang` and stripped with `llvm-strip`. Binary outputs stay outside version control.

The original v1.2 ZIP is preserved byte for byte as a release asset. Repacking it changes ZIP metadata. Compare the extracted files when checking a rebuild.

## Archive and English editions

The unsuffixed Magisk ZIP preserves the original build. The English checkout translates the first two comment lines of each of the inactive `oscam.server` and `oscam.dvbapi` examples. The matching package is published with the suffix `-en.zip`. The generated v1.2 manifest reflects the new comment bytes. Runtime settings are identical. The build tool writes its output without the suffix, so keep the original download under `build/downloads` for comparison.
