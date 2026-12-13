# jd-p10-kernel-mt6768

JD_P10 平板（KNC / MT8786V-CT / mt6768 / 8x A55）的内核源码工作树，基于 LineageOS 4.19
(android_kernel_xiaomi_mt6768)，已打上本项目全部补丁。

## 当前状态（2026-12-13）

- 触摸 HX83102E：已工作。K104 真 LCM（45 条原厂 DSI 初始化表 + 原厂 panel params，
  mode = SYNC_PULSE_VDO）+ K105 坐标修正（abs 0..1199 x 0..1919，两轴 180 度镜像）。
- 0xED 掉态：K104 之后消失（此前每轮约 6.8 s 必现）。
- TWRP：ramdisk 用 jd_usbfix 钩子可稳定 adb；内核侧 TCPC（HUSB311）尚未启用，
  CONFIG_TCPC_HUSB311 为 not set。
- KernelSU 已内置。

## 构建

    make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j32 Image.gz

产物 arch/arm64/boot/Image.gz，用 jd-p10-flash/mk-boot.py（header v2）以 TWRP 镜像为 base 重打包。

## 设备侧红线

- 只写 boot_a；boot_b / super / userdata / eMMC boot0-boot1（preloader）不碰。
- 刷机顺序：adb reboot bootloader -> fastboot --set-active=a -> fastboot flash boot_a IMG
  -> fastboot getvar current-slot（须为 a）。
- boot 分区实测 98,566,144 B（94 MiB）。

## 关键文件

- configs/k105.config —— 当前可用内核的 .config 快照。
- drivers/input/touchscreen/mediatek/hxchipset_hx83102p/ —— himax 驱动（含 JD_K 补丁）。
- drivers/misc/mediatek/lcm/g10j_hx83102e_boe/g10j_hx83102e_boe.c —— K104 真 LCM
  （两个导出符号：带 / 不带 _spi 后缀，名字与 LK 传的 plcm_name 对齐）。
- drivers/misc/mediatek/video/mt6768/videox/disp_lcm.c —— 含临时诊断 [JD_LCM] K104 probe。

## 相关仓库

- 研究记录 / 日志 / 原厂逆向材料：https://github.com/buddydong2008/jd-p10-hx83102e
- TWRP 12.1 设备树：https://github.com/buddydong2008/android_device_alps_mssi_t_64_cn_wifi

