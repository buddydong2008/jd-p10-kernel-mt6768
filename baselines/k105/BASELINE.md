# BASELINE K105 —— 触摸可用（坐标修正 + 真 LCM）

## 0. 结论

| 项 | 值 |
|---|---|
| 内核源码 | `jd-p10-kernel-mt6768` @ `06674043c8d5bf8d752d63135dbf2bd1723da8ad` |
| 内核配置 | `configs/k105.config`（11,927,623 B 内核对应的那一份，md5 `e52edaf8bcd71076507d39e36d5b8101`，sha256 `34392585b7485de4c1fed9595344890c4a2c7daa13523f931ef50bb7b22bcfd6`） |
| 工具链 | `aarch64-linux-gnu-gcc (Ubuntu 11.4.0-1ubuntu1~22.04.4) 11.4.0` |
| 构建机 | `drq-b@35.232.3.226`（LOS 树 `/mnt/b/kern/los-mt6768`） |
| 构建命令 | `make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j32 Image.gz` |

## 1. 产物哈希（实机通过的那一份）

| 产物 | 字节 | md5 | sha256 |
|---|---|---|---|
| `Image-k105.gz`（= boot.img 的 kernel 段） | 11,927,623 | `c57189f8307417bb9df2fb1066e4199a` | `0adc0d23e080440764617569ea7eaa181efc462df5b8d15a4afcacedd5d7df6c` |
| `boot-twrp-k105.img` | 32,765,952 | `17ad297143279144ee99fb632dfb5f31` | `cb855b2aa3670c534a4ffe04245e48db85878dd746bb9d6303e6f0cf796dda1d` |
| ramdisk 段 | 20,722,046 | `45711371df28f2c64de34664e3f917ba` | `6bcf80e0e95b4a548ffc3c4c35fdf5bb85adddc4bb90225e036a692cf4b3c81c` |
| dtb 段 | 108,751 | `659c0ea00ff7c41ea5f1bc9f3fd8f6c6` | `ddba27dfc247b5962ef2664ee5942c5a2697e1352ab74939e9609f329f78a8a2` |

boot header：`ks=11927623 ka=0x40080000 rs=20722046 ra=0x47C80000 tags=0x4BC80000 page=2048 hdr=v2`，
cmdline：
```
bootopt=64S3,32N2,64N2 buildvariant=user twrpfastboot=1 buildvariant=eng ramoops.mem_address=0x4d010000 ramoops.mem_size=0xe0000 ramoops.pmsg_size=0x10000 ramoops.console_size=0x40000 console=tty0 legit_boot=1
```

ramdisk / dtb 与 K106 逐字节相同（K105→K106 只换内核，ramdisk 与 dtb 未动）。

## 2. 该提交里"凡是判据成立所依赖"的内容

- `himax_common.c` md5 `7c417944189fab8d0b86cd802ceb996d`：`JD_K105` 的两轴取反（`x = abs_x_max - x; y = abs_y_max - y;`）；
- `himax_platform.c` md5 `2ee2dcd3cf8857b051ae86f7bfb752e1`：面板坐标上限 `0..1199 / 0..1919`；
- `g10j_hx83102e_boe.c` md5 `b1cbb85dc03c35985124dd1feb91d1ae`：45 条原厂 DSI 表 + 原厂 params（K104 真 LCM）；
- `mt65xx_lcm_list.c` md5 `16816ea81699d0ce6112728ad2cb67bd`：同时导出 `*_lcm_drv` 与 `*_spi_lcm_drv`；
- `disp_lcm.c` md5 `7c88a83d6d1efd2e0309db2bd9215d6c`：含 K104 的 `[JD_LCM] K104 probe` 诊断行（**诊断残留，不影响功能，但下次重构时应清掉**）；
- 该提交**不含** `JD_K102`、**不含** `JD_P10_USB_CHRDET`（`extcon/Kconfig` 里没有这个 config），**不含** 3000 轮采样器。

## 3. 已知偏差（重建时会发生，不是错误）

`configs/k105.config` 里 `CONFIG_LOCALVERSION_AUTO=y`，内核版本串会带构建时的 git 描述，
所以**换机器 / 换 git 状态重建很可能得不到同一个 md5**。要逐字节复现必须先固定：
`KBUILD_BUILD_TIMESTAMP`、`KBUILD_BUILD_USER`、`KBUILD_BUILD_HOST`，并把 `CONFIG_LOCALVERSION_AUTO` 关掉后重新出图。
在此之前，"可重建"的口径是：**源码提交 + 配置 + 工具链可复现语义，产物以哈希准入**。

## 4. 重打步骤（必须逐字照做，含门禁）

1. `git clone https://github.com/buddydong2008/jd-p10-kernel-mt6768 && git checkout 06674043c`；
2. `cp configs/k105.config .config`，`make ARCH=arm64 olddefconfig` 后**必须** `diff` 回 `configs/k105.config` 为空；
3. `make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j32 Image.gz`，退出码必须 0；
4. `python C:/Users/drq-b/dsh/jd-p10-flash/mk-boot2.py --base boot-twrp-k105.img --kernel Image.gz --ramdisk <从 k105 img 抽出的 ramdisk> --out out.img`；
   注意 `mk-boot2.py` 的 `dtb_size` 在 header 偏移 1648，不是 1736；
5. 刷前核 `boot.img` 长度 ≤ 98,566,144（94 MiB）与 md5，刷后 `fastboot getvar current-slot` 必须是 `a`。

## 5. 验收判据（与当初实机一致）

1. `dmesg` 有 `[JD_LCM] K104 probe name=g10j_zj_hra_hx83102e_boe_wuxganl_ips_101_spi`，无 `invalid lcm handle` 致命链；
2. `himax` 报 `panel-coords 0,1199,0,1919`；
3. `/dev/input/event3`（`mtk-tpd`）可读，点击位置与显示一致（180° 场景下不偏移）；
4. 运行 20 s 内 `b0=ed` 帧计数为 0。
