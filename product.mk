#
# SPDX-License-Identifier: Apache-2.0
#
# vendor/lineage/config/common.mk includes this file.

# Your own settings, for example "EXTRA_MAGISK := false"
-include vendor/extra/local.mk

EXTRA_MAGISK ?= true
EXTRA_MICROG ?= true
EXTRA_ANDROID_AUTO ?= true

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
