# Mesa 26.3.2 Notes (Android PowerVR GE8320 Vulkan + Zink)

Base: `mesa-26.3.2`, cross-compiled with Android NDK r27c (API 35, `-fno-emulated-tls`, `-static-libstdc++`).

## Key Changes

1. **Android Vulkan (`vulkan.powervr.so`):**
   - `src/imagination/vulkan/pvr_physical_device.c`: enable `ANDROID_external_memory_android_hardware_buffer`, `ANDROID_native_buffer`, `sharedImage` under `#ifdef VK_USE_PLATFORM_ANDROID_KHR`; bypass `PVR_I_WANT_A_BROKEN_VULKAN_DRIVER` on Android.
   - `src/imagination/vulkan/pvr_formats.c`: external memory properties for `VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID`.
   - `src/imagination/vulkan/pvr_device.c`: import fd from `AHardwareBuffer_getNativeHandle` in `pvr_AllocateMemory`.
   - `src/imagination/vulkan/pvr_image.c`: `VkNativeBufferANDROID` (`ANB`) and deferred `AHB` initialization in `pvr_CreateImage` / `pvr_BindImageMemory2`.
   - `src/util/u_gralloc/u_gralloc_fallback.c`: set `DRM_FORMAT_MOD_LINEAR` instead of `DRM_FORMAT_MOD_INVALID`.
   - `src/imagination/vulkan/meson.build`: add `dep_libdrm` to `powervr_per_arch_libs`.
2. **Mesa Zink (`libgallium_dri.so` + `libEGL_mesa.so` + GLES):**
   - `src/egl/drivers/dri2/platform_android.c`: map DRM driver `"powervr"` -> `"zink"` automatically so `ro.hardware.egl=mesa` picks Zink without `MESA_LOADER_DRIVER_OVERRIDE`.
   - `src/gallium/auxiliary/util/u_tests.c`: use `"util/libsync.h"` instead of `<libsync.h>`.

## Related Files

- `mesa-26.3.2-ge8320.patch` — PowerVR GE8320 device/compiler patch (`BVNC 22.87.104.18`).
- `gralloc_dmabuf.c` — dma-buf gralloc shim used with `minigbm_gbm_mesa`.
