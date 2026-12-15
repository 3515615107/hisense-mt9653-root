# Hisense VIDAA_TV (MT9653 / mt5879) Android 11 Root + Network Fastboot

针对 **海信 VIDAA_TV（MT9653 / mt5879，Android 11）** 的 root 与网口 fastboot 方案。
**全部改动仅在 `boot_a` 分区内完成**，不修改 `system` / `vendor` / `product` /
`super` / `misc` / `uenv` / `mboot_a`。

> ⚠️ 仅供自有设备研究/维护使用。刷机有风险，`boot_b` 为空没有 A/B 回退；
> 操作前务必备份原始 `boot_a`，并先确认你能通过 U 盘/串口/fastboot 救砖。
> 本项目不包含任何厂商私有二进制（内核模块、平台 sepolicy、boot 镜像），
> 这些文件需从你自己的设备提取（见 `scripts/extract_assets.sh`）。

## 设备信息

| 项目 | 值 |
|---|---|
| 产品 / 型号 | `VIDAA_TV`（Hisense） |
| 设备代号 / 主板 | `MT9653` / `mt5879`（U-Boot 设备名 `mt9653`） |
| Android | 11（SDK 30），`RP1A.200720.011` |
| 固件 | `02.02.70.01`（`V03.00.01A`，构建于 2026-08-06） |
| 安全补丁 | `2022-09-05` |
| 内核 | `5.4.190-g2190a49b43d9-dirty-ab86`，arm64，clang 12.0.5 / LLD 12.0.5 |
| GPU | Mali-G52 Bifrost，kbase `r32p1-00bet5` |
| SELinux | `Permissive`（内核 cmdline 自带 `androidboot.selinux=permissive`） |
| Bootloader | U-Boot 2019.04（`mboot_a`），`verify=n`；原 `/proc/cmdline` 无 AVB 字段 |
| `boot_a` | `/dev/block/by-name/boot_a`（`mmcblk0p31`，78,643,200 字节 / 75 MiB） |
| `boot_b` | 空（全 0），无 A/B 回退 |

原始 `boot_a`（`add10452...`）SHA-256：

```
add10452d0bfe614ceb8612eeb80aea591c34ebd142df5f6b65fba78d5848ca9
```

实测生成并刷入的最终镜像（`boot_a_net5.img`）SHA-256：

```
2deff6316ed1e41307cb52839afa4d53a3217929e1e3a42eac86c4aced988910
```

详见 [`docs/device-info.md`](docs/device-info.md)。

## 实现原理（只改 boot_a）

最终方案由两部分组成，全部塞在 `boot_a` 的 Android boot image v2 里：

1. **Root（adb 直接 uid=0）** — 使用 Android 官方 debug ramdisk 机制
   - header `cmdline` 追加 `androidboot.verifiedbootstate=orange`
     → 让 `AvbHandle::IsDeviceUnlocked()` 返回 true
   - ramdisk `first_stage_ramdisk/` 增加：
     - `force_debuggable`（空文件）
     - `adb_debug.prop`：`ro.debuggable=1`、`ro.secure=0`
     - `userdebug_plat_sepolicy.cil`：原样复制自
       `/system/etc/selinux/plat_sepolicy.cil`
   - 原 bootloader 本身不验签（`verify=n`），所以改过的 `boot_a` 正常启动；
     adbd 不再降权，直接以 root 运行，SELinux 本来就是 permissive
2. **网口 fastboot（fastboot over TCP）** — 使用 recovery ramdisk 里原厂
   已有的 `fastbootd`
   - ramdisk 增加 `lib/modules/mtk_gmac_mt5896.ko`（来自 `/vendor/lib/modules/`）
   - ramdisk 增加 `/netcfg`（本仓库 `netcfg/netcfg.c` 编译）：等待 recovery
     挂载 `/cache` 后，通过 ioctl 把 `eth0` 配成 `192.168.1.155/24` 并 up
   - `init.recovery.mt9653.rc` 修改：
     - `on init` 增加 `setprop fastbootd.protocol tcp`
     - `on boot` 增加：
       ```
       insmod /lib/modules/mtk_gmac_mt5896.ko
       exec u:r:shell:s0 -- /netcfg
       ```
       （`u:r:shell:s0` 必须显式指定，否则 recovery 的 init exec 不生效）
   - `fastbootd` 听到 `fastbootd.protocol=tcp` 后在 **TCP 5554（IPv4）** 监听，
     手机/电脑用 `fastboot -s tcp:<电视IP>:5554 <cmd>` 即可刷写

