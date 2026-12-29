#!/usr/bin/env python3
"""Run the packaged binaries with a dummy idle tuner in a networkless QEMU VM.
No ADB, host drive, persistent guest disk or live reader configuration is used.
"""
from pathlib import Path
import argparse
import gzip
import os
import shutil
import stat
import subprocess as sp
import tempfile

ROOT = Path(__file__).resolve().parents[1]
GUEST = ROOT / 'tests/vm'
BUSYBOX = 'data/adb/magisk/busybox'
FILES = [BUSYBOX, 'system/bin/linker', 'system/lib/libc.so', 'system/lib/libm.so', 'system/lib/libdl.so']


def initramfs(root):
    # newc allows device nodes inside the RAM image without any privileges on macOS.
    data = bytearray()

    def entry(name, mode, body=b'', major=0, minor=0):
        name_bytes = name.encode() + b'\0'
        fields = [len(data) + 1, mode, 0, 0, 1, 1, len(body), 0, 0, major, minor, len(name_bytes), 0]
        data.extend(b'070701' + b''.join(b'%08X' % f for f in fields))
        data.extend(name_bytes)
        data.extend(b'\0' * (-len(data) % 4))
        data.extend(body)
        data.extend(b'\0' * (-len(data) % 4))

    for f in sorted(root.rglob('*')):
        body = os.readlink(f).encode() if f.is_symlink() else f.read_bytes() if f.is_file() else b''
        entry(f.relative_to(root).as_posix(), f.lstat().st_mode, body)
    for dev, major, num in [('console', 5, 1), ('null', 1, 3), ('zero', 1, 5),
                            ('random', 1, 8), ('urandom', 1, 9), ('tty', 5, 0)]:
        entry('dev/' + dev, stat.S_IFCHR | 0o666, b'', major, num)
    entry('TRAILER!!!', 0)
    return data


def prepare(work, args):
    root = work / 'root'
    for d in ['system/bin', 'system/lib', 'system/vendor/lib', 'data/adb/magisk', 'data/adb/modules',
              'sbin', 'bin', 'proc', 'sys', 'dev', 'tmp', 'etc']:
        (root / d).mkdir(parents=True)
    for f in FILES:
        shutil.copyfile(args.runtime / f, root / f)
        (root / f).chmod(0o755)
    for file in ['init', 'run-test', 'setup', 'system/bin/getprop', 'system/bin/dumpsys']:
        shutil.copyfile(GUEST / Path(file).name, root / file)
        (root / file).chmod(0o755)
    (root / 'system/bin/sh').symlink_to('/' + BUSYBOX)
    (root / 'test-vm-only').touch()
    shutil.copyfile(ROOT / 'oscam_tpm171e_magisk_v1.2.zip', root / 'pkg.zip')
    # Simulate the v1.1 config with no dvbapi serverip.
    template = (ROOT / 'magisk/conf/oscam.conf').read_bytes().splitlines(True)
    (root / 'old.conf').write_bytes(b''.join(line for line in template if not line.startswith(b'serverip')))
    ndk = Path(os.environ.get('ANDROID_NDK_HOME', '/opt/homebrew/share/android-ndk'))
    tool, = (ndk / 'toolchains/llvm/prebuilt').glob('*/bin/armv7a-linux-androideabi21-clang')
    sp.run([tool, '-shared', '-fPIC', '-o', root / 'system/vendor/lib/libmtal.so', GUEST / 'idle.c'], check=True)
    image = args.kernel.read_bytes()
    (work / 'Image').write_bytes(gzip.decompress(image) if image.startswith(b'\x1f\x8b') else image)
    (work / 'initrd').write_bytes(initramfs(root))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel', type=Path, required=True, help='Android SDK arm64 kernel-ranchu with CONFIG_COMPAT')
    parser.add_argument('--runtime', type=Path, required=True, help='directory containing only the required Android runtime files')
    parser.add_argument('--fast', action='store_true', help='QEMU virtual time instead of real-time waiting')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        prepare(work, args)
        command = ['qemu-system-aarch64', '-M', 'virt,gic-version=2', '-cpu', 'cortex-a57', '-accel', 'tcg',
                   '-smp', '2', '-m', '512M', '-kernel', 'Image', '-initrd', 'initrd', '-no-reboot',
                   '-nic', 'none', '-nodefaults', '-display', 'none', '-serial', 'stdio', '-monitor', 'none',
                   '-append', 'console=ttyAMA0 rdinit=/init loglevel=3 panic=1']
        if args.fast:
            command.extend(['-icount', 'shift=2,sleep=off'])
        result = sp.run(command, cwd=work, stdin=sp.DEVNULL, capture_output=True, timeout=600)
        print(result.stdout.decode(errors='replace'), result.stderr.decode(errors='replace'))
        if result.returncode or b'TEST RESULT 0' not in result.stdout or b'PASS: all VM scenarios' not in result.stdout:
            raise SystemExit('Guest test failed')


if __name__ == '__main__':
    main()
