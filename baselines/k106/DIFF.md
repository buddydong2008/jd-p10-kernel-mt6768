# K106 DIFF —— 相对 K105 只加"CHRDET 插入检测"

基线：`baselines/k105/BASELINE.md`（源码 `06674043c`）。
K106 = K105 **加**下列 4 处改动 **加** 一个 config，**不碰**触摸/LCM/坐标。

## 1. 改动清单

| 文件 | 改动 | 来源 |
|---|---|---|
| `drivers/misc/mediatek/extcon/extcon-mtk-usb.c` | +88/−2：`jd_p10_detect()`、250 ms 采样、边沿调 `usb_role_switch_set_role()` + `extcon_set_state_sync(EXTCON_USB, present)`；修 `of_node_put`/`put_device`/endpoint 泄漏 | `jd-p10-hx83102e` 的 `patches/jd-p10-usb/0001-jd-p10-mt6358-usb-device.patch` |
| `drivers/misc/mediatek/extcon/extcon-mtk-usb.h` | +4 | 同上 |
| `drivers/misc/mediatek/extcon/Kconfig` | +11：`config JD_P10_USB_CHRDET`（depends `MACH_MT6768 && MTK_PMIC_CHIP_MT6358 && MTK_PMIC_COMMON && EXTCON_MTK_USB && USB_MTK_HDRC && MTK_MUSB_DUAL_ROLE && !TCPC_HUSB311 && !CHRDET_VBUS_DETECTION`） | 同上 |
| `drivers/misc/mediatek/usb20/musb_dr.c` | +13/−1：VBUS_VALID 不再 `mt_usb_set_vbus(true)`；无 VBUS 时 `role_get` 返回 `USB_ROLE_NONE`；host 请求返回 `-EOPNOTSUPP` | 同上 |
| `.config` | `CONFIG_JD_P10_USB_CHRDET=y`（相对 k105.config **只多这一行**） | 构建时 `scripts/config --enable` |

## 2. 产物哈希

| 产物 | 字节 | md5 | sha256 |
|---|---|---|---|
| `Image-k106.gz` | 11,927,260 | `59a041c815ca18b667ffd5d4a0d585dc` | `8582f9210d788b2015951e9caccd45637248224976c10f57b8b761d1296d1c17` |
| `boot-twrp-k106.img` | 32,763,904 | `91074180d67a2143fd76a966b02aab08` | `8832b40a3c55480fa61128eff8fd84098ca27d2b9174fd9d989f7267aa84d4e6` |
| ramdisk（与 K105 相同） | 20,722,046 | `45711371df28f2c64de34664e3f917ba` | — |
| dtb（与 K105 相同） | 108,751 | `659c0ea00ff7c41ea5f1bc9f3fd8f6c6` | — |

## 3. 实机验收（2026-12-13，boot_a / slot a）

```
[3.381636] mtk-extcon-usb extcon_usb: JD_USB MT6358 peripheral detection active
[3.427361] mt_usb: role_sx_set role 2, latest_role: 0
[3.432561] musb-hdrc: mailbox VBUS_VALID
[3.434639] mtk-extcon-usb extcon_usb: JD_USB CHRDET=1 requested=device
拔出： [50.607040] role 0 / VBUS_OFF   [50.622663] JD_USB CHRDET=0 requested=none
插回： [55.538884] role 2 / VBUS_VALID  [55.550235] JD_USB CHRDET=1 requested=device
```

`adb` 启动 4 s 出现；`jd_usbfix` 全程 `stopped`。日志：`jd-p10-hx83102e/logs/k106-dmesg.txt`（3797 行，md5 `b02010bb82a3987449c3448e7b175157`）。

## 4. 与 P1（真 TCPC）的关系

`JD_P10_USB_CHRDET` 与 `CONFIG_TCPC_HUSB311` 互斥。等 HUSB311 真正 probe OK 且 `type_c_port0` 注册成功后，
K107 应改为"TCPC 主导"，把 CHRDET worker 停掉；判据与落点见 `jd-p10-hx83102e/handoff/usb-tcpc/RE-TASKS-2.md` P2。
