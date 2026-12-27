# LineageOS 24.0 (Android 17) Bring-Up Handoff — Xiaomi Redmi 9A (`dandelion`)

Краткая сводка для следующего агента: что сейчас запущено на телефоне, какие патчи внесены в исходники, что собрано и задеплоено в `/vendor`, и какие ограничения/проверки важны.

---

## 1. Текущее состояние устройства (`dandelion01`)

- **ОС:** LineageOS `24.0-20261217-UNOFFICIAL-loluser` (`Android 17`, `Xiaomi Redmi 9A`, `dandelion`)
- **Ядро:** Mainline Linux `7.3.8-userxd+` (`#24 SMP PREEMPT Fri Dec 18 14:47:30 +04 2026`, `aarch64`), загружается через U-Boot (`/cache/lineage24/Image`, `/cache/lineage24/dandelion-android.dtb`)
  - Дисплей: `mediatek-drm` (`card0`, DSI `720x1600`, `mtk_disp_ovl.c`: добавлены `DRM_FORMAT_RGBX8888` и `DRM_FORMAT_RGBA8888`; `mtk_drm_drv.c`: для `mt6765_mmsys_driver_data` заданы `.min_width = 1, .min_height = 1` — убрана ошибка `drmhwc : could not create drm fb -22` на слоях 48/56 px)
  - GPU: `powervr 13000000.gpu` (`PowerVR Rogue GE8320`, `BVNC 22.87.104.18`, firmware `powervr/rogue_22.87.104.18_v1.fw`, `450 MHz @ 900 mV`, `slc_bypass=1`, `mmu_slc_bypass=1`)
  - SELinux: `Permissive` (`androidboot.selinux=permissive enforcing=0`)
  - Rooted debugging (`adb root`) включён.
- **CPU / Память:**
  - `policy0` (little): `schedutil`, max `2300000` (`2.3 GHz`)
  - `policy4` (big): `schedutil`, max `1800000` (`1.8 GHz`)
  - ZRAM: `/dev/block/zram0` = `1344392` KiB (`~1.2G`), `persist.vendor.zram.size=75p`
- **Графический стек (активен и проверен):**
  - **Vulkan:** открытый Mesa `vulkan.powervr.so` (`Vulkan 1.2.363`, `PowerVR Rogue GE8320 (0x22104018)`, `Mesa 26.3.2`)
  - **OpenGL ES / EGL:** **Mesa Zink** поверх `vulkan.powervr.so` (`GLES: Mesa, zink Vulkan 1.2(PowerVR Rogue GE8320 (IMAGINATION_OPEN_SOURCE_MESA)), OpenGL ES 3.1 Mesa 26.3.2`)
  - **HWUI / SurfaceFlinger:** `ro.hardware.egl=mesa`, `persist.graphics.egl=mesa`, `ro.hardware.vulkan=powervr`, `debug.hwui.renderer=skiagl`, `ro.hardware.gralloc=minigbm_gbm_mesa`

> [!CAUTION]
> **Жёсткие ограничения разделов:**
> - **НИКОГДА не трогать `/dev/block/by-name/recovery` (`mmcblk0p2`, OrangeFox Recovery).**
> - `/dev/block/mmcblk0p33` (`boot`) и `/dev/block/mmcblk0p38` (`system`) защищены от записи в обычной загрузке Android (менять только из Recovery).
> - `/vendor` (`mmcblk0p7`) можно перемонтировать в `rw` прямо в живом Android через `adb root` + `mount -o rw,remount /vendor`.

---

## 2. Почему перешли с `ANGLE` на `Mesa Zink`