关于 AVB/verity 为什么不存在，以及各种失败尝试的细节见
[`docs/research.md`](docs/research.md)。

## 目录结构

```
.
├── README.md
├── configs/adb_debug.prop          # ro.debuggable=1 / ro.secure=0
├── cve-2024-31317/                 # 刷 boot 前拿 system 权限用的 Zygote 注入 payload
├── docs/
│   ├── device-info.md              # 设备取证信息、分区、U-Boot/AVB 分析
│   └── research.md                 # CVE、root/fastboot 调试过程与坑
├── netcfg/
│   ├── netcfg.c                    # recovery 下配置 eth0 的 C 程序（含诊断日志）
│   └── Makefile
├── scripts/
│   ├── extract_assets.sh           # 从已 root 的电视提取 stock boot/module/sepolicy
│   ├── build.sh                    # 编译 netcfg 并生成 build/boot_a_patched.img
│   ├── flash_via_adb.sh            # root adb dd 写 boot_a 并校验 sha256
│   ├── fastboot_net.sh             # fastboot -s tcp:<ip>:5554 包装脚本
│   ├── restore_boot.sh             # 刷回原始 boot_a
│   └── trigger_cve_2024_31317.sh   # 首次刷机前获取 uid=1000(system) shell
└── tools/build_patched_boot.py     # 可复现的 boot image v2 补丁构建脚本
```

## 复现步骤

前置：电视已开启 ADB 网络调试并授权；原始设备状态（未装本项目补丁）下，
先通过 `CVE-2024-31317` 取得 `system` 权限（或者你已经用别的方式有 root 可读
`boot_a` 备份）。

```bash
# 1) 原始系统阶段：用 CVE-2024-31317 取 uid=1000(system) shell（可选，仅首次需要）
ADB_SERIAL=192.168.1.155:5555 ./scripts/trigger_cve_2024_31317.sh system_drmrpc
# 之后可读 /dev/block/by-name/boot_a（属组 system）：
adb -s 192.168.1.155:5555 shell \
  'dd if=/dev/block/by-name/boot_a of=/data/system/boot_a_original_backup.img bs=1M'

# 2) 已有 root adb 后，提取构建所需文件到 device_dump/
ADB_SERIAL=192.168.1.155:5555 ./scripts/extract_assets.sh device_dump
# 输出：boot_a.img、plat_sepolicy.cil、mtk_gmac_mt5896.ko

# 3) 编译 netcfg 并构建补丁 boot 镜像
./scripts/build.sh device_dump
# 生成 build/boot_a_patched.img，并在输出中打印 sha256 / 新 id / cmdline

# 4) 校验后通过 root adb 写入 boot_a（脚本会校验 push 前后和写入后 hash）
./scripts/flash_via_adb.sh build/boot_a_patched.img

# 5) 重启进入系统，确认 root
adb -s 192.168.1.155:5555 reboot
adb -s 192.168.1.155:5555 wait-for-device
adb -s 192.168.1.155:5555 shell id     # uid=0(root) gid=0(root) context=u:r:su:s0
```

> 若从零复现：第 2 步需要 root 才能 `adb pull` `/dev/block/by-name/boot_a`；
> `plat_sepolicy.cil` 与 `/vendor/lib/modules/mtk_gmac_mt5896.ko` 是 644 可读，
> 但脚本统一在 root adb 下提取。第一次刷入前必须已有 root 的替代路径
> （本项目用 CVE-2024-31317，见下）。

### 自定义 IP

