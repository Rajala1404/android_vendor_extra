#!/usr/bin/env python3
#
# SPDX-License-Identifier: Apache-2.0
#
"""Downloads the apps and fonts that are too big for this repo.

vendorsetup.sh runs this with every "source build/envsetup.sh". It does nothing
when all files are there. To update a file, change its URL and hash here.
"""

import hashlib
import sys
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent
GITHUB = 'https://github.com'
GITHUB_FILES = 'https://raw.githubusercontent.com'
F_DROID = 'https://f-droid.org'

# The addresses of each file, and its SHA-256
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
    # KDE Connect 1.37.6. F-Droid moves old versions to its archive.
    'kdeconnect/KdeConnect.apk': (
        f'{F_DROID}/repo/org.kde.kdeconnect_tp_13706.apk',
        f'{F_DROID}/archive/org.kde.kdeconnect_tp_13706.apk',
        'a92205901130f86ca66aaad1d01efe410f2b866282125a560ae2ea224c05df54',
    ),
    # JetBrains Mono 2.304
    'fonts/JetBrainsMono.ttf': (
        f'{GITHUB_FILES}/JetBrains/JetBrainsMono/v2.304/fonts/variable/'
        'JetBrainsMono%5Bwght%5D.ttf',
        '662a196d58f1183bf2d77428b6d5283fe3f45161ab021bea4036bc98e5cac016',
    ),
    'fonts/JetBrainsMono-Italic.ttf': (
        f'{GITHUB_FILES}/JetBrains/JetBrainsMono/v2.304/fonts/variable/'
        'JetBrainsMono-Italic%5Bwght%5D.ttf',
        'f115aaa12113718c02ce72864fe6823b87241bc23d3e44cf1220155f861063f2',
    ),
    # blobmoji2 18r2: the blobs, and Noto's current emojis for everything else
    'fonts/Blobmoji.ttf': (
        f'{GITHUB}/DavidBerdik/blobmoji2/releases/download/blobmoji-18r2/'
        'Noto-COLRv1.ttf',
        '16566e4ae79de86a6001ac7aaf90baeb9c7b9c2bb6fecd5ea17c5e103c364718',
    ),
}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open('rb') as file:
        while chunk := file.read(1 << 20):
            digest.update(chunk)
    return digest.hexdigest()


def open_first(urls: list[str]):
    for url in urls[:-1]:
        try:
            return urllib.request.urlopen(url, timeout=60)
        except urllib.error.HTTPError as error:
            if error.code != 404:
                raise
    return urllib.request.urlopen(urls[-1], timeout=60)


def download(path: Path, urls: list[str], expected: str) -> None:
    print(f'vendor/extra: downloading {path.relative_to(ROOT)}', flush=True)
    part = path.with_name(path.name + '.part')
    with open_first(urls) as source:
        url = source.url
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
    for name, (*urls, expected) in FILES.items():
        path = ROOT / name
        if path.is_file() and sha256(path) == expected:
            continue
        try:
            download(path, urls, expected)
        except (OSError, ValueError) as error:
            print(f'vendor/extra: {name}: {error}', file=sys.stderr)
            failed = True
    sys.exit(failed)


if __name__ == '__main__':
    main()
