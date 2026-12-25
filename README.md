# AC5P · Linux 7.3.6

DJI Osmo Action 5 Pro（**QCS8550**，骁龙 8 Gen 2 的无基带版本）上的上游主线内核。
原厂跑 5.15，这棵树换成 `linux-7.3.6`，面向 Android 13 Treble GSI（内核版本号固定 `7.3.6-ShirasuAzusa-AC5P`，末尾绝不带 `+`）。

不是厂商内核的 fork。从 kernel.org 的纯净 tarball 起步，只补这块板子缺的东西：

- **显示** —— 两块 AMOLED 面板的 DRM 驱动（Visionox RM690C0 主屏 400×712、Truly CH13613 前屏 342×342），以及 DSI command mode、DPU 颜色链路与 `dispcc` 时钟适配
- **相机** —— OV50H40 主摄（50MP，C-PHY）驱动、SM8550 CSIPHY v2.2.0 3PH C-PHY 表与 VFE 顶层 IRQ
- **音频** —— AW8896 智能功放入树（`sound/soc/codecs/aw8896.c`）与 `q6apm-dai` 指针竞争修复
- **传感器** —— ICM426xx DT（中断名 / 旋转矩阵 / pinmux / PMIC rail）、LPS28DFW 气压计、AS7341 环境光，以及虚拟 IMU 桥接模块 `drivers/misc/ac5p_imu_iio.c`（供 ADSP SSC 中继喂数）
- **无线与蓝牙** —— `brcmfmac` 新增 PCIe ID（`0x4362`）与 BCM43752 D3 休眠修复；`hci_ldisc.c` 对 `HCI_UART_BCM` 延后切 3 Mbps 波特率以修复 patchram 超时
- **NPU / FastRPC / EVA** —— `fastrpc.c` legacy 节点 + 主/alias 设备 `miscdev.mode = 0666`（支持非特权应用与 CDSP SSR 恢复后保持权限）、`drivers/misc/ac5p_eva.c` 与 `qcom,cvp@ab00000`
- **内存 / 温控 / 重启与 Android 兼容** —— 从 ABL FDT 动态识别 RAM bank、回收未用保留内存（MPSS / camera / VM / `dcam-region`）、14 个 CPU 温区绑定 cpufreq cooling、`nvmem-reboot-mode`、ashmem、`/dev/dma_heap/system 0666`、`/proc/cpuinfo`、cgroup v1、`xt_quota2`、earlylog 与内建 KernelSU

## 能跑什么（内核层）

下面每条都在实机上验证过（`7.3.6-ShirasuAzusa-AC5P`，aarch64）：

- **显示** —— 两块面板驱动均绑定成功，`ae94000.dsi.0` → RM690C0（主屏），`ae96000.dsi.0` → CH13613（前屏）
- **触摸** —— 主屏支持 `cyttsp5`（`cypress,tt21000`）与二供 `focaltech,ft5426@39`；前屏预留二供 `zinitix,bt541@20`（`CONFIG_TOUCHSCREEN_ZINITIX=m`）
- **相机（内核侧）** —— OV50H40 + CAMSS C-PHY + VFE 取流正常（独立 Android 相机 HAL 与 App 在树外）
- **按键 / 耳机检测** —— `ac5p-gpio-keys`、Headset Jack
- **Wi-Fi** —— `brcmfmac` probe 成功，`wlan0` 正常，且已修复 BCM43752 不回复 `D3_INFORM` ACK 导致的系统休眠 `-EIO` 中止
- **蓝牙** —— BCM43752A2 UART 正常在 115200 下完 patchram 后由 `bcm_setup()` 切至 3 Mbps（`build 1254`），不再触发 `BCM: Reset failed (-110)`
- **音频** —— `aw8896` 功放与 `q6apm-dai` 正常放音（已修 CPU 竞争下 `hw_ptr` 冻结与功放抽搐）
- **传感器** —— 气压计（LPS22DF/LPS28DFW）、环境光（AS7341）及虚拟 IMU 桥接（`/dev/ac5p_imu` → `inv-icm42600`，支持 `mount_rotation=270`、`flip_xz`、`sample_max_age_ms` 过期保护）
- **NPU / DSP（FastRPC）** —— `/dev/fastrpc-cdsp*` 与 `/dev/fastrpc-adsp` 默认 `0666`，CDSP SSR 崩溃恢复重注册后权限保持不变，可支撑 QNN HTP / LocalDream 等非特权应用访问
- **温控与电源** —— CPU 14 个温区全部绑定各簇 cpufreq cooling 设备（100 ms passive polling）；支持 PMIC SPMI SDAM `nvmem-reboot-mode`（`reboot bootloader`）
- **原厂 ABL 直启 & 动态内存回收** —— 完全不依赖 UEFI 跳板，DT 已自带原厂 ABL 匹配 ID（`qcom,msm-id` / `qcom,board-id`）直接由原厂 ABL 引导并注入真实物理 RAM；`drivers/of/of_reserved_mem.c` 启动时动态裁剪/回收原厂 ~2.7 GB 相机保留区（`dcam-region` 仅留 2 MiB）及未用 MPSS/VM/多余 splash 保留区，不同容量板子自动腾出内存（原厂 ~3G 可用机 → **5.x GB**，~6G 机 → **8.x GB**，~9G 机 → **11.x GB**）
- **背光** —— 主屏背光经 AIDL `ILights` 可调
- **存储** —— UFS 直启与外置 SD 卡（`mmcblk0`）均正常
- **SELinux & Seccomp & KernelSU** —— 开启 `CONFIG_SECURITY_SELINUX=y`、`CONFIG_SECCOMP_FILTER=y` 与内建 `CONFIG_KSU=y`（SELinux Enforcing 策略在用户态配置）

