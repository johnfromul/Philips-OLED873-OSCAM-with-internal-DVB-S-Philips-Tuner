#!/usr/bin/env python3
"""Build a stripped Android ARMv7 bridge and the v1.2 Magisk app package."""
import hashlib
import os
from pathlib import Path
import shutil
import stat
import subprocess as sp
import tempfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / 'magisk'
PACKAGE = ROOT / 'oscam_tpm171e_magisk_v1.2.zip'
# Pinned public templates and the exact working v1.1 OSCam build.
PINS = {
    'bin/oscam': '50f407d9c6e87c502064c9e6180437439c492fd9bb4fba3c312710d8ea11a8ca',
    'conf/oscam.conf': 'ff6aa719a91d260498c886660fb1b5b60b4a3092175d99fc1e3781a47c0641d2',
    'conf/oscam.dvbapi': '00bfc77b1ccef2eeaabb3d85d48f6a9c4b88d3b90d5ffaa9c5fd9819e0c3f9f5',
    'conf/oscam.server': '52cba0bb260cbd5ef592e0f50c47e77a5c02c947c4e2f92add3054abf263928c',
    'conf/oscam.user': '99e9bbf99c862639794806e7742d46f44db13a3c1aac5877856def804184c716',
}
RUNTIME = [*PINS, 'bin/mtal_dvbapi_bridge', 'bin/ctl.sh']
FILES = [*RUNTIME, 'module.prop', 'common.sh', 'deploy.sh', 'service.sh', 'post-fs-data.sh']


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build():
    for name, expected in PINS.items():
        if digest(ROOT / name) != expected:
            raise SystemExit('Unexpected binary or non-stock template: ' + name)
    ndk = Path(os.environ.get('ANDROID_NDK_HOME', '/opt/homebrew/share/android-ndk'))
    tool, = (ndk / 'toolchains/llvm/prebuilt').glob('*/bin/armv7a-linux-androideabi21-clang')
    with tempfile.TemporaryDirectory(dir=ROOT) as tmp:
        bridge = Path(tmp) / 'mtal_dvbapi_bridge'
        sp.run([tool, '-O2', '-Wall', '-Wextra', '-Werror', '-fPIE', '-pie',
                '-o', bridge, ROOT / 'bridge/mtal_dvbapi_bridge.c', '-ldl'], check=True)
        sp.run([tool.with_name('llvm-strip'), bridge], check=True)
        for binary in (bridge, ROOT / 'bin/oscam'):
            elf = binary.read_bytes()
            if (elf[:6] != b'\x7fELF\x01\x01' or elf[16:20] != b'\x03\0\x28\0'
                    or b'/system/bin/linker\0' not in elf or b'Android\0\x15\0\0\0' not in elf):
                raise SystemExit(f'Expected an ARMv7 Android API 21 PIE: {binary}')
        if any(token in bridge.read_bytes() for token in [b'cw=%', b'reader=%']):
            raise SystemExit('Unexpected sensitive log format')
        bridge.chmod(0o755)
        bridge.replace(ROOT / 'bin' / bridge.name)

    for name in RUNTIME:
        (MODULE / name).parent.mkdir(exist_ok=True)
        shutil.copyfile(ROOT / name, MODULE / name)
    manifest = ''.join(digest(MODULE / n) + '  ' + n + '\n' for n in sorted(FILES))
    (MODULE / 'payload.sha256').write_text(manifest)
    # Magisk deletes customize.sh after installation, so it is not in payload.sha256.
    names = sorted([*FILES, 'customize.sh', 'payload.sha256'])
    for n in names:
        if n.endswith('.sh'):
            sp.run(['sh', '-n', MODULE / n], check=True)
    with ZipFile(PACKAGE, 'w') as archive:
        for n in names:
            mode = 0o755 if n.startswith('bin/') or n in ('post-fs-data.sh', 'service.sh', 'customize.sh') else 0o644
            (MODULE / n).chmod(mode)
            info = ZipInfo(n, date_time=(2026, 12, 29, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | mode) << 16
            archive.writestr(info, (MODULE / n).read_bytes(), compress_type=ZIP_DEFLATED, compresslevel=9)
    with ZipFile(PACKAGE) as archive:
        if archive.testzip() is not None or archive.namelist() != names:
            raise SystemExit('ZIP integrity failure')
        for n in names:
            if archive.read(n) != (MODULE / n).read_bytes():
                raise SystemExit('Mismatched ZIP member: ' + n)
    checks = ''.join(digest(p) + '  ' + p.relative_to(ROOT).as_posix() + '\n'
                     for p in (PACKAGE, ROOT / 'bin/oscam', ROOT / 'bin/mtal_dvbapi_bridge', ROOT / 'bin/ctl.sh'))
    (ROOT / 'SHA256SUMS').write_text(checks)
    print(checks, end='')


if __name__ == '__main__':
    build()
