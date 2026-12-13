# baselines/ —— 可重建的实机基线

这里只放**在 JD_P10 上实刷并通过验收**的状态，每条基线都用"源码提交 + 配置 + 工具链 + 产物 SHA256"四件套锁定。
凡是没有实机验收的、或者混了多轮实验改动的树，**不进这里**（放 `research/` 或归档仓库追溯）。

## 基线清单

| 基线 | 内核源码 | 配置 | 内核 Image | 实机验收 |
|---|---|---|---|---|
| K105 | `06674043c8d5bf8d752d63135dbf2bd1723da8ad` | `configs/k105.config`（md5 `e52edaf8bcd71076507d39e36d5b8101`） | 11,927,623 B md5 `c57189f8307417bb9df2fb1066e4199a` | 触摸正常（坐标 0..1199 / 0..1919，180° 翻转），0xED 消失 |
| K106 | K105 + `baselines/k106/DIFF.md` 列出的 4 文件改动 | 同上 + `CONFIG_JD_P10_USB_CHRDET=y` | 11,927,260 B md5 `59a041c815ca18b667ffd5d4a0d585dc` | 启动 4 s adb 可用、拔插双向 CHRDET 边沿、不需要 `jd_usbfix` |

目录：`k105/BASELINE.md`、`k105/manifest.sha256`、`k106/DIFF.md`。

## 明确排除（仅供追溯，不得作为刷机或重打基线）

- `buddydong2008/jd-p10-kernel-tree` @ `770f0f47adca994df037933c9a19afdfb5bbab7f`（"auto backup 2026-12-13T04:17+0000"）。
  该快照是**混合开发态**：`MANIFEST.md` 自己写明基线是 `LineageOS/android_kernel_xiaomi_mt6768 @ 85cc5350`、分支 `jd-p10-state`、HEAD `03bd9a18c` 加**未提交工作树**，
  而 `kernel/patches/0001-jd-touchscreen-shims.patch` 里同时含有：
  - `JD_K102`（2 处）——按打印常量 97/86/92/107 申请并拉高 GPIO 的那段，**已被反汇编证伪**（`lcm_init` 里 97 只是 printk 参数，真脚在 `0x9ac2828` 等 DT 槽位）；
  - `JD_K92`（1 处）——3000 轮启动期寄存器采样器，生产内核里没有任何理由保留；
  - `JD_P10_USB_CHRDET`（13 处）——K106 的 USB 改动；
  - `JD_K105`（1 处）——K105 的坐标修正。
  ⇒ 它 ≠ K105，也 ≠ K106，**重打出来的镜像不保证任何一条实机判据成立**。