## 已知限制 / 不在本仓库

- **前屏背光** —— 面板能驱动，背光控制目前仅接主屏
- **Android 用户态组件** —— 最新 SELinux Enforcing 策略（`plat_sepolicy`/`vendor_sepolicy`）、独立相机 HAL/App、蓝牙 `ac5p-btattach` 与早期启动脚本、SSC IMU 守护进程等属于系统用户态，不在本内核树中（`ac5p/android/` 仅保留早期音频/背光/温控参考）

## 编译

```bash
sudo apt install -y build-essential bc bison flex libssl-dev libelf-dev \
                    device-tree-compiler git xz-utils gcc-aarch64-linux-gnu
```

```bash
export ARCH=arm64
export CROSS_COMPILE=aarch64-linux-gnu-

cp ac5p/config-7.3.6-ac5p .config
make LOCALVERSION= olddefconfig
make -j"$(nproc)" LOCALVERSION= Image dtbs modules
```

使用 Clang/LLD 工具链时将 `CROSS_COMPILE=aarch64-linux-gnu-` 替换为 `LLVM=1 LLVM_IAS=1` 即可。

注意事项：

- **版本号绝不带 `+`**：本仓库的 `scripts/setlocalversion` 已加固，即使在带 `.git` 的工作树上未传 `LOCALVERSION=` 也**不会**追加末尾 `+`，版本号恒为 `7.3.6-ShirasuAzusa-AC5P`（与设备 `/sdroot/lib/modules/7.3.6-ShirasuAzusa-AC5P` 严格匹配）。命令中仍建议保留 `LOCALVERSION=` 并在编译后复核：
  ```bash
  cat out/include/config/kernel.release      # 必须严格为 7.3.6-ShirasuAzusa-AC5P
  modinfo out/.../hci_uart.ko | grep vermagic
  ```
- **不要漏 `CROSS_COMPILE`（GCC 编译时）**：漏设会报 `gcc: error: unrecognized command-line option '-mlittle-endian'`。
- **`CONFIG_INITRAMFS_SOURCE`**：`ac5p/config-7.3.6-ac5p` 里默认指向早期临时路径；编译前需改成你自己的 initramfs（必须包含静态 `/dev/console` 与 `/init` 跳板），或清空改用外部 initramfs。
- **单模块增量编译**：基于已准备好的输出目录与对应 `Module.symvers`，使用 `M=` 外部模块方式编译（例如 `make -C . O=/path/to/out ARCH=arm64 LLVM=1 LLVM_IAS=1 LOCALVERSION= M=$PWD/drivers/bluetooth hci_uart.ko`）。

推荐直接使用 `ac5p/build.sh`，脚本会自动校验 `kernel.release` 不含 `+`、内嵌 initramfs 含 `/dev/console` 以及关键模块 `vermagic`（可用 `OUT=`、`JOBS=`、`INITRAMFS=` 覆盖）：

```bash
INITRAMFS=/path/to/initramfs.cpio.gz OUT=/path/to/out ./ac5p/build.sh
```

## 产物

```
arch/arm64/boot/Image
arch/arm64/boot/dts/qcom/sm8550-dji-osmo-action5-pro-full.dtb
```

> [!WARNING]
> `config-7.3.6-ac5p` 里 `CONFIG_CMDLINE_FORCE=y` 是刻意留的，别改成让 bootloader 的
> cmdline 生效 —— 那样内核会去挂一个不存在的 rootfs，实机直接 `unable to boot`。
> arm64 也没有 `CONFIG_CMDLINE_EXTEND`。改之前先读一遍 `CONFIG_CMDLINE`。

## 仓库里还有什么

内核主树之外的构建与参考材料放在 `ac5p/`：

- `ac5p/build.sh` —— 推荐构建入口（含无 `+`、`/dev/console` 与 `vermagic` 校验）
- `ac5p/config-7.3.6-ac5p` —— 完整 defconfig（已同步内建 `NVMEM_REBOOT_MODE`/`NVMEM_SPMI_SDAM`、启用 `TOUCHSCREEN_ZINITIX=m`、cgroup v1、`xt_quota2` 等）
- `ac5p/README.md` —— 相对上游 `linux-7.3.6` 的改动详述与近期增量更新记录
- `ac5p/patches/`、`ac5p/audit/` —— 早期 12-12 基线对比的补丁集与差异清单（历史参考，完整最新改动请以当前 git 提交历史为准）
- `ac5p/android/` —— 早期音频、背光、温控三个 `/vendor` 侧参考实现与脚本

## KernelSU

源码在 `drivers/kernelsu/`，内建（`CONFIG_KSU=y`），不是模块。

`Kbuild` 中固定了 `KSU_VERSION=32762`（对应 `tiann/KernelSU` main 的 `d83cdacd`），配 Manager 端时需匹配版本号。

## 许可

与上游主线一致，GPL-2.0。
