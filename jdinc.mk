KBUILD_CFLAGS += -I$(srctree)/drivers/devfreq \
  -I$(srctree)/drivers/devfreq/helio-dvfsrc-v2 \
  -I$(srctree)/drivers/gpu/mediatek/gpufreq \
  -I$(srctree)/drivers/gpu/mediatek/gpufreq/mt6768 \
  -I$(srctree)/drivers/misc/mediatek/thermal/mt6768/inc \
  -I$(srctree)/drivers/misc/mediatek/thermal/mt6768/inc/mach \
  -I$(srctree)/drivers/misc/mediatek/base/power/include \
  -I$(srctree)/kernel/trace \
  -I$(srctree)/include/trace \
  -I$(srctree)/drivers/mmc/core \
  -I$(srctree)/drivers/misc/mediatek/base/power/cpufreq_v1/src \
KBUILD_CFLAGS += -Wno-error -Wno-error=implicit-function-declaration -Wno-error=implicit-int -Wno-error=incompatible-pointer-types -Wno-error=int-conversion
KBUILD_CFLAGS += -I$(srctree)/drivers/misc/mediatek/ccu/src/mt6785/ccu_ext_interface
KBUILD_CFLAGS += -I$(srctree)/drivers/misc/mediatek/video/mt6853/cmdq/v3/mt6853
KBUILD_CFLAGS += -I$(srctree)/drivers/staging/android/mtk_ion
KBUILD_CFLAGS += -I$(srctree)/drivers/soc/mediatek
KBUILD_CFLAGS += -I$(srctree)/drivers/power/supply/mediatek/battery
KBUILD_CFLAGS += -I$(srctree)/drivers/misc/mediatek/base/power/spm/common_v1
KBUILD_CFLAGS += -I$(srctree)/drivers/misc/mediatek/base/power/spm/common_v1/mtk_idle_fs
KBUILD_CFLAGS += -I$(srctree)/drivers/misc/mediatek/base/power/ppm_v3/src/mach/mt6771
