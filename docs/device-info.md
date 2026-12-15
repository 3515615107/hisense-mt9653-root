# 设备取证信息（Hisense VIDAA_TV / MT9653）

> 敏感标识（序列号、MAC）已省略。以下数据来自 2026-12 对一台固件
> `02.02.70.01` 的 VIDAA_TV 的 adb/root 实测。

## 基本属性

```
ro.product.model=VIDAA_TV
ro.product.device=MT9653
ro.product.board=VX3S
ro.hardware=mt9653
ro.board.platform=mt5879
ro.build.fingerprint=Hisense/VIDAA_TV/MT9653:11/RP1A.200720.011/02.02.70.01:user/release-keys
ro.build.version.release=11
ro.build.version.sdk=30
ro.build.version.security_patch=2022-09-05
ro.build.type=user
ro.build.tags=release-keys
ro.build.version.incremental=02.02.70.01
ro.build.date=Thu Aug  6 10:59:48 CST 2026
ro.build.tagVersion=t-apollo-dev-2101-cnr-mt5879-209-001-252-mp-branch-mtk11999-2
ro.build.hisense.softversion=V03.00.01A
ro.boot.dynamic_partitions=true
ro.boot.slot_suffix=_a
ro.boot.selinux=permissive
```

内核（注意：不是 Termux 宿主机的 `uname`）：

```
Linux version 5.4.190-g2190a49b43d9-dirty-ab86 (build-user@build-host)
(Android (7284624, based on r416183b) clang version 12.0.5, LLD 12.0.5)
#1 SMP PREEMPT Thu Aug 6 03:04:11 UTC 2026 aarch64
```

CPU：4× ARM Cortex-A73（aarch64，`arm64-v8a,armeabi-v7a,armeabi`）
GPU：Mali-G52 1 core r1p0，内核模块 `mali_kbase_mt5879`，版本
`r32p1-00bet5.f60f26e.20260806 (UK version 11.32)`，`/dev/mali0` 0666。

## SELinux / 调试状态（原厂）

- 内核 cmdline 含 `androidboot.selinux=permissive`，运行时 `getenforce` =
  `Permissive`
- `ro.secure=1`、`ro.debuggable=0`、`ro.adb.secure=0`（`prop.default` 里
  `ro.adb.secure` 有两行 1 和 0，后者生效）
- `adb root` 被拒绝：`adbd cannot run as root in production builds`
- 设备上无 `su`

## 分区与块设备

`/dev/block/by-name/`（GPT，eMMC `mmcblk0`，约 58 GiB）：

- `mboot_a`=`mmcblk0p1`、`mboot_b`=p2（U-Boot 位置）
- `uenv`=p3、`uuenv`=p4（U-Boot env，p1/p3 属组 `drmrpc` gid 1026）
- `boot_a`=`mmcblk0p31`（78,643,200 B，`brw-rw---- root system`）
- `boot_b`=`mmcblk0p32`（全 0，空）
- `dtbo_a`=p34、`dtbo_b`=p35
- `super`=p36（动态分区，root 600，内含 system/vendor/product）
- `cache`=p37、`optee_a/b`=p38/39、`userdata`=p43（`/data` f2fs）
- 无 `vbmeta` / `vbmeta_a` / `vbmeta_b` 分区，无 recovery 分区
- `misc`=p30（BCB，本机操作后保持全 0）

动态分区映射（`dm-linear`，**不是 dm-verity**）：

```
dm-0: system_a   ext4 ro（挂载 /）
dm-1: vendor_a   ext4 ro（挂载 /vendor）
dm-2: product_a  ext4 ro（挂载 /product）
```

`/sys/block/dm-0..2/ro` 均为 1，设备节点 `root:root 0600`；内核虽然编译了
`dm_verity` 模块但未使用。

## U-Boot 环境（`uenv`，`/dev/block/mmcblk0p3`）

关键变量（实际内容，敏感字段省略）：

```
bootcmd=partition read mmc 0 boot 0x2C000000 0x4B00000; abootimg get dtb --index=0 fdtaddr; bootm 0x2C000000
recoverycmd=（同上，直接 bootm）
verify=n
devicestate=lock
force_boot_recovery=false
usb_auto_upgrade=disable
upgrade_status=ERROR
bootargs=console=ttyS0,115200 ... androidboot.force_normal_boot=1 ... androidboot.selinux=permissive ...
```

