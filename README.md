# Extras for LineageOS builds

This repo adds Magisk, root for some apps without Magisk, microG, Android Auto,
KDE Connect, screenshots without limits, network shares (NFS), JetBrains Mono
and blob emojis to a LineageOS 24.0 build. LineageOS includes `vendor/extra` by
itself when the folder exists, so no other repo has to be changed or forked.
Everything becomes part of the normal images, which the build signs with its own
keys. A locked boot loader, the Updater and incremental OTAs keep working.

It is made for the Sony Xperia 1 VIII (pdx267) and for userdebug builds, the
default of LineageOS. On other devices, Magisk needs the partitions `init_boot`
and `metadata`, and NFS needs a kernel that LineageOS builds with Kleaf.

## Setup

Place this repo at `vendor/extra`, for example with a local manifest like
`.repo/local_manifests/extra.xml`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<manifest>
    <project name="Rajala1404/android_vendor_extra" path="vendor/extra"
             remote="github" revision="lineage-24.0" />
</manifest>
```

Android Auto needs a small app from the stock firmware. Extract it once:

```sh
cd vendor/extra
./extract-files.py /path/to/stock-ota.zip
```

Then build as usual. `build/envsetup.sh` downloads Magisk, microG and the fonts
from GitHub and KDE Connect from F-Droid, about 135 MB, and checks them against
the hashes in `download.py`. It only does this again when the versions there
change. If the build runs in a container without internet access, run
`vendor/extra/download.py` outside of it first.

All parts are on by default. To leave some out, create `vendor/extra/local.mk`
with one or more of these lines:

```make
EXTRA_MAGISK := false
EXTRA_ROOT_APPS :=
EXTRA_MICROG := false
EXTRA_ANDROID_AUTO := false
EXTRA_KDE_CONNECT := false
EXTRA_SCREENSHOTS := false
EXTRA_NFS := false
EXTRA_FONTS := false
```

This repo applies to every device that is built from the same source tree.

## Magisk

The build puts Magisk into the ramdisk of `init_boot` and signs the image like
all others. It takes the same steps as the Magisk app, which can only write an
unsigned image. The app is installed shortly after the first start. Restart the
phone once after that, because modules and Zygisk only work from then on.

Magisk does not ask when an app wants root, it refuses. Open the "Superuser" tab
of the Magisk app first, tap the plus sign and select the app.

To hide root from an app, turn on Zygisk in the settings of the Magisk app and
restart the phone. Then turn on "Enforce DenyList" and select the app under
"Configure DenyList". The home screen of the Magisk app tells whether Zygisk
really runs. The selected app finds neither `su` nor Magisk's files anymore. It
can still see that the Magisk app is installed and that the phone does not run
its stock firmware. The files that the build adds for Magisk are visible to all
apps too, so they are in one file with a neutral name,
`/product/etc/extra/tools.zip`.

Do not use "Install" for Magisk or "Uninstall Magisk" in the app. Both write an
unsigned image, which a locked boot loader refuses. New versions of Magisk come
with the build: change the version in `download.py` and install the new build,
which updates the app and its files at the first start.

If a module keeps Android from starting, Magisk switches all modules off after
two failed starts, or at once when you hold the volume down button while the
phone starts.

## Root for apps

Termux, Neo Backup and Droid-ify get root without Magisk, if they are installed.
They only have to run `su`. There is no question and no app to manage it, so
everything that runs in one of these apps can become root at any time.

The list is in `product.mk`. Each entry is the name of a package and the SHA-256
of its certificate, so no other app can pass itself off as this one. To add an
app, for example Material Files from F-Droid, write this into
`vendor/extra/local.mk`. With `:=` instead of `+=`, it replaces the list.
`apksigner verify --print-certs` from the Android SDK shows the certificate of
an APK:

```make
EXTRA_ROOT_APPS += \
    me.zhanghai.android.files:9c22a742fa200c85bafbc9924a02ddc8f3a0b975d4d7b5a8da21d7cf34ce2b20
