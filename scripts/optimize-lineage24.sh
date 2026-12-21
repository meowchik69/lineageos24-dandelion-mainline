#!/system/bin/sh
set -e

echo "=== Step 1: Remount /vendor rw ==="
mount -o rw,remount /vendor

echo "=== Step 2: Update /vendor/build.prop ==="
cp /vendor/build.prop /data/local/tmp/build.prop.bak
grep -vE '^(ro\.surface_flinger\.supports_background_blur|persist\.sys\.sf\.disable_blurs|debug\.sf\.latch_unsignaled|debug\.sf\.disable_backpressure|ro\.surface_flinger\.use_content_detection_for_refresh_rate|ro\.surface_flinger\.max_frame_buffer_acquired_buffers|debug\.hwui\.render_dirty_regions|ro\.hwui\.|ro\.sys\.fw\.bg_apps_limit|ro\.vendor\.hwc\.use_overlay_planes)=' /vendor/build.prop > /data/local/tmp/build.prop.new
cat << 'EOF' >> /data/local/tmp/build.prop.new
ro.surface_flinger.supports_background_blur=0
persist.sys.sf.disable_blurs=1
ro.surface_flinger.use_content_detection_for_refresh_rate=false
ro.hwui.texture_cache_size=48
ro.hwui.layer_cache_size=32
ro.hwui.r_buffer_cache_size=4
ro.hwui.path_cache_size=16
ro.hwui.gradient_cache_size=1
ro.hwui.drop_shadow_cache_size=4
ro.sys.fw.bg_apps_limit=16
EOF
cp /data/local/tmp/build.prop.new /vendor/build.prop
chmod 0644 /vendor/build.prop

echo "=== Step 3: Update /vendor/bin/dandelion-hw-init.sh ==="
cp /vendor/bin/dandelion-hw-init.sh /data/local/tmp/dandelion-hw-init.sh.bak
sed -i '/# 4\. System smoothness/,/=== dandelion-hw-init done ===/d' /vendor/bin/dandelion-hw-init.sh
cat << 'EOF' >> /vendor/bin/dandelion-hw-init.sh
# 4. System smoothness & memory optimizations (2GB RAM MT6762G)
setprop ctl.stop cameraserver 2>/dev/null || true
setprop ctl.stop vendor.camera.provider-ext 2>/dev/null || true
setprop ctl.stop vendor.camera.provider-libcamera 2>/dev/null || true

for pol in /sys/devices/system/cpu/cpufreq/policy*; do
    echo 500 > "$pol/schedutil/rate_limit_us" 2>/dev/null || true
    echo 10000 > "$pol/schedutil/down_rate_limit_us" 2>/dev/null || true
done

if [ -d /sys/block/mmcblk0/queue ]; then
    echo mq-deadline > /sys/block/mmcblk0/queue/scheduler 2>/dev/null || true
    echo 256 > /sys/block/mmcblk0/queue/read_ahead_kb 2>/dev/null || true
    echo 0 > /sys/block/mmcblk0/queue/add_random 2>/dev/null || true
    echo 0 > /sys/block/mmcblk0/queue/iostats 2>/dev/null || true
fi

sysctl -w vm.swappiness=120 vm.vfs_cache_pressure=50 vm.dirty_background_ratio=5 vm.dirty_ratio=15 vm.watermark_scale_factor=125 >/dev/null 2>&1 || true

(
    i=0
    while [ $i -lt 45 ]; do
        if /system/bin/service check window 2>/dev/null | grep -q -v 'not found'; then
            /system/bin/wm disable-blur 1 >/dev/null 2>&1 || true
            break
        fi
        sleep 1
        i=$((i + 1))
    done
) &
echo "=== dandelion-hw-init done ==="
EOF
chmod 0755 /vendor/bin/dandelion-hw-init.sh

echo "=== Step 4: Android runtime settings & bloat cleanup ==="
wm disable-blur 1 >/dev/null 2>&1 || true
settings put global disable_window_blurs 1
settings put global window_animation_scale 0.5
settings put global transition_animation_scale 0.5
settings put global animator_duration_scale 0.5

for pkg in \
    com.stevesoltys.seedvault \
    com.android.devicelockcontroller \
    com.android.adservices.api \
    com.android.rkpdapp \
    com.android.ondevicepersonalization.services \
    com.android.healthconnect.controller \
    com.android.printspooler \
    com.android.dynsystem \
    com.android.managedprovisioning \
    com.android.statementservice \
    org.lineageos.updater \
    com.android.wallpaper.livepicker \
    com.android.wallpaperbackup \
    com.android.bookmarkprovider \
    com.android.camera2 \
    com.android.simappdialog \
    com.android.stk; do
    pm disable-user --user 0 "$pkg" 2>/dev/null || true
done

sync
echo "=== ALL DONE ==="
