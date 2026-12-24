#!/usr/bin/env -S PYTHONPATH=../../tools/extract-utils python3
#
# SPDX-License-Identifier: Apache-2.0
#
# Takes Google's stub of Android Auto from the stock firmware, like the
# extract-files.py of a device tree: ./extract-files.py <OTA or folder>

from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)

module = ExtractUtilsModule(
    'stock',
    'extra',
    device_rel_path='vendor/extra',
)

if __name__ == '__main__':
    utils = ExtractUtils.device(module)
    utils.run()
