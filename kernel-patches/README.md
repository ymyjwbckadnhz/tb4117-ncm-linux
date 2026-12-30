# TB-4117 内核补丁：GPIO5 启动供电 + ST7701S 面板直接 DTS 修复

本机的 Linux 6.1 内核补丁现在包含两项，均已编译进最终 `boot.img`：

1. `tspi-rk3566-gpio5-boot.patch`：`gpio0` 探测时把 GPIO0_A5（Linux gpio 5）
   配成高电平输出，打开带电源控制的转接板上的机芯 5V；
2. `tspi-rk3566-panel-dts.patch`：把 ST7701S 面板行数/时序修复直接写进内核
   DTS，**不再使用 U-Boot overlay**。

两个补丁的目标都是官方 Linux 6.1 SDK 内核树：

```bash
cd ~/SDK/tspi_1m_linux_kernel6.1_sdk/kernel
git apply --ignore-whitespace --check /path/to/tspi-rk3566-gpio5-boot.patch
git apply --ignore-whitespace /path/to/tspi-rk3566-gpio5-boot.patch
git apply --ignore-whitespace --check /path/to/tspi-rk3566-panel-dts.patch
git apply --ignore-whitespace /path/to/tspi-rk3566-panel-dts.patch
```

`--ignore-whitespace` 是为了兼容这套 SDK 的 `tspi-rk3566-dsi-v10.dtsi` 使用 CRLF
行尾：仓库里的补丁统一为 LF；已实测两个补丁都能对当前 SDK 工作树反向校验通过。

---

## 1. GPIO5 启动默认高

补丁：`tspi-rk3566-gpio5-boot.patch`

修改文件：`arch/arm64/boot/dts/rockchip/tspi-rk3566-user-v10-linux.dts`。
带 GPIO 供电控制的转接板上，GPIO0_A5 经 NPN + P-MOS 高边开关控制机芯 5V，
高电平开机芯。为了让模组不等应用启动，在 `gpio0` 的 default pinctrl 状态里
把它设为输出高：

```dts
&pinctrl {
	module_pwr {
		module_pwr_boot: module-pwr-boot {
			rockchip,pins = <0 RK_PA5 RK_FUNC_GPIO &module_pwr_boot_cfg>;
		};
	};

	module_pwr_boot_cfg: module-pwr-boot-cfg {
		output-high;
	};
};

&gpio0 {
	pinctrl-names = "default";
	pinctrl-0 = <&module_pwr_boot>;
};
```

> 注意层级：`module-pwr-boot` 必须是 `&pinctrl` 顶层的 function 节点
> （这里是 `module_pwr`）的子 group。若直接挂在 `&pinctrl` 下，Rockchip
> pinctrl 解析器会报 `unable to find group for node module-pwr-boot`，
> 导致 `gpio0`（fdd60000.gpio）探测失败，GPIO5 和一批依赖设备都不出现。

这里用 pinctrl default state，而不是 `gpio-hog`：pinctrl 的 pinconf 只是设置
引脚复用和输出电平，不 request/独占 GPIO，所以应用启动后仍能 export gpio5，
并在关机时拉低切断机芯电源。

---

## 2. ST7701S 面板修复直接写进内核 DTS

补丁：`tspi-rk3566-panel-dts.patch`

修改文件：`arch/arm64/boot/dts/rockchip/tspi-rk3566-dsi-v10.dtsi`。
面板底部卷绕的根因是 ST7701S 行数寄存器：官方面板初始化序列写 `C0=0x63`
（800 行），这块 480×800 面板需要 `C0=0x64`（808 行）。补丁直接修改面板节点：

| 项目 | 原值 | 修改后 | 作用 |
|---|---|---|---|
| `default-brightness-level` | `<255>` | `<100>` | 原有屏幕亮度默认值修改，一并纳入可复现补丁 |
| `panel-init-sequence` | `39 0A 03 C0 63 00` | `39 0A 03 C0 64 00` | 行数 800 → 808，真正修复底部卷绕 |
| `init-delay-ms` | `<120>` | `<150>` | 释放复位后等待更久再发初始化 |
| `panel-exit-sequence` | `05 00 01 28 05 00 01 10` | `05 00 01 28 05 78 01 10` | Sleep In(`0x10`) 后延时 120ms 再拉 nRESET |

单独加严时序不能修好卷绕，真正生效的是 `C0=0x64`。以前用 U-Boot overlay 做的
正是这几处修改；现在它们成为内核 DTB 的一部分，随 `boot.img` 一起加载。

应用 `main.c: panel_reinit_once()` 仍保留：每次开机、LVGL 打开 `/dev/dri/card0`
前强制一次 CRTC off/on，让内核用自己的初始化序列重新配置面板。它不再依赖任何
overlay 文件。

### 板端已停用 overlay

- `/boot/ubootEnv.txt` 中 `overlays=tb4117-panel-fix.dtbo` 已注释；
  修改前备份为 `/boot/ubootEnv.txt.bak-overlay-disabled-20261230`（overlay 启用状态）。
