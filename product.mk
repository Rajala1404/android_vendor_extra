#
# SPDX-License-Identifier: Apache-2.0
#
# vendor/lineage/config/common.mk includes this file.

# Your own settings, for example "EXTRA_MAGISK := false"
-include vendor/extra/local.mk

EXTRA_MAGISK ?= true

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