- Стек **`ANGLE` (`vulkan.powervr.so`)** под Android UI (`SurfaceFlinger` / `SystemUI` / `Settings`) регулярно ловил `Guilty lockup`, `Page fault` и `powervr 13000000.gpu: Job timeout`, из-за чего пропадали символы шрифтов, появлялись чёрные полосы и зависал GPU.
- **`SkiaVk` (`debug.hwui.renderer=skiavk`)** также ловил `Page fault occurred, fault address=0`.
- Переключение на собственную сборку **Mesa `Zink`** (`ro.hardware.egl=mesa` + `persist.graphics.egl=mesa` + `ro.gfx.angle.supported=false`) решило несовместимость ANGLE, а финальную стабильность без визуальных артефактов на **MT6762G GE8320** обеспечили ядерные патчи (`kernel/linux-mt6765-haretic/drivers/gpu/drm/imagination/`):
  1. **Стабильная рабочая точка `450 MHz @ 900 mV` (`449 MHz` по факту)** вместо разгона `650/520 MHz` (`mt6762g-xiaomi-dandelion.dts` + `powervr.core_clk_mhz=450 powervr.core_mv=900`), убравшего зависания GPU при нагрузке.
  2. **Аппаратный обход System Level Cache (`SLC bypass`):** `ROGUE_CR_SLC_CTRL_BYPASS = ROGUE_CR_SLC_CTRL_BYPASS_ALL_EN` в `pvr_fw_startstop.c` (`powervr.slc_bypass=1`) и `slc_bypass = true` в MMU (`pvr_mmu.c`, `powervr.mmu_slc_bypass=1`) с автоопределением `"mediatek,mt6765-gpu"`.
  3. **Синхронный сброс MMU и барьеры памяти:** `pvr_mmu_flush_exec(pvr_dev, true)` в `pvr_job.c` (вместо асинхронного `false`), принудительный `PVR_MMU_SYNC_LEVEL_2_FLAGS` в `pvr_mmu.c` и `wmb()` в `pvr_vm_mips.c` — полностью убрали динамические page fault'ы (`0x8001c...`, `0xda00...`) в UI.
  4. **Отвергнутые эксперименты (НЕ включать):** `powervr.fw_dm_overlap_disable=1` (вызывал лавину page fault'ов на `0x8000220540` и порчу UI), `debug.sf.latch_unsignaled=1` / `debug.sf.disable_backpressure=1` (вызывали чёрные блоки при пропуске синхронизации кадров), `powervr.active_pm_ms=1000` (без 50 мс PM-сброса учащались `Guilty lockup`, медиана в Settings проседала до `300 ms`) и `ro.vendor.hwc.use_overlay_planes=true` (при скролле вызывал page fault'ы на `0x8000c...`).
  5. **Почему остаются микролаги (для следующей доводки):**
     - `SurfaceFlinger` всё ещё композитит многослойные сцены через `CLIENT` (Zink), а `RenderThread` ждёт буферы (`DequeueBufferDuration` 38–158 мс в `framestats`) и синхронный `pvr_mmu_flush_exec`.
     - `LPDDR4X` **не** заперта на `1534 MT/s`: по `devmem` `DVFSRC_BASIC_CONTROL (0x10012000) = 0x8` (`DVFSRC_EN=0`, `LEVEL=0`), 4-поточное чтение показало `7.22 GB/s` (выше теоретического потолка `1534 MT/s` = `6.14 GB/s`), а стоковый `dmesg.txt` показывает `ddr=[3][3200]` (`__spmfw_idx 0x1`). LK оставляет память на быстрой частоте (`2392–3200 MT/s`). Не работает именно динамический скейлинг DVFSRC: `mediatek,mt6765-dvfsrc-dram` + `&spm_sleep` (`mediatek,spmfw-idx = <1>`) дал `-ETIMEDOUT (-110)`, и даже сток 4.19 писал `mtk-dvfsrc: spm init fails: -2`.

---

## 3. Что изменено в исходниках Mesa `26.3.2`

Дерево Mesa находится в `/home/userxd/redmi-main/references/mesa/mesa-26.3.2`.