```

Termux has to come from F-Droid. The APKs on GitHub are signed with a key that
everybody can download, so every app could be this Termux.

`su` sees the file system like the app that runs it, as in Magisk. With `su -mm`
it sees all of it, for example the data of all other apps. This shows which apps
get and use root, and the certificate of an app that does not match the list:

```sh
adb logcat -d -s extra_root RootApps
```

If Magisk is part of the build too, its `su` comes first. The one from here is
`/system/xbin/su`. When it works for your apps, set `EXTRA_MAGISK := false` and
uninstall the Magisk app like any other app. Its modules and Zygisk are gone
then. For root over USB, LineageOS has "Rooted debugging" in the developer
options.

A small program (`root/extra_root.cpp`) runs as root from the start and executes
the commands. When one of the apps starts, a service in Android's system process
tells it. The program then puts `su` into `/system/xbin`, but only in the view
of the file system that Android gives to this app. Other apps have their own and
do not find it.

This needs a userdebug build. The build does not allow such a process in `user`
builds and leaves it out there.

## microG

microG and its companion app take the place of the Google Play services and the
Play Store. LineageOS allows this for apps with microG's own signature, so the
build contains the official releases. It only stores their libraries and code
uncompressed, as Android wants it for preinstalled apps.

At first, microG does not contact Google. Push messages need "Google device
registration" and "Cloud Messaging" in the microG settings, which are both off.
"Self-Check" there shows whether everything is set up. Apps from the Play Store
are available in [Aurora Store](https://auroraoss.com).

## Android Auto

The build only contains Google's stub, like the stock firmware. The real app
replaces it as an update:

1. Turn on "Google device registration" and "Cloud Messaging" in the microG
   settings.
2. Update Android Auto in Aurora Store. Choose microG or root as the
   installation method there, so that the Play Store counts as the source.
3. Install Google Maps, which Android Auto insists on.
4. Connect the phone to the car and grant all permissions. If messages or music
   are missing in the car, also allow Android Auto to access notifications in
   the settings.

Android Auto also insists on Google's apps for the search and for speech, but
does not use anything from them. The build has empty placeholders for both. A
placeholder removes the real app if it is already installed, and the real app
cannot replace it. To use one of these apps, or to do without Google Maps,
change the list in `local.mk`. This one has all possible placeholders:

```make
EXTRA_ANDROID_AUTO_PLACEHOLDERS := Search Speech Maps
```

Android Auto hides apps from other sources than the Play Store until you allow
"Unknown sources" in its developer settings. The README of
[aa4mg](https://github.com/l0rdg3x/aa4mg), a module for the same purpose, has
more help for problems in the car.

Before you install a build without Android Auto, uninstall the updates of the
app. Otherwise Android may not start.

## KDE Connect

[KDE Connect](https://kdeconnect.kde.org) is preinstalled and may read the
clipboard in the background. What you copy on the phone arrives on the connected
computers by itself, without root and without granting anything over `adb`. The
build contains F-Droid's release, so F-Droid can also update it.

If KDE Connect comes from another source so far, for example the Play Store,
uninstall it before you install the build. It has another signature, so Android
would remove it together with its data. Pair the computers again after that.

Android shows a message when KDE Connect reads the clipboard. "Show clipboard
access" in the privacy settings turns these messages off. KDE Connect sends
copied passwords too, unless "Skip sensitive clipboard sync" is on in the
settings of its clipboard plugin.

Normally, Android only lets the app in front read the clipboard. A small service
in `kdeconnect/src` runs in Android's system process and answers one question
differently: whether KDE Connect has the permission to read the clipboard in the
background. Nothing changes for other apps. None of them can pass itself off as
KDE Connect, because Android only accepts updates with the same signature.

## Screenshots

Screenshots and recordings of the screen work in all apps, also in those that do
not allow them, and no app notices them. The Xposed modules Enable Screenshot
and CaptureSposed do the same. This part needs neither root nor Zygisk, and also
works in `user` builds.

- Apps can mark their windows as secure (`FLAG_SECURE`), and a screenshot leaves
  those out. Android has a switch that ignores this, but only follows it in
  builds for debugging. A small service turns it on in all builds.
- Since Android 14, an app can ask to be told of screenshots. The service puts a
  stand-in between the apps and Android's activity service, which drops this
  request and passes on all others.
- Since Android 15, an app can ask whether the screen is being recorded. The
  service keeps Android from watching for recordings, so the answer is always
  no.

Whatever sees the screen now also sees banking apps, password managers and the
PIN on the lock screen: recordings, a TV that shows the screen, and the previews
in the list of recent apps. To protect these windows again, run this. It works
at once, and the same with 1 undoes it:

```sh
adb shell settings put secure disable_secure_windows 0
```

Videos with copy protection stay black, because they have a protection of their
own. Some apps look for new pictures in the storage to notice screenshots. Only
taking away their permission for photos prevents that.

## NFS

The kernel gets the NFS client, and a service mounts the shares that are listed
in `/data/adb/nfs.conf`. Every line has the source, a name for the folder and,
if needed, mount options:

```
192.168.1.10:/export/media         media
[2001:db8::10]:/export/documents   documents  ro
nas.example.org:/export/music      music      vers=4.1
```

Copy the file to the phone and start the service once. After that, it starts
with the phone and notices when the file changes:

```sh
adb root
adb push nfs.conf /data/adb/nfs.conf
adb shell start nfs_shares
```

Apps find the shares in the folder `NFS` of the internal storage. The media
scanner skips it. `adb logcat -s nfs_shares` shows what the service does.

A share is only there while its server answers. It disappears about 10 seconds
after the phone has left the network, or within a minute when the server fails.
Apps that are using it get an error then instead of hanging. It comes back by
itself, at the next change of the network or after 5 minutes of use at the
latest. If the network is gone before the shares at shutdown, the phone waits
for 1.5 seconds at most and gives up what could not be saved.

Android accesses the files with user IDs that the server does not know, so it
should map all of them to the owner of the files. In `/etc/exports` on Linux:

```
/export/media  192.168.1.0/24(rw,all_squash,anonuid=1000,anongid=1000)
```

The versions 3 to 4.2 of NFS work. NFS neither encrypts nor asks for a password,
so only use it in your own network or through a VPN. The service looks for the
servers in every network, so choose addresses that do not exist elsewhere, for
example your own IPv6 prefix instead of `192.168.1.10`.

Android's requirements ask for a kernel without NFS. The phone does not check
that, but the build does. This part therefore switches off the check of the
kernel options with `PRODUCT_OTA_ENFORCE_VINTF_KERNEL_REQUIREMENTS`.

## Fonts

[JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) replaces Roboto and
Google Sans in the interface, in apps and on websites without a font of their
own. It is the default for normal text and for code. The emojis are blobs again,
from [blobmoji2](https://github.com/DavidBerdik/blobmoji2). Everything that
these fonts do not have looks as before, because the normal fonts stay behind
them. Apps that bring their own fonts or emojis are not affected.

All texts become about 25 % wider, so some labels do not fit anymore. A smaller
font size in the display settings helps. JetBrains Mono also turns combinations
like `->` and `!=` into one sign, in normal text as well.

`fonts/fonts.py` makes small changes to JetBrains Mono during the build. The
lines and the small letters get the height that they have in Roboto, because
layouts are made for that. The black and white ⚡ is removed, because Android
would show it instead of the emoji.

Android reads only one file with changes to its fonts, and LineageOS already has
one. The build therefore adds the fonts to that installed file, and to the older
list that browsers read, before it makes the images.

## If Android does not start

The build that was running before stays on the other slot, and the boot loader
goes back to it when the new one cannot start. If Android starts but does not
get further than its logo, install another build in the recovery with
`adb sideload`, for example one with a part switched off in `local.mk`.

## License

The files in this repo are under the Apache License 2.0. The apps and fonts are
not part of it: Magisk is under the GPL 3.0, microG under the Apache License
2.0, KDE Connect under the GPL 2.0 or 3.0, and both fonts under the SIL Open
Font License 1.1 (`fonts/OFL.txt`). Android Auto belongs to Google, so do not
publish builds that contain it.
