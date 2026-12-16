# Hisense VIDAA_TV (MT9653 / mt5879) Android 11 Root + Network Fastboot

针对 **海信 VIDAA_TV（MT9653 / mt5879，Android 11）** 的内核 root（APatch /
KernelPatch）与网口 fastboot 方案。**全部改动仅在 `boot_a` 分区内完成**，
不修改 `system` / `vendor` / `product` / `super` / `misc` / `uenv` / `mboot_a`。

> ⚠️ 仅供自有设备研究/维护使用。刷机有风险，`boot_b` 为空没有 A/B 回退；
> 操作前务必备份原始 `boot_a`。
> 本项目不包含任何厂商私有二进制（内核模块、平台 sepolicy、boot 镜像、APatch /
> KernelPatch 二进制），这些文件需从设备或官方 release 获取。

## 当前已部署状态（最终）

- **Root**：APatch（KernelPatch 0.14.0 内核补丁）+ APatch Manager 11307
  （`me.bmax.apatch`），`/system/bin/su` 可用，`su -c id` =
  `uid=0(root) ... context=u:r:magisk:s0`
- **ADB root 已去掉**：`adb shell` 为 `uid=2000(shell)`，`ro.debuggable=0`、
  `ro.secure=1`，boot cmdline 无 `verifiedbootstate=orange`
- **网口 fastboot 保留**：`adb reboot fastboot` 后可在同网段用
  `fastboot -s tcp:192.168.1.155:5554 ...` 刷写
- 最终刷入的 `boot_a`（`boot_apatch_noroot.img`）SHA-256：

```
e10dca5a63833565e19a8a46ca847fb5c0899bfe08a20b3fd7d3c15a8d21b846
```

- **电源键单点直接待机、长按 2 秒原厂菜单**：APatch 模块 `powerkey_screenoff`
  2.5 已部署（本机是 APatch/KernelPatch root，不是 Magisk；模块采用 Magisk
  兼容的 `module.prop`/`post-fs-data.sh`/`service.sh` 结构，电源键相关属性也由模块
  `service.sh` 每次开机自行写入）。单击遥控器电源键直接关闭背光/面板进入息屏待机（`drawblack=running`、
  `CONTROL_SCREEN type=0`，系统/网络/音频/adb 保持运行），并暂停当前视频/音乐
  （MediaSession/媒体键暂停 + 对不响应媒体键的视频 App 临时切后台暂停、亮屏前恢复任务）；
  长按 2 秒调出 Hisense
  原厂“待机选择”界面（本机显示息屏智音 / 关机 / 重启，艺术画廊需机型支持且安装
  对应应用）。息屏后按任意遥控键退出息屏并恢复**息屏前的前台 App**（不会跳回桌面），
  唤醒键不会传给前台 App。同时用持久属性关闭了 Hisense STR 兜底。
  详见 [`docs/powerkey.md`](docs/powerkey.md)。

## 设备信息

| 项目 | 值 |
|---|---|
| 产品 / 型号 | `VIDAA_TV`（Hisense） |
| 设备代号 / 主板 | `MT9653` / `mt5879`（U-Boot 设备名 `mt9653`） |
| Android | 11（SDK 30），`RP1A.200720.011` |
| 固件 | `02.02.70.01`（`V03.00.01A`，构建于 2026-08-06） |
| 安全补丁 | `2022-09-05` |
| 内核 | `5.4.190-g2190a49b43d9-dirty-ab86`，arm64，clang 12.0.5 / LLD 12.0.5 |
| 内核配置 | `CONFIG_KALLSYMS_ALL=y`、`CONFIG_KPROBES=y`、`CONFIG_MODVERSIONS=y`、`CONFIG_MODULE_SIG` 未开 |
| GPU | Mali-G52 Bifrost，kbase `r32p1-00bet5` |
| SELinux | `Permissive`（内核 cmdline 自带 `androidboot.selinux=permissive`） |
| Bootloader | U-Boot 2019.04（`mboot_a`），`verify=n`；原 cmdline 无 AVB 字段 |
| `boot_a` | `/dev/block/by-name/boot_a`（`mmcblk0p31`，78,643,200 字节 / 75 MiB） |
| `boot_b` | 空（全 0），无 A/B 回退 |

原始 `boot_a`（`add10452...`）SHA-256：

```
add10452d0bfe614ceb8612eeb80aea591c34ebd142df5f6b65fba78d5848ca9
```