- `verify=n`：U-Boot 不校验 boot 镜像签名；实测修改后的 `boot_a` 可直接启动
- `devicestate=lock` 仅是环境变量文本，没有强制验签逻辑
- `/proc/cmdline` 原本无 `androidboot.verifiedbootstate` /
  `androidboot.flash.locked` / `androidboot.vbmeta.*` / `ro.boot.veritymode`
- U-Boot 二进制（`mboot_a`）含 fastboot 支持字符串：
  `Android Fastboot`、`Boot mode = EN_BOOT_MODE_FASTBOOT`、`fastboot usb 0`、
  `bootonce-bootloader`、`fastboot_bootcmd`、`fastboot udp`，
  以及 `do_his_usb_upgrade` / USB 升级逻辑
- 串口：`ttyS0` 115200（内核 console / UART0）

## Boot 镜像（`boot_a`，Android boot image v2）

- 大小 78,643,200 字节（75 MiB），header_version=2，page_size=2048，
  `header_size`=1660，os_version=`0x16000169`（原样保留）
- 原始 header cmdline：`androidboot.boot_devices=1c660000.mtk-mmc-fcie buildvariant=user`
- 布局：header 1 page → kernel 26,094,080 B → gzip ramdisk 15,902,213 B →
  dtb 156,069 B → 直到分区末尾全 0
- 无 AVB footer / `AVBf` / `AVB0`；header `id` 符合 AOSP mkbootimg 公式：
  SHA1(`kernel` + len、`ramdisk` + len、empty + 0、empty + 0、`dtb` + len)
- ramdisk 是 gzip(newc cpio)，根目录下同时有：
  - `prop.default`（12 KB，**正常启动时不会被加载**：Android 11 的
    `PropertyLoadBootDefaults()` 优先读 `/system/etc/prop.default`，只有它不存在
    才回退到 `/prop.default`）
  - `init` → `/system/bin/init`
  - `first_stage_ramdisk/fstab.mt9653` 等
  - recovery 用的 `/system/bin/recovery`、`/system/bin/fastbootd`、
    `system/etc/init/hw/init.rc`、`/init.recovery.mt9653.rc`
  - `lib/modules/` 等 recovery 内核模块（原本没有 `mtk_gmac_mt5896.ko`）
- U-Boot env 原始 `ethaddr` 与正常系统 `eth0` MAC 相同，用于 DHCP 获取
  光猫/OpenWrt 分配的 `192.168.1.155/24`

## 以太网 / 模块

- 正常系统 `eth0` 驱动：`mt5896-gmac`，模块
  `/vendor/lib/modules/mtk_gmac_mt5896.ko`（191,000 B）
  - 依赖：`mtk-pm.ko`（`modules.dep`：`mtk_gmac_mt5896.ko: mtk-pm.ko`）
  - `vermagic=5.4.190-g2190a49b43d9-dirty-ab86 SMP preempt mod_unload modversions aarch64`
  - recovery 原 ramdisk 没有该模块，也不加载 `/vendor/lib/modules`
- 正常系统下 `ip -4 addr` 显示 `eth0 192.168.1.155/24`（接 OpenWrt LAN 口）
- OpenWrt 侧可见 `br-lan` 网桥口 `eth1` carrier up / 100M，邻居/租约中有电视 MAC

## 其它与 root 相关的发现

- `/data/local/misc` 权限 `0773 shell:shell`（世界可写），原厂
  `/system/bin/autorun.sh`（service `autorun`，root，由 `sys.str.resume=1` 触发）
  会读取 `/data/local/misc/Arun.zip` 解压到 `/tmp` 并以 root 执行
  `/tmp/run.sh`；但本固件正常系统根目录 `/` 是只读 ext4 且没有 `/tmp` 目录，
  该后门路径被 `-C /tmp` 卡死，未使用
- `/dev/ttyS0` 0666；`/vendor/bin/hsc`（root 串口控制台）启动后等待串口输入
  `1969` 再 setuid/setgid 0 起 `/system/bin/sh`；需要 UART 物理接入
- `/vendor/etc/init/hw/init.hisense.rc` 定义了大量 root 服务，可 `setprop
  ctl.start <name>` 启动（SELinux permissive 下 shell 也可写 ctl.*），但大多数
  脚本引用的文件（`/system/bin/root_tools.sh`、`shfromusb.sh` 等）在固件中缺失
- 系统分区只读：`dm-0/1/2` 块级只读，`super` 设备 `root:root 0600`
