#
# SPDX-License-Identifier: Apache-2.0
#
# vendor/lineage/config/common.mk includes this file.

# Your own settings, for example "EXTRA_NFS := false"
-include vendor/extra/local.mk

EXTRA_MAGISK ?= true
EXTRA_MICROG ?= true
EXTRA_ANDROID_AUTO ?= true
EXTRA_KDE_CONNECT ?= true
EXTRA_SCREENSHOTS ?= true
EXTRA_NFS ?= true
EXTRA_FONTS ?= true

# Android Auto does not start without Google's apps for the search, for speech
# and for maps. These get an empty placeholder: Search, Speech, Maps. The real
# app cannot be installed on top of its placeholder.
EXTRA_ANDROID_AUTO_PLACEHOLDERS ?= Search Speech

define extra-require-file
$(if $(wildcard vendor/extra/$(1)),,\
  $(error vendor/extra/$(1) is missing, run vendor/extra/$(2)))
endef

ifeq ($(EXTRA_MAGISK),true)
$(call extra-require-file,magisk/Magisk.apk,download.py)
$(call soong_config_set_bool,extra,magisk,true)

PRODUCT_PACKAGES += \
    magisk_files

# Made by magisk/build/tasks/magisk.mk from the normal ramdisk
BOARD_PREBUILT_INIT_BOOT_IMAGE = \
    $(PRODUCT_OUT)/obj/PACKAGING/init_boot_magisk_intermediates/init_boot.img
endif

ifeq ($(EXTRA_MICROG),true)
$(call extra-require-file,microg/GmsCore.apk,download.py)
$(call extra-require-file,microg/FakeStore.apk,download.py)
$(call extra-require-file,microg/GsfProxy.apk,download.py)
$(call soong_config_set_bool,extra,microg,true)

PRODUCT_PACKAGES += \
    FakeStore \
    GmsCore \
    GsfProxy
endif

ifeq ($(EXTRA_ANDROID_AUTO),true)
$(call extra-require-file,stock/stock-vendor.mk,extract-files.py with the stock firmware)
$(call soong_config_set_bool,extra,android_auto,true)
$(call inherit-product, vendor/extra/stock/stock-vendor.mk)

PRODUCT_PACKAGES += \
    AndroidAutoFrameworkOverlay \
    $(addprefix AndroidAutoPlaceholder,$(EXTRA_ANDROID_AUTO_PLACEHOLDERS)) \
    privapp-permissions-com.google.android.projection.gearhead.xml
endif

ifeq ($(EXTRA_KDE_CONNECT),true)
$(call extra-require-file,kdeconnect/KdeConnect.apk,download.py)
$(call soong_config_set_bool,extra,kde_connect,true)

PRODUCT_PACKAGES += \
    KdeConnect \
    ExtraServicesFrameworkOverlay \
    extra_clipboard_access

# Runs in Android's system process, after Android's and LineageOS' own services
PRODUCT_SYSTEM_SERVER_JARS_EXTRA += system_ext:extra_clipboard_access
endif

ifeq ($(EXTRA_SCREENSHOTS),true)
$(call soong_config_set_bool,extra,screenshots,true)

PRODUCT_PACKAGES += \
    ExtraServicesFrameworkOverlay \
    extra_screenshots

PRODUCT_SYSTEM_SERVER_JARS_EXTRA += system_ext:extra_screenshots
endif

ifeq ($(EXTRA_NFS),true)
PRODUCT_PACKAGES += \
    NfsMediaProviderOverlay \
    nfs_shares

# Android's requirements ask for a kernel without NFS. The phone does not check
# that, but the build would stop, and it cannot make an exception for one option.
PRODUCT_OTA_ENFORCE_VINTF_KERNEL_REQUIREMENTS := false

SYSTEM_EXT_PRIVATE_SEPOLICY_DIRS += vendor/extra/nfs/sepolicy
endif

ifeq ($(EXTRA_FONTS),true)
$(call extra-require-file,fonts/JetBrainsMono.ttf,download.py)
$(call extra-require-file,fonts/JetBrainsMono-Italic.ttf,download.py)
$(call extra-require-file,fonts/Blobmoji.ttf,download.py)
$(call soong_config_set_bool,extra,fonts,true)

# fonts/build/tasks/fonts.mk makes them the default
PRODUCT_PACKAGES += \
    extra_Blobmoji \
    extra_JetBrainsMono \
    extra_JetBrainsMono-Italic
endif