历史镜像（仅 adb root + 网口 fastboot，未上 APatch）SHA-256：

```
2deff6316ed1e41307cb52839afa4d53a3217929e1e3a42eac86c4aced988910
```

详见 [`docs/device-info.md`](docs/device-info.md)、[`docs/apatch.md`](docs/apatch.md)。

## 实现原理（只改 boot_a）

### 1. 内核 root：APatch / KernelPatch（当前方案）

KernelPatch 只需要已烧录的 boot 镜像即可修补内核（不需要内核源码），
支持 arm64 Linux 3.18–6.12（含非 GKI）。本机 5.4.190 满足
`CONFIG_KALLSYMS=y` / `KALLSYMS_ALL=y`。

- 工具：`KernelPatch 0.14.0` 的 `kptools-android` + `kpimg-android`
- 命令（直接支持 Android boot image v2 自动解包/重打包）：
  ```
  kptools-android -p --image build/boot_noroot_net.img \
    --skey '<SuperKey>' --kpimg kpimg-android --out build/boot_apatch.img
  ```
- kptools 修补 kernel（26,094,080 → 26,395,248 字节，尾部追加 kpimg/kpatch），
  ramdisk 与 dtb 字节不变，boot header id / kernel_size / 偏移自动更新
- 电视上安装 APatch Manager APK（`me.bmax.apatch`，11307），首次打开后自动识别
  KernelPatch 并安装“系统补丁”到 `/data/adb/apd`、`/data/adb/ap`
- KernelPatch 通过 hook 提供 `/system/bin/su`，`su -c 'id'` 得到 root
  （`context=u:r:magisk:s0`）；APatch Manager 作为 trusted manager 做授权
- KernelPatch 日志（`dmesg`）：`[+] KP I commit_common_su ... to_uid: 0`、
  `KP trusted manager refresh success`

### 2. 网口 fastboot：recovery ramdisk 修改（保留）

原厂 boot ramdisk 里的 `fastbootd` 是 AOSP Android 11 实现，支持
`ClientTcpTransport`：设置 `fastbootd.protocol=tcp` 后监听 IPv4 TCP 5554。

在 ramdisk 中增加/修改：

- `lib/modules/mtk_gmac_mt5896.ko`（来自设备 `/vendor/lib/modules/`）
- `/netcfg`（本仓库 `netcfg/netcfg.c` 编译）：等待 recovery 挂载 `/cache`，
  通过 ioctl 将 `eth0` 配为 `192.168.1.155/24` 并 up，写诊断日志
- `init.recovery.mt9653.rc`：
  - `on init` 增加 `setprop fastbootd.protocol tcp`
  - `on boot` 增加：
    ```
    insmod /lib/modules/mtk_gmac_mt5896.ko
    exec u:r:shell:s0 -- /netcfg
    ```
    （`u:r:shell:s0` 必须显式指定，否则 recovery init 的 `exec` 不生效）

host 侧使用 `fastboot -s tcp:<电视IP>:5554 <cmd>`（Android 11 AOSP fastboot 支持
`tcp:`/`udp:`，Termux `fastboot 37.0.1` 实测可用；仅 IPv4）。

### 3. 历史/备选方案：debug ramdisk adb root

项目最初用 Android 官方 `force_debuggable` 机制实现 adb 直接 uid=0：

- cmdline 追加 `androidboot.verifiedbootstate=orange`
- ramdisk `first_stage_ramdisk/` 增加 `force_debuggable`、
  `adb_debug.prop`（`ro.debuggable=1`、`ro.secure=0`）、
  `userdebug_plat_sepolicy.cil`（`/system/etc/selinux/plat_sepolicy.cil` 副本）

APatch 成功后已从最终镜像中移除这三项和 cmdline 修改；`build_patched_boot.py`
默认仍可构建该 adb-root 变体（例如作为首次引导安装 APatch 的过渡镜像）。

## 目录结构