1. **Android Vulkan support для `powervr` (`libvulkan_powervr_mesa.so`):**
   - `src/imagination/vulkan/pvr_physical_device.c`: включены `ANDROID_external_memory_android_hardware_buffer`, `ANDROID_native_buffer`, `sharedImage` под `#ifdef VK_USE_PLATFORM_ANDROID_KHR`; снят блок `PVR_I_WANT_A_BROKEN_VULKAN_DRIVER` под `#if !DETECT_OS_ANDROID`.
   - `src/imagination/vulkan/pvr_formats.c`: добавлены свойства external memory для `VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID`.
   - `src/imagination/vulkan/pvr_device.c`: добавлен импорт fd из `AHardwareBuffer_getNativeHandle` в `pvr_AllocateMemory`.
   - `src/imagination/vulkan/pvr_image.c`: добавлена обработка `VkNativeBufferANDROID` (`ANB`) и отложенной инициализации `AHB` в `pvr_CreateImage` / `pvr_BindImageMemory2`.
   - `src/util/u_gralloc/u_gralloc_fallback.c`: выставляется `DRM_FORMAT_MOD_LINEAR` вместо `DRM_FORMAT_MOD_INVALID`.
   - `src/imagination/vulkan/meson.build`: добавлена зависимость `dep_libdrm` в `powervr_per_arch_libs`.

2. **Mesa Zink (`libgallium_dri.so` + `libEGL_mesa.so` + GLES):**
   - `src/egl/drivers/dri2/platform_android.c` (строки ~1017–1024): если ядерный DRM-драйвер определяется как `"powervr"`, автоматически подставляется `"zink"` (`dri2_dpy->driver_name = strdup("zink")`), чтобы `ro.hardware.egl=mesa` поднимал Zink без `MESA_LOADER_DRIVER_OVERRIDE`.
   - `src/gallium/auxiliary/util/u_tests.c` (строка 527): `#include <libsync.h>` заменён на `#include "util/libsync.h"` (обёртка Mesa над `<android/sync.h>`).

---

## 4. Тулчейн, сборочные директории и артефакты

- **NDK:** `/home/userxd/redmi-main/tools/android-ndk-r27c` (cross-file: `/home/userxd/redmi-main/lineage24/ndk_pc/android-aarch64.cross`, API 35, `-fno-emulated-tls`, `-static-libstdc++`)
- **Host Mesa codegen tools:**
  - `/home/userxd/redmi-main/out/mesa-clc-host/src/compiler/spirv/vtn_bindgen2`
  - `/home/userxd/redmi-main/out/mesa-pco-host/src/imagination/pco/uscgen/pco_clc`
  - `/home/userxd/redmi-main/out/mesa-pco-host/src/imagination/pdsc/pdsc_precomp`
  - `/home/userxd/redmi-main/lineage24/ndk_pc/mesa_clc` (wrapper на `clang --target=spirv64-unknown-unknown` + `spirv-link`)
  - Симлинки на всё собраны в `/home/userxd/redmi-main/lineage24/ndk_bin/`.
- **Актуальная сборка Mesa (Zink + PowerVR Vulkan):**
  - Build dir: `/home/userxd/redmi-main/out/mesa-zink-android` (пересобирается командой `ninja -C /home/userxd/redmi-main/out/mesa-zink-android -j$(nproc)`).
- **Готовые бинарники, образы и тесты в `/home/userxd/redmi-main/`:**
  - `/cache/lineage24/Image`, `/cache/lineage24/dandelion-android.dtb`, `/cache/lineage24/ramdisk-lineage24.cpio.gz` — активные образы LineageOS 24, загружаемые U-Boot (`Linux 7.3.8-userxd+ #23`, `mt6762g-xiaomi-dandelion-android.dtb`)
  - `lineage24/mesa/vulkan.powervr.so` -> `/vendor/lib64/hw/vulkan.powervr.so` (`SONAME: vulkan.powervr.so`)
  - `lineage24/mesa/libgallium_dri.so` -> `/vendor/lib64/libgallium_dri.so`
  - `lineage24/mesa/libEGL_mesa.so` -> `/vendor/lib64/egl/libEGL_mesa.so`
  - `lineage24/mesa/libGLESv1_CM_mesa.so` -> `/vendor/lib64/egl/libGLESv1_CM_mesa.so`
  - `lineage24/mesa/libGLESv2_mesa.so` -> `/vendor/lib64/egl/libGLESv2_mesa.so`
  - `lineage24/tests/vk_tri_test.c` / `lineage24/tests/vk_tri_test` — standalone-тест (Vulkan RenderPass Draw + AHB + Compute)

---

## 5. Изменения на самом телефоне (`/vendor` и пакеты)

