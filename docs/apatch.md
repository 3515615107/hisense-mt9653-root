# APatch / KernelPatch 实测记录（替代 adb root）

目标：用 APatch（KernelPatch）给 5.4.190 非 GKI 内核打补丁获取 root，
成功后去掉 boot ramdisk 里的 adb root（`force_debuggable` + `adb_debug.prop`）
以及 cmdline 里的 `androidboot.verifiedbootstate=orange`，只保留网口 fastboot。

## 结果：成功

最终刷入的 `boot_a`（`boot_apatch_noroot.img`）SHA-256：

```
e10dca5a63833565e19a8a46ca847fb5c0899bfe08a20b3fd7d3c15a8d21b846
```

启动后验证：

- `adb shell id` → `uid=2000(shell) gid=2000(shell)`（不再是 adb root）
- `getprop ro.debuggable` = `0`，`getprop ro.secure` = `1`
- `getprop ro.boot.verifiedbootstate` 为空，cmdline 恢复原厂
  `androidboot.boot_devices=1c660000.mtk-mmc-fcie buildvariant=user`
- `su -c id` → `uid=0(root) gid=0(root) groups=0(root) context=u:r:magisk:s0`
  （APatch/KernelPatch 提供的 `/system/bin/su`）
- 内核日志有 KernelPatch 标记：
  - `[+] KP I commit_common_su ... to_uid: 0 ...`
  - `KP trusted manager refresh success uid=10060`（APatch 管理器 `me.bmax.apatch`）
- 网口 fastboot 仍正常：`adb reboot fastboot` 后
  `fastboot -s tcp:192.168.1.155:5554 getvar product` 返回 `MT9653`
- APatch Manager APK 安装在电视上（`me.bmax.apatch`，版本 11307 / KernelPatch 0.14.0），
  首次打开后自动识别 KernelPatch，并安装“系统补丁”生成：
  `/data/adb/apd`、`/data/adb/ap/{bin,log,package_config,su_path,version}`

## 为什么 APatch 可行

- APatch 的 KernelPatch 只需要**已有的 boot.img**，不需要内核源码；
  支持 arm64 Linux 3.18–6.12（非 GKI 也可）
- 设备内核配置满足要求：`CONFIG_KALLSYMS=y`、`CONFIG_KALLSYMS_ALL=y`
  （`/proc/config.gz` 可读）
- 本机原厂 bootloader `verify=n`、无 AVB/verity，可以直接启动修改后的内核

## 修补命令

工具：`KernelPatch 0.14.0` 的 `kptools-android` 与 `kpimg-android`
（官方 release：`https://github.com/bmax121/KernelPatch/releases/tag/0.14.0`，
本仓库不提交这些二进制，由 `scripts/build_apatch.sh` 下载到 `build/kp/`）。

1. 先构建“去 adb root + 保留网口 fastboot”的 boot 镜像：

```bash
make -C netcfg
python3 tools/build_patched_boot.py --no-adb-root \
  --stock-boot device_dump/boot_a.img \
  --gmac-module device_dump/mtk_gmac_mt5896.ko \
  --netcfg netcfg/netcfg \
  -o build/boot_noroot_net.img
```

这个镜像的 ramdisk 只包含：
- `lib/modules/mtk_gmac_mt5896.ko`
- `/netcfg`
- `init.recovery.mt9653.rc` 的 `fastbootd.protocol tcp` / `insmod` / `exec`
没有 `force_debuggable`、`adb_debug.prop`、`userdebug_plat_sepolicy.cil`，
cmdline 也不再追加 `verifiedbootstate=orange`。

2. 用 kptools 修补内核（直接支持 Android boot image v2 自动解包/重打包）：

```bash
./kptools-android -p --image build/boot_noroot_net.img \
  --skey '<YourSuperKey>' --kpimg kpimg-android \
  --out build/boot_apatch.img
```

也可以直接跑脚本：

```bash
SUPERKEY='<YourSuperKey>' ./scripts/build_apatch.sh device_dump
```

kptools 输出（本机实测）：

```
[+] detected Android boot image, patching kernel in place
[+] Kernel size: 26094080, Header Version: 2, Offset: 2048
[+] linux_banner ... 5.4.190-g2190a49b43d9-dirty-ab86
[+] is_gki: false
[?] can't find arm64 relocation table
[+] try kallsyms_offsets first for 64-bit relative-base kernel
[?] no symbol: memblock_phys_free -> memblock_free
[?] no symbol: kernel_init -> kernel_init$c723d188eccfb09f630b36bef77648ac
[?] no symbol: report_cfi_failure / __cfi_slowpath_diag (kernel 无 CFI)
[+] layout kimg ... kpimg ...
[+] Repack completed
```

修补后校验：
- kernel 由 26,094,080 字节变为 26,395,248 字节（末尾追加 kpimg + kpatch）
- ramdisk 与 dtb 字节完全不变
- boot header cmdline 保持原厂
- kptools `-l -i <extracted_patched_kernel>` 显示 `patched=true`、
  `kpimg version=0xe00`、`config=android,release`、`arch=arm64`

3. 安装 APatch Manager APK（11307）并刷入 boot：

```bash
adb install -r APatch_11307_6ccd02f_HEAD-release-signed.apk
./scripts/flash_via_adb.sh build/boot_apatch.img   # 需当时 adb 还是 root
adb reboot
```

顺序说明：本次先在保留 adb root 的 boot 上刷了 kptools 修补后的内核，
安装并打开 APatch 管理器、点“安装”系统补丁（生成 `/data/adb/apd` 等），
确认 `su -c id` 生效后，再刷入“去 adb root”的最终镜像。
如果直接刷最终镜像，APatch Manager 的首次安装/初始化可通过应用界面完成
（需要给 Manager 授予 root，或先临时用 adb root 引导一次）。

## 注意

- SuperKey 是 APatch 的最高权限凭据，**不要提交到仓库**；
  本次实测使用的 SuperKey 另行告知，可在 APatch Manager 中重置或重新修补
- APatch 依赖 `me.bmax.apatch` 管理器签名校验 trusted manager；
  卸载/替换管理器 APK 可能导致 su 不可用
- `su` 由 KernelPatch 注入到 `/system/bin/su`（实际是伪路径/hook），
  在 adb shell 里执行 `su -c 'id'` 得到 `context=u:r:magisk:s0`
- 去 adb root 后：`adb root` 不再可用，普通 adb 是 uid 2000 shell；
  需要 root 命令时使用 `adb shell su -c '<cmd>'`
- 官方 OTA 覆盖 `boot_a` 会同时移除 APatch 内核补丁与网口 fastboot 配置；
  备份文件：原厂 `/data/system/boot_a_original_backup.img`、
  最终 APatch 镜像 `build/boot_apatch.img`（本地）
