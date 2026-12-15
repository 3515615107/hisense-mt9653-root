# 电源键仅关屏（不进 STR 待机）

目标：按一下遥控器电源键只关闭屏幕/背光，**Android 系统、CPU、网络、音频、
adb、后台任务继续运行**；再按任意遥控键恢复画面，且不会把唤醒键传给前台 App。

## 原厂行为与根因

- 红外接收器是 `/dev/input/event0`（`Hisense Smart TV IR Receiver`），按电源键时
  kernel 上报 `EV_KEY KEY_POWER (116)`。
- `/vendor/usr/keylayout/Vendor_0018_Product_0001.kl` 把 `key 116` 映射为 Android
  `POWER`（KEYCODE_POWER=26）。
- `PhoneWindowManager` → `HisensePowerManagerService.powerPress()` →
  `doTvShutdownProcess()`：因为 `persist.sys.str_default_switch=1`，会进入
  **STR 待机（Suspend-to-RAM）**：关背光/面板、关网口 PHY、挂起系统；唤醒后
  看起来像“秒开机”。这期间网络/adb/后台都会停掉。

## 实现方案

APatch 模块 `powerkey_screenoff`（不修改 `vendor` 分区，不改 boot）：

1. **keylayout 重映射（post-fs-data 阶段 bind mount）**
   - 用模块目录里的 `Vendor_0018_Product_0001.kl` bind mount 覆盖
     `/vendor/usr/keylayout/Vendor_0018_Product_0001.kl`。
   - 只改一行：`key 116 POWER` → `key 116 FUNCTION`。
   - 为什么用 `FUNCTION`：Android 11 的 keylayout 解析器不接受 `F13`
     （日志 `KeyLayoutMap: ... Expected key code label, got 'F13'`），整份文件解析失败
     会回退到 `/system/usr/keylayout/Generic.kl`，导致设置键等其他自定义键位失效，
     且电源键又回到 `POWER` 触发 STR。也不能用 `BUTTON_1`：`/system/usr/keychars/Generic.kcm`
     把 `BUTTON_1` 的 base 映射成 `fallback DPAD_CENTER`，按电源键会被前台桌面/IME
     当成确认键，直接点开当前聚焦的卡片（例如把首页推荐位“天翼云游戏”打开）。
     `FUNCTION` 是合法的 keylayout label（Android `KEYCODE_FUNCTION=119`），
     不在 KCM 里绑定字符/DPAD，实测系统、桌面、输入法都不对它动作。
   - bind mount 在 APatch post-fs-data 阶段执行，早于 zygote/InputReader 读取
     keylayout；模块自带的 `post-fs-data.sh` 幂等，已生效时跳过。

2. **root 守护进程 `/data/adb/modules/powerkey_screenoff/powerkey_screenoff`**
   - 等 `sys.boot_completed=1`（并在开机 45 秒内额外等 15 秒，等 TVServices 的
     `KeyCodeIntentHandler` 连接好 SystemManager/AudioManager）。
   - 监听 `/dev/input/event0` 原始事件（看到的是重映射前的 `KEY_POWER=116`）。
   - 亮屏时检测到电源键**松开**后：
     1. `EVIOCGRAB` 独占 `event0`；
     2. 广播 `com.hisense.tvbox.CONTROL_SCREEN`，`type=0`。
   - `CONTROL_SCREEN type=0` 是电视自带的“关屏”能力（`SystemRemoteServiceHandler`）：
     - `SystemManager.setScreenShutdownState(false, audio_on=true, mode=2)`
     - `ctl.start drawblack`（黑色 Surface 遮挡）
     - TIL 关背光/面板；不调用 Android PowerManager 睡眠，不进入 STR；
     - 音频保持不静音；`mWakefulness` 保持 `Awake`，网络/adb/后台正常；
   - 屏幕关闭期间 daemon 一直独占 `event0`：下一个**任意遥控键按下**（包括电源键）
     只用于 `CONTROL_SCREEN type=1` 恢复背光/画面，然后释放 `EVIOCGRAB`；
     唤醒键不会传给前台 App（避免误触）。`poll` 超时会同步屏幕状态，避免外部
     关/开屏后 grab 状态不同步。
   - 日志：`/data/adb/powerkey_screenoff/daemon.log`；
     锁文件：`/data/adb/powerkey_screenoff/daemon.lock`。