```
.
├── README.md
├── configs/adb_debug.prop          # 仅 adb-root 备选方案使用
├── cve-2024-31317/                 # 首次刷机前拿 uid=1000(system) 用的 Zygote 注入 payload
├── docs/
│   ├── device-info.md              # 设备取证信息、分区、U-Boot/AVB 分析
│   ├── apatch.md                   # APatch + KernelPatch 实测记录
│   ├── powerkey.md                 # 电源键单点息屏待机/长按2秒原厂菜单实现/安装/恢复
│   └── research.md                 # CVE、root/fastboot 调试过程与坑
├── netcfg/
│   ├── netcfg.c                    # recovery 下配置 eth0 的 C 程序（含诊断日志）
│   └── Makefile
├── powerkey/
│   ├── powerkey_screenoff.c        # evdev 电源键守护进程（单击息屏 / 长按2秒原厂菜单 / 唤醒退出）
│   ├── Vendor_0018_Product_0001.kl # 仅 key 116 POWER -> FUNCTION（合法且无系统行为）
│   ├── module/                     # APatch 模块脚本（bind mount + 属性设置 + service.sh）
│   └── tests/inject_key.c          # 测试用 event0 原始按键注入工具
├── scripts/
│   ├── extract_assets.sh           # 从已 root/有 su 的电视提取 stock boot/module/sepolicy
│   ├── build.sh                    # (备选) 编译 netcfg + 构建 adb-root 版 boot
│   ├── build_apatch.sh             # (当前) 构建去 adb-root 版 boot 并用 kptools 打 APatch 补丁
│   ├── build_powerkey_module.sh    # 编译 daemon 并打包 powerkey APatch 模块 zip
│   ├── install_powerkey_module.sh  # 推送并安装 powerkey 模块 + 关闭 STR 持久属性
│   ├── flash_via_adb.sh            # 通过 root adb 或 adb shell su 写 boot_a 并校验 sha256
│   ├── fastboot_net.sh             # fastboot -s tcp:<ip>:5554 包装脚本
│   ├── restore_boot.sh             # 刷回原始 boot_a
│   └── trigger_cve_2024_31317.sh   # 原始系统阶段获取 uid=1000(system) shell
└── tools/build_patched_boot.py     # 可复现的 boot image v2 补丁构建脚本
```

> 说明：本项目 root 用的是 **APatch / KernelPatch**，不是 Magisk；只是在
> `/data/adb/modules/<id>` 下使用 Magisk 兼容的模块格式。电源键功能（keylayout
> bind mount、daemon、暂停媒体、STR/待机选择属性）全部封装在 APatch 模块
> `powerkey_screenoff` 中；root 本身与网口 fastboot 属于更早的 `boot_a` 基线修改。

## 复现步骤（当前 APatch 最终方案）

前置：已 root（APatch 的 `su`，或历史 adb root）可读 `boot_a`；APatch Manager APK：
`https://github.com/bmax121/APatch/releases/download/11307/APatch_11307_6ccd02f_HEAD-release-signed.apk`。

```bash
# 1) 提取设备文件（需要 root/adb root 或 su 可用；脚本会自动检测）
ADB_SERIAL=192.168.1.155:5555 ./scripts/extract_assets.sh device_dump
# device_dump/boot_a.img（原厂 boot）、plat_sepolicy.cil、mtk_gmac_mt5896.ko

# 2) 安装 APatch Manager（若尚未安装）
adb -s 192.168.1.155:5555 install -r APatch_11307_6ccd02f_HEAD-release-signed.apk

# 3) 生成去 adb-root + 网口 fastboot 的 boot，再用 KernelPatch 0.14.0 打内核补丁
SUPERKEY='<YourStrongKey>' ./scripts/build_apatch.sh device_dump
# 产物：build/boot_noroot_net.img、build/boot_apatch.img
# 期望 build/boot_apatch.img sha256 =
#   e10dca5a63833565e19a8a46ca847fb5c0899bfe08a20b3fd7d3c15a8d21b846
#   （[注] 需 SuperKey 一致且 netcfg 二进制由同版本 clang 编译；不同环境 hash 可能不同，功能等价）

# 4) 刷入 boot_a
./scripts/flash_via_adb.sh build/boot_apatch.img
# 或先进入网口 fastboot：
#   adb reboot fastboot
#   fastboot -s tcp:192.168.1.155:5554 flash boot_a build/boot_apatch.img

# 5) 重启并验证
adb -s 192.168.1.155:5555 reboot
adb -s 192.168.1.155:5555 wait-for-device
adb -s 192.168.1.155:5555 shell 'id; su -c id; getprop ro.debuggable; getprop ro.secure'
# 期望：id = uid=2000(shell)，su -c id = uid=0(root) context=u:r:magisk:s0，
#       ro.debuggable=0，ro.secure=1
```

