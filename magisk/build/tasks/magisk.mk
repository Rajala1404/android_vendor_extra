#
# SPDX-License-Identifier: Apache-2.0
#

ifeq ($(EXTRA_MAGISK),true)

magisk_overlay := $(addprefix vendor/extra/magisk/,magisk_setup.rc magisk_setup.sh)

# The normal ramdisk plus Magisk. The build signs this image and takes it for
# the OTA, because it is set as BOARD_PREBUILT_INIT_BOOT_IMAGE in product.mk.
$(BOARD_PREBUILT_INIT_BOOT_IMAGE): PRIVATE_APK := vendor/extra/magisk/Magisk.apk
$(BOARD_PREBUILT_INIT_BOOT_IMAGE): PRIVATE_CONFIG := vendor/extra/magisk/config
$(BOARD_PREBUILT_INIT_BOOT_IMAGE): PRIVATE_OVERLAY := $(magisk_overlay)
$(BOARD_PREBUILT_INIT_BOOT_IMAGE): PRIVATE_SCRIPT := vendor/extra/magisk/patch_ramdisk.py
$(BOARD_PREBUILT_INIT_BOOT_IMAGE): \
    $(INSTALLED_RAMDISK_TARGET) \
    $(MKBOOTIMG) \
    $(magisk_overlay) \
    vendor/extra/magisk/Magisk.apk \
    vendor/extra/magisk/config \
    vendor/extra/magisk/patch_ramdisk.py \
    | $(COMPRESSION_COMMAND_DEPS)
	$(call pretty,"Target init_boot image with Magisk: $@")
	$(hide) mkdir -p $(dir $@)
	$(hide) python3 $(PRIVATE_SCRIPT) \
	    --apk $(PRIVATE_APK) \
	    --config $(PRIVATE_CONFIG) \
	    --overlay $(PRIVATE_OVERLAY) \
	    --work-dir $(dir $@)work \
	    $(INSTALLED_RAMDISK_TARGET) $(dir $@)ramdisk.cpio
	$(hide) $(COMPRESSION_COMMAND) < $(dir $@)ramdisk.cpio > $(dir $@)ramdisk.img
	$(hide) $(MKBOOTIMG) --ramdisk $(dir $@)ramdisk.img \
	    $(INTERNAL_MKBOOTIMG_VERSION_ARGS) $(BOARD_MKBOOTIMG_INIT_ARGS) \
	    --output $@
	$(call assert-max-image-size,$@,$(BOARD_INIT_BOOT_IMAGE_PARTITION_SIZE))

# When it does not build init_boot itself, the build also puts the ramdisk into
# boot.img, where it does not belong on a device with init_boot.
INTERNAL_BOOTIMAGE_ARGS := \
    $(subst --ramdisk $(INSTALLED_RAMDISK_TARGET),,$(INTERNAL_BOOTIMAGE_ARGS))

endif # EXTRA_MAGISK
