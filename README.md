# Android 17 / LineageOS 24.0 (Mainline Linux 7.3.8) for Xiaomi Redmi 9A (`dandelion`)

Bring-up configs, kernel patches, Mesa Vulkan/Zink notes, optimization script, standalone GPU tests, and verification screenshots for **LineageOS 24.0 (Android 17)** running on **mainline Linux `7.3.8`** on **Xiaomi Redmi 9A (`dandelion`, MediaTek MT6762G / Helio G25, 2 GB LPDDR4X, 32 GB eMMC)**.

Uses **KonstaKANG RPi4 LineageOS 24.0** userspace adapted to `dandelion` with open-source **PowerVR GE8320 Vulkan + Mesa 26.3.2 Zink**.

Related repositories:
- Kernel patchset: [`meowchik69/linux-dandelion-mainline`](https://github.com/meowchik69/linux-dandelion-mainline)
- Bootloader (U-Boot + uniLoader + UEFI): [`meowchik69/u-boot-dandelion`](https://github.com/meowchik69/u-boot-dandelion)
- Arch Linux ARM: [`meowchik69/archlinuxarm-dandelion`](https://github.com/meowchik69/archlinuxarm-dandelion)

## Hardware Support Status

| Component | Status | Notes |
| --- | --- | --- |
| **Boot (U-Boot / eMMC)** | Working | Boots from `/cache/lineage24/{Image,dandelion-android.dtb,ramdisk-lineage24.cpio.gz}` |
| **Display (`mediatek-drm`)** | Working | DSI `720x1600@60Hz`, `mtk_disp_ovl.c` adds `RGBX8888`/`RGBA8888`, `mtk_drm_drv.c` sets `min_width=1, min_height=1` (fixes `drmhwc` `-22` on 48/56 px bars) |
| **Touchscreen (`NT36525B`)** | Working | Custom SPI driver `novatek-nt36525-spi.c` |
| **GPU (`PowerVR GE8320`)** | Working | Open-source `drm/imagination` (`450 MHz @ 900 mV` + `slc_bypass=1` + `mmu_slc_bypass=1` + sync MMU flush + `wmb()`) + **Mesa 26.3.2 Zink + Vulkan 1.2** (`vk_tri_test` 20/20 pass, clean UI) |
| **Wi-Fi (`MT6765 CONNSYS`)** | Working | `wlan0` + Android `WifiService` |
| **Audio (`MT6765 + MT6357`)** | Working | Speaker (GPIO 153 amp), Headphones, Mic |
| **Battery (`mt6357-battery`)** | Working | Real percentage, voltage, temp, charging status via patched `android.hardware.health-service.dandelion` |
| **CPU / ZRAM** | Working | `policy0` 900–2300 MHz, `policy4` 400–1800 MHz (`schedutil 500/10000 us`), `75%` ZRAM (~1.3 GB) |
| **ADB / Root** | Working | `musb-hdrc.0`, `ro.adb.secure=0`, SELinux `permissive` |
| **LPDDR4X (`2392–3200 MT/s`)** | Partial | Bootloader (LK) leaves DRAM fast (`DVFSRC_EN=0`, measured `7.22 GB/s` 4-thread read vs `6.14 GB/s` ceiling of `1534 MT/s`; stock logs `ddr=[3][3200]`). Dynamic DVFSRC scaling does not work (`mtk-dvfsrc-dram` timed out `-110`) |
| **Cameras / Sensors / Flashlight** | Not working | Camera services stopped in `dandelion-hw-init.sh` to save RAM |
| **Bluetooth / Cellular (MD1)** | Not working | Not enabled |

## Critical GPU Stability Rules (Do NOT Violate)

- **Required kernel cmdline params:**
  `powervr.exp_hw_support=1 powervr.core_clk_mhz=450 powervr.core_mv=900 powervr.slc_bypass=1 powervr.mmu_slc_bypass=1`
- **Required EGL/Vulkan props (`/vendor/build.prop`):**
  ```prop
  ro.hardware.egl=mesa
  persist.graphics.egl=mesa
  ro.gfx.angle.supported=false
  ro.hardware.vulkan=powervr
  debug.hwui.renderer=skiagl
  ro.hardware.gralloc=minigbm_gbm_mesa
  vendor.hwc.drm.device=/dev/dri/card0
  ```
- **Rejected experiments (DO NOT enable):**
  - `powervr.core_clk_mhz=650` or `520` @ `900 mV` -> `Guilty lockup`
  - `powervr.fw_dm_overlap_disable=1` -> `0x8000220540` page-fault storm
  - `powervr.active_pm_ms=1000` -> frequent `Guilty lockup` regressions during scroll
  - `debug.sf.latch_unsignaled=1`, `debug.sf.disable_backpressure=1` -> black tile tearing
  - `ro.vendor.hwc.use_overlay_planes=true` -> `0x8000c...` page faults

## Optimizations for 2 GB RAM

`scripts/optimize-lineage24.sh` applies:
- Disables window/SurfaceFlinger blurs (`disable_window_blurs=1`, `wm disable-blur 1`, `ro.surface_flinger.supports_background_blur=0`)
- Sets animation scales to `0.5x`
- Stops unused camera services (`cameraserver`, `vendor.camera.provider-*`)
- Tunes `schedutil` (`500/10000 us`), `mmcblk0` (`mq-deadline`, `read_ahead_kb=256`), and VM/ZRAM (`swappiness=120`, `vfs_cache_pressure=50`)
- Disables 15 unused background packages

## Safety Rules

- **NEVER touch `/dev/block/by-name/recovery` (`mmcblk0p2`).**
- Do not write `boot` (`mmcblk0p33`) or `system` (`mmcblk0p38`) from inside running Android — flash from Recovery.
- Avoid mounting raw `/dev/block/mmcblk1p1` (microSD) directly inside running Android `adb shell` (hangs `adbd`).

## Directory Layout

| Path | Description |
| --- | --- |
| `docs/HANDOFF.md` | Detailed technical handoff (history, patches, verification, remaining bottlenecks) |
| `kernel/` | Android DTS (`mt6762g-xiaomi-dandelion-android.dts`), PowerVR patch, kernel `.config` |
| `mesa/` | Mesa `26.3.2` GE8320 patch, `gralloc_dmabuf.c`, and Android Vulkan/Zink notes |
| `configs/` | `vendor_build.prop`, init `.rc` scripts, `fstab.rpi4`, `mapper4.xml` |
| `scripts/optimize-lineage24.sh` | Live `/vendor` and Android runtime optimization script |
| `tests/` | Standalone Vulkan RenderPass/AHB/Compute test (`vk_tri_test.c`, `tri_spv.h`) |
| `screenshots/` | Clean verification screenshots (Home, Drawer, Quick Settings, Settings, Battery) |
