#
# SPDX-License-Identifier: Apache-2.0
#

ifeq ($(EXTRA_FONTS),true)
# Android reads only one customization of its fonts, LineageOS already has one,
# and two modules cannot install the same file. So this changes the installed
# files, after the build has installed them and before it makes the images.
extra_fonts_tool := $(HOST_OUT_EXECUTABLES)/extra_fonts
extra_fonts_intermediates := $(call intermediates-dir-for,PACKAGING,extra_fonts)

# For the interface and apps
extra_fonts_stamp := $(extra_fonts_intermediates)/customize.stamp
$(extra_fonts_stamp): $(extra_fonts_tool) \
    packages/overlays/Lineage/fonts/etc/fonts_customization.xml \
    $(TARGET_OUT_PRODUCT)/etc/fonts_customization.xml
	@echo "Adding fonts: $(word 3,$^)"
	$(hide) $< customize $(word 2,$^) $(word 3,$^)
	$(hide) mkdir -p $(dir $@)
	$(hide) touch $@

$(INSTALLED_FILES_FILE_PRODUCT): $(extra_fonts_stamp)
$(INSTALLED_PRODUCTIMAGE_TARGET): $(extra_fonts_stamp)
$(BUILT_TARGET_FILES_DIR): $(extra_fonts_stamp)

# For browsers
extra_fonts_stamp := $(extra_fonts_intermediates)/legacy.stamp
$(extra_fonts_stamp): $(extra_fonts_tool) \
    frameworks/base/data/fonts/fonts.xml \
    $(TARGET_OUT)/etc/fonts.xml
	@echo "Adding fonts: $(word 3,$^)"
	$(hide) $< legacy $(word 2,$^) $(word 3,$^)
	$(hide) mkdir -p $(dir $@)
	$(hide) touch $@

$(INSTALLED_FILES_FILE): $(extra_fonts_stamp)
$(BUILT_SYSTEMIMAGE): $(extra_fonts_stamp)
$(BUILT_TARGET_FILES_DIR): $(extra_fonts_stamp)

extra_fonts_tool :=
extra_fonts_intermediates :=
extra_fonts_stamp :=
endif # EXTRA_FONTS
