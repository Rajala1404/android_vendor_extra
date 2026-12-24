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
    # microG 0.3.19
    'microg/GmsCore.apk': (
        f'{GITHUB}/microg/GmsCore/releases/download/v0.3.19.252432/'
        'com.google.android.gms-252432038.apk',
        '9538d04e2a9dec0d4bc6bf1fdc6f10fa1d538633b5c2bef828f4225ab3fe2390',
    ),
    'microg/FakeStore.apk': (
        f'{GITHUB}/microg/GmsCore/releases/download/v0.3.19.252432/'
        'com.android.vending-85222538.apk',
        '8d4cd000ea32321e6a26f5aa81781d38f9a245420a46061122564b7d284fc82e',
    ),
    'microg/GsfProxy.apk': (
        f'{GITHUB}/microg/GsfProxy/releases/download/v0.1.0/GsfProxy.apk',
        '86891b174301f06a1c84187b545a0a2a57044c6b768f3e84e865908743349692',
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
