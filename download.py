#!/usr/bin/env python3
#
# SPDX-License-Identifier: Apache-2.0
#
"""Downloads the apps that are too big for this repo.

vendorsetup.sh runs this with every "source build/envsetup.sh". It does nothing
when all files are there. To update an app, change its URL and hash here.
"""

import hashlib
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent
GITHUB = 'https://github.com'

FILES = {
    # Magisk 31.1. Android 17 needs at least 31.0.
    'magisk/Magisk.apk': (
        f'{GITHUB}/topjohnwu/Magisk/releases/download/v31.1/Magisk-v31.1.apk',
        '89cefac0a318afa39fb3880c45c87b036c05bc1ebf02a7a715b7f8d7c26ac6e7',
    ),
}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open('rb') as file:
        while chunk := file.read(1 << 20):
            digest.update(chunk)
    return digest.hexdigest()


def download(path: Path, url: str, expected: str) -> None:
    print(f'vendor/extra: downloading {path.relative_to(ROOT)}', flush=True)
    part = path.with_name(path.name + '.part')
    with urllib.request.urlopen(url, timeout=60) as source:
        with part.open('wb') as target:
            while chunk := source.read(1 << 20):
                target.write(chunk)
    actual = sha256(part)
    if actual != expected:
        part.unlink()
        raise ValueError(f'{url} has the SHA-256 {actual}, expected {expected}')
    part.replace(path)


def main() -> None:
    failed = False
    for name, (url, expected) in FILES.items():
        path = ROOT / name
        if path.is_file() and sha256(path) == expected:
            continue
        try:
            download(path, url, expected)
        except (OSError, ValueError) as error:
            print(f'vendor/extra: {name}: {error}', file=sys.stderr)
            failed = True
    sys.exit(failed)


if __name__ == '__main__':
    main()