`netcfg/netcfg.c` 里把 `192.168.1.155` / `255.255.255.0` 写死了；换网络时改这两处
后重新编译并重新构建/刷入 `boot_a`。`fastboot_net.sh` 默认 `TV_IP=192.168.1.155`，
可通过参数或环境变量覆盖。

## 网口 Fastboot 用法

电视正常系统与 fastbootd 都使用以太网 IP `192.168.1.155/24`（手机和电视需在同
一可互通 IPv4 网段；fastboot 走 IPv4，不支持 IPv6）：

```bash
# 进入 recovery/fastbootd（网络 adb 会断开，约 10 秒后网口 fastboot 就绪）
adb -s 192.168.1.155:5555 reboot fastboot

# 手机/电脑（Termux 已装 fastboot）：
fastboot -s tcp:192.168.1.155:5554 getvar all
fastboot -s tcp:192.168.1.155:5554 flash boot_a build/boot_a_patched.img
fastboot -s tcp:192.168.1.155:5554 reboot
# 或使用包装脚本：
./scripts/fastboot_net.sh 192.168.1.155 getvar all
./scripts/fastboot_net.sh 192.168.1.155 reboot
```

注意：

- `fastboot devices` 对网络设备可能列表为空（实测 `fastboot devices` 不打印，
  但带 `-s tcp:IP:5554` 执行 `getvar`/`flash`/`reboot` 完全正常）
- 这是 Android fastbootd over TCP（端口 5554，明文、无鉴权），只应在可信局域网使用
- TV recovery UI 接受遥控器操作（实测可用遥控器触发恢复/重启）
- U-Boot 自身也有 fastboot（USB/UDP，`bootonce-bootloader`）和 U-Boot 串口，
  但默认 USB，未改动；网口 fastbootd 依赖 `boot_a` 里的 recovery ramdisk 正常

## 恢复原厂 boot_a

```bash
# 用已有备份
./scripts/restore_boot.sh /path/to/boot_a_original_backup.img
# 或进 fastbootd 后
fastboot -s tcp:192.168.1.155:5554 flash boot_a boot_a_original_backup.img
fastboot -s tcp:192.168.1.155:5554 reboot
```

恢复后 root 与网口 fastbootd 配置一起消失（回到原厂行为）。官方 OTA 如果覆盖
`boot_a`，效果等同恢复原厂；恢复前请保留好备份。

## 参考漏洞

| CVE | 说明 | 是否适用 |
|---|---|---|
| CVE-2024-31317 | Android Zygote 命令注入（2024-06 前补丁，ADB 有 `WRITE_SECURE_SETTINGS` 即可），本机实测可拿到 `uid=1000(system)` | ✅ 已用于首次写 boot_a |
| CVE-2023-20938 | Binder UAF，内核 5.4.190 缺少修复符号 `binder_release_entire_buffer`，有公开 PoC（需适配 arm64/5.4） | ⚠️ 潜在可用，未使用 |
| CVE-2022-38181 / CVE-2022-22706 | Mali-G52 Bifrost kbase r32p1，`/dev/mali0` 0666，有公开 PoC | ⚠️ 潜在可用，未使用 |
| overlayfs/nftables 类 | 内核未开 `CONFIG_USER_NS`、`CONFIG_NF_TABLES`，不可用 | ❌ |

详见 [`docs/research.md`](docs/research.md)。

## 安全与风险提示

- `ro.debuggable=1` + `ro.secure=0` 会让 ADB 直接是 root，且 `verify=n` 无安全启动；
  不要把 5555 端口暴露到不可信网络，不用时关闭 USB/网络调试
- 网口 fastbootd TCP 5554 无认证，刷完建议退出 fastboot 回 Android
- `boot_b` 为空：`boot_a` 镜像本身损坏会无法启动，需要 U-Boot/UART/BROM 救砖
- 本仓库不含厂商签名文件/密钥/私有二进制；从设备提取的 `device_dump/`、
  `build/` 和 `*.img/*.ko/*.cil` 已被 `.gitignore` 排除
