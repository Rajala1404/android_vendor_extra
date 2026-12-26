#!/bin/sh
#
# SPDX-License-Identifier: Apache-2.0
#
# Writes the resources with which Android starts more services in its system process:
# resources.sh FOLDER SERVICE...
#

mkdir -p "$1/values"
exec > "$1/values/config.xml"
shift

echo '<?xml version="1.0" encoding="utf-8"?>'
echo '<resources>'
echo '    <string-array name="config_deviceSpecificSystemServices" translatable="false">'
for service in "$@"; do
    echo "        <item>$service</item>"
done
echo '    </string-array>'
echo '</resources>'
