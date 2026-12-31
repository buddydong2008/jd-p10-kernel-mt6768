# JD P10 4.19 · DS 整合入口

本分支 `driver/jd-p10-k342-bsp-integrated` 已把 0001–0026 应用到驱动源码。**不要再批量应用 `Documentation/jd-p10/patches/*.patch`**。这里交付的是离线整合候选。保留现有工作树、K342 运行基线和恢复环境，设备操作另行决定。

## 先识别本地状态

在已有内核仓库中运行下列命令。先核对[研究库交接记录](https://github.com/buddydong2008/jd-p10-hx83102e/blob/re/jd-p10-k342-bsp-integrated/research/NOTES-k342-bsp-integrated.md)中的固定提交，再从该提交建立独立工作树。即使本地已有修改也无需切换当前分支。

```sh
set -eu
git fetch origin refs/heads/driver/jd-p10-k342-bsp-integrated
pin=$(git rev-parse FETCH_HEAD)
echo "$pin"
git merge-base --is-ancestor 99eea370a83f8548b0a9c0ac33279487be7270dd "$pin"
git merge-base --is-ancestor 309c6be4d65682c4dc60ee7b603403328b79f436 "$pin"
```

浅克隆缺少祖先时先补齐历史。确认 `pin` 后，在同一 shell 继续。临时目录需要足够的空间。

```sh
sandbox=$(mktemp -d)
git worktree add --detach "$sandbox/src" "$pin"
check="$sandbox/src/tools/testing/jd-p10/bsp_status.py"
python3 -B "$check" --root "$(git rev-parse --show-toplevel)" --json
python3 -B "$check" --expect integrated
```

工具只读本地文件。可把 `--root` 指向实际编译目录对应的源码树。默认检查脚本所在内核。比对范围是 47 个代码、构建和测试文件，26 份归档以及 9 个 K342 参照文件。它不判断其余文件、Git 历史、板上镜像或硬件功能。文件按 Git blob 原始字节比较，在 Linux 下保留 LF。

| 输出 | DS 应如何处理 |
| --- | --- |
| `k342` | 与 K342 对应文件一致。直接用新工作树构建。 |
| `bsp` | 与 `47ada9a3` 对应文件一致。已含 14 项源码和测试提交，四组补丁仍是归档。 |
| `integrated` | 整合内容齐全。跳过重复应用，检查最终配置。 |
| `mixed` | 看 `groups` 和 `different_from_integrated`。保留本地差异，逐文件对照。只丢失归档时，可能仍有 `source=integrated`。 |

`--expect integrated` 使混合状态返回非零。交接工具做内容对照，不会自己执行合并。若需在隔离工作树保存个人改动，可在其中用 `git switch -c driver/local-k342-bsp-review` 建立独立本地分支。不要在 main 或 DS 的运行基线直接合并。

## 本次源码顺序

基线 [K342](https://github.com/buddydong2008/jd-p10-kernel-mt6768/commit/99eea370a83f8548b0a9c0ac33279487be7270dd) → [已有 BSP](https://github.com/buddydong2008/jd-p10-kernel-mt6768/commit/47ada9a3d2502b8751c1336b4ddb2b08d9f06986) → 下表。每组均以已有 BSP 为前提，可按组审阅。全量接收只需本分支的交付提交。

| 编号 | Git 提交 | 影响 |
| --- | --- | --- |
| 0001–0007 | [7621e694](https://github.com/buddydong2008/jd-p10-kernel-mt6768/commit/7621e694a9ffe3a149bacdaa8f1dbc811540b281) | GM30 端点、恢复算法、满电、极性、型号字段、引用与容量上报 |
| 0008–0013 | [f9b43d33](https://github.com/buddydong2008/jd-p10-kernel-mt6768/commit/f9b43d3304914d257c5b76f765c560fad43b2340) | GC5035SUB 时序、寄存器顺序和 I/O 失败处理，DW9714AF 对焦传输 |
| 0014–0018 | [9b001da0](https://github.com/buddydong2008/jd-p10-kernel-mt6768/commit/9b001da01d10d4e1769ba2595d99bd671b0fcd5e) | CCU 时间戳、设备注册与释放、时钟、固件状态及 I²C |
| 0019–0026 | [309c6be4](https://github.com/buddydong2008/jd-p10-kernel-mt6768/commit/309c6be4d65682c4dc60ee7b603403328b79f436) | WMT 与 gen4m 角色切换、网络注册、缓存、NVRAM、唤醒与双 STA 速率 |

原 BSP 已有 ALS 周期和事件、MIR3DA 滤波候选、耳机键码、双 AW87xxx 路由、相机资源与 SUB 入口、USB 属性、SMB1351 和 GM30 表处理。保留 DS 的 SGM4154x、HUSB311、extcon、Himax 主文件。未重新引入 K331 的 HVDCP 延时任务。K348 的 Windows MTP 描述符属于独立的 recovery ramdisk。

## 离线构建

1. 使用 Linux 文件系统。优先从 DS 已验证的 K342 构建目录取实际最终 `.config`。K281 归档可作为离线对照，不能据此认定重现了 K342 的 #131。不要再叠加历史 P0-B 或 P1 sink 诊断片段。
2. 干净检出需要两个本地输入。检查 `drivers/kernelsu` 指向的 `KernelSU/kernel/Kconfig`。有配套依赖时保留原件。仅在独立、关闭 KSU/KPM 且确认目标不存在的构建目录可用空 Kconfig 满足 `drivers/Kconfig` 的 source 语句。按下面的例子准备。固件取自[研究仓库固定版本](https://github.com/buddydong2008/jd-p10-hx83102e/blob/aafd8f82164963378497e5fa4bc84bd9f482c30e/firmware/Himax_firmware_spi.bin)。不提交固件或空占位。
3. 把 `BASE_CONFIG` 和 `HIMAX_FW` 设为本地绝对路径。下面仅用于新建的独立工作树。先用 `base`，一次只选一个对照组合。每次新建输出目录。

```sh
cd "$sandbox/src"
test -s "$BASE_CONFIG"
test -s "$HIMAX_FW"
test "$(sha256sum "$HIMAX_FW" | cut -d' ' -f1)" = 2444606e1e3964bcc22a3007fd268b3bb1f13ce3e51b15214cd3e6e219e57d26
if [ ! -e drivers/kernelsu/Kconfig ]; then
    test "$(readlink drivers/kernelsu)" = ../KernelSU/kernel
    mkdir KernelSU
    mkdir KernelSU/kernel
    touch KernelSU/kernel/Kconfig
fi
fw=drivers/input/touchscreen/mediatek/hxchipset_hx83102p/Himax_firmware.bin
if [ ! -e "$fw" ]; then
    test ! -L "$fw"
    cp -n "$HIMAX_FW" "$fw"
fi
python3 -B "$check" --expect integrated --build-inputs
profile=base
out=$(mktemp -d "$sandbox/out-$profile.XXXXXXXX")
python3 -B "$check" --fragment "$profile" > "$out/feature.config"
KCONFIG_CONFIG="$out/.config" bash scripts/kconfig/merge_config.sh -m "$BASE_CONFIG" "$out/feature.config"
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
unset KCONFIG_CONFIG
make O="$out" olddefconfig
python3 -B "$check" --expect integrated --build-inputs --config "$out/.config" --profile "$profile"
make O="$out" -j8 Image.gz modules
```

`--config` 检查已知板级选项、诊断隔离及同批无线前提。提供 `--profile` 时还会逐项核对 26 个开关。这 26 项由 25 个板级选项与 `MTK_CCU` 组成，与 26 份补丁没有逐一对应关系。若配置收敛后出现缺项，检查依赖和原始配置差异。不要用直接拼接配置或忽略返回值来通过检查。用研究库的 [same_build.py](https://github.com/buddydong2008/jd-p10-hx83102e/blob/aafd8f82164963378497e5fa4bc84bd9f482c30e/research/bsp-abi/same_build.py) 检查同一输出目录，命令为 `python3 -B "$RESEARCH/research/bsp-abi/same_build.py" "$out/Module.symvers" "$out/drivers/misc/mediatek/connectivity"`。不得混入旧模块。

## 组合与回归边界

| 组合 | 启用项 | 注意事项 |
| --- | ---: | --- |
| `base` | 0 | 保留已有板级配置。新实验开关关闭，既有驱动仍会使用部分修复。 |
| `sensor` / `audio` | 各 1 | MIR3DA 滤波与双功放分开。功放依赖配套 ACF，仅覆盖 Music 路径。 |
| `gm30` | 7 | 含电池 `current_now` 符号切换。开启后充电取正，旧观察脚本需要同步。 |
| `camera` / `lens` / `ccu` | 7 / 1 / 1 | 分别隔离副摄、主摄对焦及相机控制器。只有全开组合同时包含三者。 |
| `wifi` | 8 | 重建同批七个模块。静态 ABI 一致仍需另证接口和共存。 |
| `all` | 26 | 仅用于离线联合编译和链接检查。 |

`base` 与 K342 并非等价镜像。重点复查 STK ALS 上报、MT6358 耳机按键、P0 电源属性、SMB1351 读取、GM30 默认端点边界和恢复路径、CCU 关闭时的双输出时间戳接口。USB `current_max` 与 `voltage_max` 的兼容读数不能证明快充协商。历史构建目录中的 `JD_K63` 日志级别及 ALS 寄存器选择可能有本地差异。遇到 `anchors=mixed` 时先保留并记录原差异。

板上功能、Android HAL 一致性和恢复条件需另行验证。本交接不含 boot 镜像、刷写或分区操作。
