# Before installing

The reference device is a **Philips 65OLED873/12**. This build targets Android 8.0 on the TPM171E family. An ARMv7 label alone cannot establish compatibility with another TV.

## What you need

- A TV with Magisk already installed and working. Root installation and bootloader changes are outside the scope of this project.
- A working internal tuner in Philips Play TV. Check ordinary TV reception before changing the service.
- A separate, authorized entitlement source. The four templates in [conf](../conf/) have no active reader.
- An authorized ADB connection for diagnostics. Keep it on a trusted network. Select the intended TV explicitly, especially when more than one device appears in `adb devices`.
- A way to disable the module through Magisk and a private backup of any existing configuration.

## Read the platform identifiers

```sh
export TV='YOUR_TV_IP:5555'
adb -s "$TV" shell getprop ro.product.model
adb -s "$TV" shell getprop ro.tpvision.product.swversion
adb -s "$TV" shell getprop ro.product.cpu.abi
adb -s "$TV" shell getprop ro.build.version.release
adb -s "$TV" shell uname -r
adb -s "$TV" shell "su -c 'magisk -v'"
```

Check for `TPM171E` and `armeabi-v7a`. Keep your firmware details private and recheck compatibility after any system update. Do not mix binaries or module files from the OLED909 integration with this one.
