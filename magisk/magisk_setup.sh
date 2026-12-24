#!/system/bin/sh
#
# SPDX-License-Identifier: Apache-2.0
#
# Magisk needs its tools in /data/adb/magisk and only accepts its app from
# /data/app. This sets up both like the app does it, in the version of the build.

src=/product/etc/magisk
dst=/data/adb/magisk
app=com.topjohnwu.magisk

version=$(sed -n 's/^MAGISK_VER_CODE=//p' $src/util_functions.sh)
[ -n "$version" ] || exit 1

if ! cmp -s $src/util_functions.sh $dst/util_functions.sh; then
    log -t magisk_setup "Installing the tools of Magisk $version"
    mkdir -p -m 700 /data/adb
    mkdir -p -m 755 $dst
    for file in $src/*; do
        case $file in
            *.apk | */util_functions.sh) ;;
            *) cp "$file" $dst/ || exit 1 ;;
        esac
    done
    # Comes last, because it tells that all others are there
    cp $src/util_functions.sh $dst/ || exit 1
    chmod 755 $dst/*
fi

# Once for every version, so that the app stays away when it was uninstalled
if [ "$(cat $dst/.app_installed 2>/dev/null)" != "$version" ]; then
    installed=$(pm list packages --show-versioncode $app |
        sed -n "s/^package:$app versionCode://p")
    if [ "${installed:-0}" -ge "$version" ] ||
        pm install -r $src/Magisk.apk; then
        echo "$version" > $dst/.app_installed
    fi
fi
