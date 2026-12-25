#!/system/bin/sh
#
# SPDX-License-Identifier: Apache-2.0
#
# Magisk needs its tools in /data/adb/magisk and only accepts its app from
# /data/app. This sets up both like the app does it, in the version of the build.

# Magisk's app under another name, because every app can see this file
src=/product/etc/extra/tools.zip
dst=/data/adb/magisk
app=com.topjohnwu.magisk

version=$(unzip -p $src assets/util_functions.sh | sed -n 's/^MAGISK_VER_CODE=//p')
[ -n "$version" ] || exit 1

# Unpacks into a new file, because the old one may be in use
unpack() {
    unzip -p $src "$1" > "$dst/$2.new" && chmod 755 "$dst/$2.new" &&
        mv "$dst/$2.new" "$dst/$2"
}

if ! unzip -p $src assets/util_functions.sh | cmp -s - $dst/util_functions.sh; then
    log -t magisk_setup "Installing the tools of Magisk $version"
    mkdir -p -m 700 /data/adb
    mkdir -p -m 755 $dst
    for tool in bootctl busybox init-ld magisk magiskboot magiskinit magiskpolicy; do
        unpack lib/arm64-v8a/lib$tool.so $tool || exit 1
    done
    # The last one comes last, because it tells that all others are there
    for script in addon.d.sh boot_patch.sh util_functions.sh; do
        unpack assets/$script $script || exit 1
    done
fi

# Once for every version, so that the app stays away when it was uninstalled
if [ "$(cat $dst/.app_installed 2>/dev/null)" != "$version" ]; then
    installed=$(pm list packages --show-versioncode $app |
        sed -n "s/^package:$app versionCode://p")
    if [ "${installed:-0}" -ge "$version" ] ||
        pm install -r $src; then
        echo "$version" > $dst/.app_installed
    fi
fi
