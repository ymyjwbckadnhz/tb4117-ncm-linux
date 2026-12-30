# TB-4117 机芯 5V：内核启动即默认高（GPIO0_A5 / Linux gpio 5）

带 GPIO 供电控制的转接板上，GPIO0_A5 经 NPN + P-MOS 高边开关控制机芯 5V，
高电平开机芯。为了让模组不等应用启动，修改 Rockchip 内核 DTS，让 `gpio0`
控制器探测时就把该脚设为输出高。

## 补丁

`tspi-rk3566-gpio5-boot.patch`，目标是 Linux 6.1 SDK 的内核：

```bash
cd ~/SDK/tspi_1m_linux_kernel6.1_sdk/kernel
patch -p1 < /path/to/tspi-rk3566-gpio5-boot.patch
```

修改文件：`arch/arm64/boot/dts/rockchip/tspi-rk3566-user-v10-linux.dts`。

核心是在 `&pinctrl` 的 function 节点 `module_pwr` 下定义 pin group：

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

## 编译与刷机

```bash
cd ~/SDK/tspi_1m_linux_kernel6.1_sdk
./build.sh kernel-6.1
```

产物：

- `kernel/boot.img`：FIT 格式（Image + DTB + resource），约 41.6 MB；
- `kernel/arch/arm64/boot/dts/rockchip/tspi-rk3566-user-v10-linux.dtb`。

板端备份并刷入（本机通过 SSH 或 ADB root）：

```bash
sudo dd if=/dev/mmcblk0p3 bs=4M 2>/dev/null | gzip -1 > /tmp/boot-p3-orig.img.gz
sudo dd if=/tmp/boot-modpwr.img of=/dev/mmcblk0p3 bs=4M conv=fsync
sync
sudo reboot
```

`mmcblk0p3` 是 64 MB 的 boot 分区，新 `boot.img` 必须不超过该大小。内核 release
仍为 `6.1.141`（`kernel/include/config/kernel.release`），与根文件系统匹配。

## 本机已刷入镜像与备份

- 新镜像：`X:\DEV\Linux\4117\hardware\boot-backups\boot-modpwr-6.1.141-20261230.img`
  - SHA-256：`1a214a3d50cea76c94fb64f61b4246e98d6ab42a49a105150f1c55aeb95449ce`
- 原 boot 分区备份（gzip）：
  `X:\DEV\Linux\4117\hardware\boot-backups\tb4117-boot-p3-orig-20261230.img.gz`
  - 压缩包 SHA-256：`c77502728144ef55715bc2a3daac0325d3fad0ada36390abc7a3277d0d9af6cc`
  - 解压后 64 MB 原始分区 SHA-256：`7feb10b64aefcd7fc70ea0dc821207b0b84eb489434ec3a8e16f3cfb7c343214`
- 串口冷启动日志：`hardware\boot-backups\serial-boot-v2.log`
- 该镜像同时包含编译前 SDK 工作区已有的 `tspi-rk3566-dsi-v10.dtsi`
  `default-brightness-level = <100>` 改动；补丁文件本身只含本 GPIO 改动。

恢复原 boot 分区：

```bash
gunzip -c /tmp/tb4117-boot-p3-orig.img.gz | sudo dd of=/dev/mmcblk0p3 bs=4M conv=fsync
sync
sudo reboot
```

## 已完成的板端验证（2026-12-30）

- U-Boot 仍正常应用 `/boot/overlays/tb4117-panel-fix.dtbo`（未改 bootloader/rootfs）；
- 串口日志：`rockchip-gpio fdd60000.gpio: probed /pinctrl/gpio@fdd60000`
  在 `[6.018640]`，其后无 `module-pwr` group 报错；
- `gpio0` 芯片存在，`/sys/kernel/debug/gpio` 中 GPIO5 为 `out hi`；
- 临时早期 systemd 服务已 **disabled/inactive**，应用约 `[9.403]` 再次写入
  `module power: on (gpio5=1)`，说明开机拉高由内核完成、应用可正常接管；
- `/var/log/tb4117/probe.log` 本次冷启动：`ping` 在 uptime 22 s 上线，
  `rtsp:554` 在 uptime 31 s 上线，`MODULE READY after 31s board uptime`；
  上一版（早期服务启用）同项记录为 34 s，本次快约 3 s；
- 视频帧持续增长（约 25 fps），温度/中心点数据正常。

> 机芯启动仍有一定耗时，GPIO 提前拉高只缩短板子应用启动到应用写 GPIO 的这几秒；
> 模组本身从上电到 RTSP 可用的十几秒无法由内核消除。
