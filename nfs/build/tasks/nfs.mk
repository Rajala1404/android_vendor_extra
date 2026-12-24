#
# SPDX-License-Identifier: Apache-2.0
#

ifeq ($(EXTRA_NFS),true)

# Bazel takes the fragment from this repo as if it was one of its own, so that
# nothing has to be placed in the kernel's folder.
KERNEL_BAZEL_FLAGS += \
    --inject_repository=extra_nfs=$(abspath vendor/extra/nfs/kernel) \
    --defconfig_fragment=@extra_nfs//:nfs_defconfig

# The build does not know when the kernel is out of date
$(TARGET_PREBUILT_INT_KERNEL): vendor/extra/nfs/kernel/nfs_defconfig

endif # EXTRA_NFS