首次安装 APatch 的流程：刷入带 APatch 内核补丁的 boot 后，打开 APatch Manager
（`am start -n me.bmax.apatch/.ui.MainActivity`），点“安装”系统补丁，等待生成
`/data/adb/apd` 与 `/data/adb/ap/`，此后 `su` 生效。SuperKey 不提交到仓库。

> 如果设备还没有任何 root：先用 `./scripts/trigger_cve_2024_31317.sh
> system_drmrpc` 获取 `uid=1000(system)` shell（group 1026=drmrpc，可读
> `uenv`；group 1000=system 可写 `boot_a`），备份原厂 boot 后再执行上述步骤。

### 备选：构建旧的 adb-root 变体

```bash
# 需要 stock boot + plat_sepolicy.cil + gmac module
./scripts/build.sh device_dump     # 输出 build/boot_a_patched.img (sha256 2deff631...)
```

## 使用方法

普通 adb shell 现在是 uid 2000 shell（不是 root）：

```bash
adb -s 192.168.1.155:5555 shell su -c 'id'
adb -s 192.168.1.155:5555 shell su -c 'ls /data/adb/ap'
```

APatch Manager 已装（`me.bmax.apatch`），可在电视上用鼠标/遥控器打开并授权 App。

### 电源键单点直接待机、长按 2 秒原厂菜单（已部署，APatch 模块）

原厂 `key 116 POWER` 会走 Android `PhoneWindowManager`；本机
`persist.sys.tofac_mode=M`（由 TVServices 按 TIL 配置设置）会让电源键跳过原厂
待机选择界面，直接进入 `HisensePowerManagerService.powerPress()`（此前因为
`str_default_switch=1` 直接进入 STR 断网待机）。现在通过 APatch 模块
`powerkey_screenoff` 2.5：

- post-fs-data 阶段 bind mount 修改后的
  `/vendor/usr/keylayout/Vendor_0018_Product_0001.kl`：`key 116 FUNCTION`
  （不能用 `F13`，Android 11 keylayout 不接受会导致整份文件回退 Generic.kl；
  也不能用 `BUTTON_1`，Generic.kcm 会把它 fallback 成 DPAD_CENTER，按电源键会点开桌面聚焦卡片）
- root daemon 监听 `/dev/input/event0`：
  - **单击（<2 秒）**：清除 TVBox 状态属性、暂停媒体（`cmd media_session dispatch pause`
    + `input keyevent KEYCODE_MEDIA_PAUSE`），再广播原厂
    `com.hisense.tvbox.CONTROL_SCREEN --ei type 0` → 立即关闭背光/面板
    （`init.svc.drawblack=running`），Android 保持 `Awake`，网络/adb/后台继续运行；
    随后记录当前前台 task 并发送 `KEYCODE_HOME` 把它临时切到后台（对忽略媒体键、
    无 MediaSession 的视频 App 如云视听小电视也能真正暂停播放）；唤醒时在亮屏前用
    `am task lock <id>` / `lock stop` 恢复原 task，再执行 `CONTROL_SCREEN type=1`
  - 本机是 Android TV 定制系统，没有 Android 锁屏（`deviceHasKeyguard=false`、
    `lockscreen.disabled=1`）；且还原 `POWER` 键 + 关 STR 会被 Hisense
    `powerPress()` 直接关机，所以不能简单改成“手机锁屏”
  - **长按满 2 秒**：调用原厂 `ViewService` 入口
    `am start-foreground-service -n com.hisense.electronictutorial/.service.ViewService -a com.hisense.tvbox.ENTRY`
    → 显示原厂“待机选择”界面（`息屏智音 / 关机 / 重启`，本机无艺术画廊支持）；
    菜单内用方向键选择、OK 确认，按返回键退出；原厂界面自带 20 秒无操作自动关机倒计时
  - **息屏期间**：daemon `EVIOCGRAB` 独占 `event0`，下一个任意遥控键只用于唤醒：
    清除 `sys.tvbox.state`/`sys.aicloud.state` 并广播原厂
    `com.hisense.tvbox.CONTROL_SCREEN --ei type 1` 恢复屏幕，**保留息屏前的前台 App**
    （不再发送 `com.hisense.tvbox.EXIT`，避免 `com.hisense.tvbox_entry` 触发
    桌面 AppSwitch 把前台永久切回主页）；若息屏时把前台 task 临时切过后台，
    会在亮屏前恢复该 task；同时吞掉该键避免误触前台 App
  - 菜单打开时单击电源键会先关闭菜单再直接息屏；避免原厂双击电源键直接关机