- `/vendor/build.prop`:
  - `ro.hardware.egl=mesa`
  - `persist.graphics.egl=mesa`
  - `ro.gfx.angle.supported=false` (и удалён `debug.angle.backend=vulkan`)
  - `ro.hardware.vulkan=powervr`
  - `debug.hwui.renderer=skiagl`
  - `ro.hardware.gralloc=minigbm_gbm_mesa`
  - `vendor.hwc.drm.device=/dev/dri/card0`
  - `persist.vendor.zram.size=75p`
  - `ro.surface_flinger.supports_background_blur=0`, `persist.sys.sf.disable_blurs=1`, `ro.surface_flinger.use_content_detection_for_refresh_rate=false`, `ro.sys.fw.bg_apps_limit=16`, кэши HWUI (`ro.hwui.*_cache_size`: `48/32/4/16/1/4`).
- `/vendor/bin/dandelion-hw-init.sh` (вызывается из `/vendor/etc/init/dandelion-hw.rc`): активирует `android.hardware.health-service.dandelion`, настраивает ALSA-микшер, грузит Wi-Fi (`wmt`/`gen4m`), останавливает неиспользуемые `cameraserver` / `vendor.camera.provider-*`, настраивает `schedutil` (`rate_limit_us=500`, `down_rate_limit_us=10000` для `policy0`/`policy4`), `mmcblk0` (`mq-deadline`, `read_ahead_kb=256`, `add_random=0`, `iostats=0`), VM (`vm.swappiness=120`, `vm.vfs_cache_pressure=50`, `dirty_background_ratio=5`, `dirty_ratio=15`, `watermark_scale_factor=125`) и асинхронно выставляет `wm disable-blur 1`.
- Анимации UI переведены на `0.5x`, `disable_window_blurs=1`.
- Дополнительно отключены 15 фоновых системных пакетов (`pm disable-user --user 0`: `seedvault`, `adservices.api`, `rkpdapp`, `ondevicepersonalization.services`, `healthconnect.controller`, `printspooler`, `dynsystem`, `managedprovisioning`, `statementservice`, `org.lineageos.updater`, `wallpaper.livepicker`, `wallpaperbackup`, `bookmarkprovider`, `camera2`, `simappdialog`).
- Скрипт `opt.sh` и бэкапы `/data/local/tmp/build.prop.bak`, `/data/local/tmp/dandelion-hw-init.sh.bak` сохранены для воспроизводимости.
- `/vendor/etc/permissions/android.hardware.vulkan.{compute-0,level-1,version-1_2}.xml`
- `/vendor/lib64/` доложены `libui.so` и недостающие graphics HIDL/AIDL `.so` из `lineage24/apex/v3dv_unpacked/lib64/`.
- Бэкап исходных KonstaKANG EGL/DRI `.so` на телефоне лежит в `/data/local/tmp/egl_bak/`.
- `com.android.launcher3` включён (`pm enable com.android.launcher3`); из системных также были отключены `org.lineageos.setupwizard`, `com.android.virtualization.terminal`, `com.android.nfc`.

---

## 6. Проверки (финальное состояние)

- `SurfaceFlinger`: `GLES: Mesa, zink Vulkan 1.2(PowerVR Rogue GE8320 (IMAGINATION_OPEN_SOURCE_MESA)), OpenGL ES 3.1 Mesa 26.3.2`
- `dmesg` на чистой загрузке: `0` ошибок PowerVR; `[drm] SLC bypass enabled`, `[drm] MMU page SLC bypass enabled`, `449 MHz` (`900000 uV`).
- `/data/local/tmp/vk_tri_test` (20 прогонов подряд): `R1..R20 ALL DONE`, **0** ошибок/сбросов PowerVR в `dmesg`.
- UI-навигация (Home, Quick Settings, Settings, App Info, Recents) + 30 с простоя: скриншоты `dumps/s_final_{home,qs,settings,apps,idle}.png` без единого визуального артефакта; всего 5 коротких строк `Guilty/Innocent lockup` (`fault address=0`) при раннем старте Home/QS (`~85–90 с`), далее `0` ошибок в Settings и простое; `GPU missed frame count` увеличился лишь с `200` до `201`.
