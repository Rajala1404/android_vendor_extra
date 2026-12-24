#!/bin/sh
#
# SPDX-License-Identifier: Apache-2.0
#
# Writes the allowlist for a preinstalled app from its own manifest. Android does
# not boot when such an app asks for a privileged permission that is not listed.
#
# Usage: privapp_permissions.sh <aapt2> <apk>

set -e

aapt2=$1
apk=$2

package=$("$aapt2" dump packagename "$apk")
[ -n "$package" ]

echo '<?xml version="1.0" encoding="utf-8"?>'
echo '<permissions>'
echo "    <privapp-permissions package=\"$package\">"
"$aapt2" dump permissions "$apk" |
    sed -n "s|^uses-permission[^:]*: name='\([^']*\)'.*|        <permission name=\"\1\"/>|p" |
    LC_ALL=C sort -u
echo '    </privapp-permissions>'
echo '</permissions>'