- 所有电源键相关持久设置都由模块 `service.sh` 开机自动写入（模块自包含）：
  `persist.sys.tvbox.enable=1`、`persist.sys.str_default_switch=0`、
  `persist.sys.str_user_switch=0`，并在 `sys.boot_completed=1` 后写入
  `settings put global str_switch_enabled 0`；不修改 `persist.sys.tofac_mode=M`
  （daemon 直接调用原厂 ViewService/CONTROL_SCREEN，绕过该限制）

```bash
# 重建并安装（详见 docs/powerkey.md）
./scripts/build_powerkey_module.sh
./scripts/install_powerkey_module.sh
adb -s 192.168.1.155:5555 reboot

# 验证：keylayout 生效且不是 Generic.kl；daemon 运行；按电源键后仍能 ping 通
adb -s 192.168.1.155:5555 shell 'dumpsys input | grep -A16 "Hisense Smart TV IR Receiver" | grep KeyLayoutFile'
```

卸载模块并恢复原厂 STR：`apd module uninstall powerkey_screenoff`，清理
`/data/adb/powerkey_screenoff`，`setprop persist.sys.str_default_switch 1` 后重启。
完整说明见 [`docs/powerkey.md`](docs/powerkey.md)。

### 网口 Fastboot

电视正常系统与 fastbootd 都使用 `eth0` 静态地址 `192.168.1.155/24`
（手机/电脑需同 IPv4 网段；fastboot over TCP 只支持 IPv4）：

```bash
adb -s 192.168.1.155:5555 reboot fastboot
# 约 10 秒后
fastboot -s tcp:192.168.1.155:5554 getvar all
fastboot -s tcp:192.168.1.155:5554 flash boot_a build/boot_apatch.img
fastboot -s tcp:192.168.1.155:5554 reboot
# 或
./scripts/fastboot_net.sh 192.168.1.155 getvar product
```

注意：`fastboot devices` 对网络设备可能不输出列表，但带 `-s tcp:` 的命令正常；
这是明文无鉴权 TCP 5554，仅用于可信局域网；recovery UI 实测可用遥控器操作。
自定义 IP：改 `netcfg/netcfg.c` 中 `192.168.1.155`/`255.255.255.0` 后重编并重建。

## 恢复原厂 boot_a

```bash
./scripts/restore_boot.sh /path/to/boot_a_original_backup.img
# 或进网口 fastboot：
fastboot -s tcp:192.168.1.155:5554 flash boot_a boot_a_original_backup.img
fastboot -s tcp:192.168.1.155:5554 reboot
```

恢复后 APatch root、网口 fastboot 配置全部消失。官方 OTA 覆盖 `boot_a` 效果相同。
原厂备份在电视 `/data/system/boot_a_original_backup.img` 与本地 `device_dump/`。

## 参考漏洞

| CVE | 说明 | 适用性 |
|---|---|---|
| CVE-2024-31317 | Android Zygote 命令注入（2024-06 前补丁，ADB 有 `WRITE_SECURE_SETTINGS` 即可），本机实测可拿到 `uid=1000(system)` | ✅ 首次未 root 时用于写 `boot_a` |
| CVE-2023-20938 | Binder UAF，内核 5.4.190 缺少修复符号 `binder_release_entire_buffer`，有公开 PoC（需适配 arm64/5.4） | ⚠️ 潜在可用，未使用 |
| CVE-2022-38181 / CVE-2022-22706 | Mali-G52 Bifrost kbase r32p1，`/dev/mali0` 0666，有公开 PoC | ⚠️ 潜在可用，未使用 |
| overlayfs/nftables 类 | 内核未开 `CONFIG_USER_NS`、`CONFIG_NF_TABLES`，不可用 | ❌ |

详见 [`docs/research.md`](docs/research.md)。

## 安全与风险提示

- APatch SuperKey 权限高于 root，不要提交/泄露；管理器签名校验被改动可能导致 su 失效
- 网口 fastboot TCP 5554 无认证，刷完务必回 Android，不要暴露到公网
- `boot_b` 为空：`boot_a` 镜像损坏会无法启动，需要 U-Boot/UART/BROM 救砖
- 本仓库不含厂商二进制与 APatch APK；`device_dump/`、`build/`、`*.img/*.ko/*.cil` 已 `.gitignore`
- 原厂 boot_a 备份保留在 `/data/system/boot_a_original_backup.img`（电视）与 `~/cve_research/boot_a.img`（本地）