3. **关闭 STR 兜底**
   以下持久属性写入后重启仍保留（本机已设置）：
   ```bash
   su -c 'setprop persist.sys.str_default_switch 0'
   su -c 'setprop persist.sys.str_user_switch 0'
   su -c 'settings put global str_switch_enabled 0'
   ```
   `HisensePowerManagerService.powerPress()` 中 `strOn = (str_default_switch==1 ||
   str_user_switch==1)`；两者都为 0 时不再走 STR。由于电源键已被 keylayout/daemon
   接管，不会走到它的 `shutdown()` 分支。
   注意：不要在关闭 STR 后又让 Android 直接收到 `KEYCODE_POWER`（例如
   `input keyevent 26`，它绕过 keylayout）；那会触发 Hisense 的关机路径而不是 STR。

## 文件

```
powerkey/
├── powerkey_screenoff.c              # evdev 守护进程源码
├── Vendor_0018_Product_0001.kl       # 仅 key 116 改为 FUNCTION 的 keylayout
├── module/
│   ├── module.prop
│   ├── customize.sh                  # 设置模块文件权限
│   ├── post-fs-data.sh               # bind mount keylayout
│   └── service.sh                    # nohup 启动 daemon
└── tests/inject_key.c                # 测试用：向 event0 注入一次按键（down+SYN/up+SYN）
scripts/
├── build_powerkey_module.sh          # 宿主编译 daemon 并打包 build/powerkey_screenoff.zip
└── install_powerkey_module.sh        # push + apd module install + 设置 STR 属性
```

## 构建、安装、验证

```bash
# 1) 构建模块 zip（Termux 的 aarch64-linux-android-clang）
./scripts/build_powerkey_module.sh
# 产物：build/powerkey_screenoff.zip

# 2) 安装并写入关闭 STR 的属性（需要 APatch root）
./scripts/install_powerkey_module.sh
# 3) 重启电视使模块和 keylayout 生效
adb -s 192.168.1.155:5555 reboot
```

重启后验证：

```bash
ADB=192.168.1.155:5555

# keylayout 已生效（必须是 vendor 文件而不是 Generic.kl）
adb -s $ADB shell 'su -c "grep -n \"key  116\" /vendor/usr/keylayout/Vendor_0018_Product_0001.kl"'
# -> 41:key  116  FUNCTION
adb -s $ADB shell 'dumpsys input | grep -A16 "Hisense Smart TV IR Receiver" | grep KeyLayoutFile'
# -> /vendor/usr/keylayout/Vendor_0018_Product_0001.kl

# daemon 在运行
adb -s $ADB shell 'su -c "ps -AZ | grep powerkey_screenoff; tail -5 /data/adb/powerkey_screenoff/daemon.log"'

# STR 属性已持久化
adb -s $ADB shell 'getprop persist.sys.str_default_switch; getprop persist.sys.str_user_switch'
# -> 0 0

# 按一下物理遥控器电源键后应看到：屏幕/背光黑，但网络与 adb 仍在，
# init.svc.drawblack=running，mWakefulness=Awake，无 STR 日志
ping -c 2 192.168.1.155
adb -s $ADB shell 'su -c "getprop init.svc.drawblack; dumpsys power | grep -E \"mWakefulness=\"; getprop sys.str_suspend_times"'
# 再按任意遥控键：画面/背光恢复，drawblack 变为 stopped，且该键不会触发 App 操作
```

也可不按遥控器，用 `powerkey/tests/inject_key.c` 编译的测试工具向 event0 注入一次
原始按键（模拟遥控器，不走 `input keyevent`）：

```bash
aarch64-linux-android-clang -O2 -o inject_key powerkey/tests/inject_key.c
adb -s 192.168.1.155:5555 push inject_key /data/local/tmp/inject_key
adb -s 192.168.1.155:5555 shell 'su -c "chmod 755 /data/local/tmp/inject_key; /data/local/tmp/inject_key 116"'
# 116 = KEY_POWER；188 = 设置键（用于验证设置键已恢复）
```

## 卸载 / 恢复原厂行为

```bash
# 禁用或卸载 APatch 模块（disable 后重启也不加载；uninstall 彻底移除）
adb -s 192.168.1.155:5555 shell "su -c '/data/adb/apd module disable powerkey_screenoff'"
# 或
adb -s 192.168.1.155:5555 shell "su -c '/data/adb/apd module uninstall powerkey_screenoff'"

# 清理 daemon 状态目录（可选）
adb -s 192.168.1.155:5555 shell "su -c 'rm -rf /data/adb/powerkey_screenoff'"

# 恢复原厂 STR 设置（原厂默认 str_default_switch=1, str_user_switch=0）
adb -s 192.168.1.155:5555 shell "su -c 'setprop persist.sys.str_default_switch 1; setprop persist.sys.str_user_switch 0'"

adb -s 192.168.1.155:5555 reboot
```

重启后没有 bind mount，`/vendor` 原文件恢复为 `key 116 POWER`；STR 也恢复原厂行为。
本方案不触碰 boot / recovery / APatch / 网口 fastboot。