- `/boot/overlays/` 已为空；旧 dtbo 移到 `/boot/tb4117-panel-fix.dtbo.disabled`。
- 仓库里的 `tools/panel-fix.dts`、`tools/panel-fix.dtbo`、
  `tools/install_panel_fix.sh` 已删除，`setup_device.sh` 也不再安装 overlay。

---

## 编译与刷机

```bash
cd ~/SDK/tspi_1m_linux_kernel6.1_sdk
./build.sh kernel-6.1
```

产物：

- `kernel/boot.img`：FIT 格式（Image + DTB + resource），41630208 字节；
- `kernel/arch/arm64/boot/dts/rockchip/tspi-rk3566-user-v10-linux.dtb`。

只改 DTS 时，内核 `Image` 本身不会重编（本机版本串仍是之前那次编译的
`6.1.141 #5 ... Dec 30 15:15:08`），但 FIT 会打入新 DTB，`boot.img` 哈希会变化。
这是正常现象。

板端备份/刷入（SSH 或 ADB root）：

```bash
sudo dd if=/dev/mmcblk0p3 bs=4M 2>/dev/null | gzip -1 > /tmp/boot-p3-orig.img.gz
sudo dd if=/tmp/boot.img of=/dev/mmcblk0p3 bs=4M conv=fsync
sync
sudo reboot
```

`mmcblk0p3` 是 64 MB 的 boot 分区，新 `boot.img` 必须不超过该大小。内核 release
仍为 `6.1.141`（`kernel/include/config/kernel.release`），与根文件系统匹配。

## 本机已刷入镜像与备份

- **当前最终镜像（含直接 DTS 面板修复 + GPIO5 启动高）**：
  `X:\DEV\Linux\4117\hardware\boot-backups\boot-6.1.141-panel-dts-20261230.img`
  - SHA-256：`c16888a3befe9787c6b034df4af80a01c9f02fae4111da334f16cb99f2890c01`
- 上一版中间镜像（GPIO5 启动高，但面板仍要靠 overlay；已不用于当前板子）：
  `hardware\boot-backups\boot-modpwr-6.1.141-20261230.img`
  - SHA-256：`1a214a3d50cea76c94fb64f61b4246e98d6ab42a49a105150f1c55aeb95449ce`
- 刷机前的原始 boot 分区备份（gzip）：
  `hardware\boot-backups\tb4117-boot-p3-orig-20261230.img.gz`
  - 压缩包 SHA-256：`c77502728144ef55715bc2a3daac0325d3fad0ada36390abc7a3277d0d9af6cc`
  - 解压后 64 MB 原始分区 SHA-256：`7feb10b64aefcd7fc70ea0dc821207b0b84eb489434ec3a8e16f3cfb7c343214`
- 最终版冷启动串口日志：`hardware\boot-backups\serial-boot-panel-dts.log`
  （可读文本为同名 `.txt`）；上一版日志为 `serial-boot-v2.log`。

恢复原始 boot 分区：

```bash
gunzip -c /tmp/tb4117-boot-p3-orig.img.gz | sudo dd of=/dev/mmcblk0p3 bs=4M conv=fsync
sync
sudo reboot
```

> 原始 boot 分区不含上面的任何内核修改。若只恢复它，GPIO5 仍需等应用启动才拉高，
> 面板底部卷绕也会回来（因为 overlay 已停用）。仅回退屏幕方案时，需要恢复原 boot，
> 同时把 `/boot/tb4117-panel-fix.dtbo.disabled` 移回 `/boot/overlays/tb4117-panel-fix.dtbo`
> 并恢复 `/boot/ubootEnv.txt.bak-overlay-disabled-20261230` 到 `/boot/ubootEnv.txt`，
> `sync` 后重启。完整保留新方案则保留当前最终镜像即可。

## 已完成的板端验证（2026-12-30 最终刷写后）

- U-Boot 串口确认：`[TaishanPi] Dynamic Device Tree Overlay Loader` 后输出
  `Info: No overlays specified in /boot/ubootEnv.txt`，没有加载任何 dtbo；
- 当前运行设备树（不依赖 overlay）直接读到：
  - `panel-init-sequence` 含 `39 0a 03 c0 64 00`；
  - `init-delay-ms` = `150`；
  - `panel-exit-sequence` = `05 00 01 28 05 78 01 10`；
  - `default-brightness-level` = `0x64`；
- 串口日志：`rockchip-gpio fdd60000.gpio: probed /pinctrl/gpio@fdd60000`
  在 `[6.031706]`，无 `module-pwr` group 报错；
- `gpio5` 为 `out / 1`，`/sys/kernel/debug/gpio` 显示 `gpio-5 ... out hi`；
- 应用正常运行并持续出帧，探针记录 `MODULE READY after 32s board uptime`；
- 早期 systemd 电源服务已移除/禁用，开机拉高的是内核 pinctrl，应用随后写入相同
  高电平并在关机时负责拉低。

> 机芯启动仍有一定耗时，GPIO 提前拉高只缩短板子应用启动到应用写 GPIO 的这几秒；
> 模组本身从上电到 RTSP 可用的十几秒无法由内核消除。
