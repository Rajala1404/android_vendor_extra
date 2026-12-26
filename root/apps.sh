#!/bin/sh
#
# SPDX-License-Identifier: Apache-2.0
#
# Writes the apps of EXTRA_ROOT_APPS as a Java class: apps.sh APP...
#

echo 'package extra.root;'
echo
echo 'final class Apps {'
echo '    static final String[] LIST = {'
for app in "$@"; do
    if ! echo "$app" | grep -Eq '^[A-Za-z0-9_.]+:[0-9a-f]{64}(,[0-9a-f]{64})*$'; then
        echo "EXTRA_ROOT_APPS: \"$app\" is not <package>:<SHA-256 of its certificate>" >&2
        exit 1
    fi
    echo "        \"$app\","
done
echo '    };'
echo '}'
