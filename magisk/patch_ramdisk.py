#!/usr/bin/env python3
#
# SPDX-License-Identifier: Apache-2.0
#
"""Puts Magisk into the ramdisk of init_boot.

Takes the same steps as boot_patch.sh, the script the Magisk app uses, with
Magisk's own magiskboot from the APK. The build signs the result.
"""

import argparse
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ABI = 'arm64-v8a'
HOST_ABI = 'x86_64'

STOCK = 0
PATCHED = 1


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apk', type=Path, required=True)
    parser.add_argument('--config', type=Path, required=True)
    parser.add_argument(
        '--overlay',
        type=Path,
        nargs='*',
        default=[],
        help='files for overlay.d: *.rc for init, anything else for Magisk',
    )
    parser.add_argument('--work-dir', type=Path, required=True)
    parser.add_argument('ramdisk', type=Path, help='compressed ramdisk')
    parser.add_argument('output', type=Path, help='uncompressed ramdisk')
    args = parser.parse_args()

    work = args.work_dir.resolve()
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)

    with zipfile.ZipFile(args.apk) as apk:
        for name, abi, lib in (
            ('magiskboot', HOST_ABI, 'libmagiskboot.so'),
            ('magiskinit', ABI, 'libmagiskinit.so'),
            ('magisk', ABI, 'libmagisk.so'),
            ('init-ld', ABI, 'libinit-ld.so'),
        ):
            (work / name).write_bytes(apk.read(f'lib/{abi}/{lib}'))
    (work / 'magiskboot').chmod(0o755)

    settings = dict(
        line.split('=', 1) for line in args.config.read_text().splitlines()
    )

    def magiskboot(*command: str, expected: int = 0) -> None:
        result = subprocess.run(
            ['./magiskboot', *command],
            cwd=work,
            env={**os.environ, **settings},
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors='replace',
        )
        if result.returncode != expected:
            sys.exit(
                f'magiskboot {" ".join(command)} returned '
                f'{result.returncode}:\n{result.stdout}'
            )

    magiskboot('decompress', str(args.ramdisk.resolve()), 'ramdisk.cpio')
    magiskboot('cpio', 'ramdisk.cpio', 'test', expected=STOCK)
    shutil.copy(work / 'ramdisk.cpio', work / 'ramdisk.cpio.orig')

    magiskboot('compress=xz', 'magisk', 'magisk.xz')
    magiskboot('compress=xz', 'init-ld', 'init-ld.xz')
    shutil.copy(args.config, work / 'config')

    overlay = []
    for file in args.overlay:
        shutil.copy(file, work / file.name)
        if file.suffix == '.rc':
            overlay.append(f'add 0644 overlay.d/{file.name} {file.name}')
        else:
            overlay.append(f'add 0755 overlay.d/sbin/{file.name} {file.name}')

    magiskboot(
        'cpio',
        'ramdisk.cpio',
        'add 0750 init magiskinit',
        'mkdir 0750 overlay.d',
        'mkdir 0750 overlay.d/sbin',
        'add 0644 overlay.d/sbin/magisk.xz magisk.xz',
        'add 0644 overlay.d/sbin/init-ld.xz init-ld.xz',
        *overlay,
        'patch',
        'backup ramdisk.cpio.orig',
        'mkdir 000 .backup',
        'add 000 .backup/.magisk config',
    )
    magiskboot('cpio', 'ramdisk.cpio', 'test', expected=PATCHED)

    shutil.copy(work / 'ramdisk.cpio', args.output)


if __name__ == '__main__':
    main()
