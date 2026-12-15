# 电源键调出原厂“待机选择”菜单（含仅关屏）

目标：按遥控器电源键时**调出 Hisense/VIDAA 原厂的待机选择界面**（不是 Android
GlobalActions 菜单）；选择界面里的“息屏智音/关屏”只关闭屏幕/背光，**Android 系统、
CPU、网络、音频、adb、后台任务继续运行**（不进入 STR 待机）；再按任意遥控键退出息屏
状态并恢复原来的前台画面，且不会把唤醒键传给前台 App。

## 原厂行为与根因

- 红外接收器是 `/dev/input/event0`（`Hisense Smart TV IR Receiver`），电源键原始
  kernel 事件为 `EV_KEY KEY_POWER (116)`。
- `/vendor/usr/keylayout/Vendor_0018_Product_0001.kl` 把 `key 116` 映射为 Android
  `POWER`（KEYCODE_POWER=26）。
- 原厂 `PhoneWindowManager.interceptPowerKeyDownInternal()` 的待机选择菜单路径需要：
  `persist.sys.tofac_mode != "M"`、`persist.sys.factory.mode != 1`、
  `persist.sys.tvbox.enable != 0`、`sys.tvbox.state == 0`、`sys.child.reminder == 0`、
  `persist.sys.vod.kidsmode != 1`、非 fake standby、OLED protect 条件满足、
  `persist.sys.hdmiout.mode == 0`、`device_provisioned == 1`、`sys.factory.do_ok != 1`
  等，随后调用 `startTvboxAnim()`：向
  `com.hisense.electronictutorial/.service.ViewService` 发送
  `com.hisense.tvbox.ENTRY`。
- 本机 `persist.sys.tofac_mode=M`（`TVServices` 的 `BaseService.initAPP` 按 TIL
  配置 `TIL_TOFAC_MODE` 每次开机写入），且此前 `persist.sys.tvbox.enable=0`
  （电视设置“遥控器待机=直接待机”），所以原厂电源键会跳过菜单直接走
  `HisensePowerManagerService.powerPress()`；又因 `str_default_switch=1` 进入
  **STR 待机（Suspend-to-RAM）**，关背光/面板、关网口 PHY、挂起系统。
- 原厂待机选择界面实际位于 `com.hisense.electronictutorial`（HisenseElectronicinstruction
  APK）的 `com.hisense.moonlightmode.view.SoundBoxAnimationView`。本机实测打开后显示
  `息屏智音 / 关机 / 重启`（底部提示“如果希望按待机键直接关机，可到【设置>通用>开关机设置>遥控器待机】更改设置。”）。
  艺术画廊需要机型支持并安装对应应用（`ro.his.artsource_support` /
  `isArtTvSupport` / 艺术电视应用），本机原厂布局未显示该项。
- 本机 `HelpUtils.isLcdStandbyMode()` 为 false、`isMoonSuport` 为 true（Instruction
  版本 3.x 起），选择“息屏智音”走原厂 TVBox/息屏流程：`sys.tvbox.state=1`，
  广播 `com.hisense.tvbox.CONTROL_SCREEN --ei type 0 --ei state 1`，
  `SystemManager.setScreenShutdownState(false, audio_on, mode)` +
  `init.svc.drawblack=running`，不走 Android 休眠/STR，网络与 adb 保持在线。
- 原厂界面由电源键触发时自带 20 秒无操作倒计时，倒计时结束会发送
  `com.hisense.tv.do_shutdown --ei triggerMode 0` 真正关机；按遥控器返回键可退出界面。

## 实现方案

APatch 模块 `powerkey_screenoff`（当前版本 2.0 / versionCode 8，不修改 `vendor`
分区，不改 boot）：

1. **keylayout 重映射（post-fs-data 阶段 bind mount）**
   - 用模块目录里的 `Vendor_0018_Product_0001.kl` bind mount 覆盖
     `/vendor/usr/keylayout/Vendor_0018_Product_0001.kl`。
   - 只改一行：`key 116 POWER` → `key 116 FUNCTION`。
   - 这样 Android 侧永远收不到 `KEYCODE_POWER`，避免在 `tofac_mode=M` 或异常状态下
     误走 `powerPress()`（STR 或直接关机）；同时保留原厂其余按键映射。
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
   - 亮屏正常状态（`sys.tvbox.state` 为空/0）下，检测到电源键**松开**后调用原厂
     `ViewService` 入口：
     ```sh
     am start-foreground-service \
       -n com.hisense.electronictutorial/.service.ViewService \
       -a com.hisense.tvbox.ENTRY
     ```
     和 `PhoneWindowManager.startTvboxAnim()` 的调用完全一致，显示原厂待机选择界面；
     `sys.vt.standby.show=1`，窗口为 `com.hisense.electronictutorial`。
     选择“息屏智音”或“重启/关机”均由原厂 Instruction APK 自己处理。
   - 若按键时 `sys.tvbox.state` 非 0（例如息屏/TVBox 模式残留），发送原厂退出广播
     `am broadcast -a com.hisense.tvbox.EXIT --ei keyCode 26`，等价于原厂
     `PhoneWindowManager` 在 TVBox 模式下对电源键的处理。
   - 屏幕关闭期间（`init.svc.drawblack=running`）daemon 一直 `EVIOCGRAB` 独占
     `event0`：下一个**任意遥控键按下**只用于唤醒，发送
     `com.hisense.tvbox.EXIT --ei keyCode 26` 退出 `sys.tvbox.state=1` 并触发原厂
     `controlScreen(1, ...)` 恢复背光/画面；等屏幕亮起、按键松开后释放 `EVIOCGRAB`。
     唤醒键不会传给前台 App（避免误触）。`poll` 超时会同步屏幕状态，避免外部
     关/开屏后 grab 状态不同步。
   - 日志：`/data/adb/powerkey_screenoff/daemon.log`；
     锁文件：`/data/adb/powerkey_screenoff/daemon.lock`。
   - 说明：daemon 直接调用原厂 ViewService，因此**无需修改 `persist.sys.tofac_mode`**
     （仍保持 M，不影响工厂/工程模式其他行为）。`persist.sys.tvbox.enable=1`
     与电视设置“遥控器待机=待机选择”一致。

3. **关闭 STR 兜底**
   以下持久属性写入后重启仍保留（本机已设置）：
   ```bash
   su -c 'setprop persist.sys.str_default_switch 0'
   su -c 'setprop persist.sys.str_user_switch 0'
   su -c 'settings put global str_switch_enabled 0'
   su -c 'setprop persist.sys.tvbox.enable 1'
   ```
   `HisensePowerManagerService.powerPress()` 中 `strOn = (str_default_switch==1 ||
   str_user_switch==1)`；两者都为 0 时不再走 STR。由于电源键已被 keylayout/daemon
   接管，不会走到它的 `shutdown()` 分支。
   注意：不要在关闭 STR 后又让 Android 直接收到 `KEYCODE_POWER`（例如
   `input keyevent 26`，它绕过 keylayout）；那会触发 Hisense 的关机路径而不是菜单。

## 原厂菜单操作与测试结果

实测流程（用原始 `event0` 注入模拟遥控器）：

1. 亮屏按电源键（注入 raw `116`）→ 弹出原厂界面（`sys.vt.standby.show=1`，
   `Window{... com.hisense.electronictutorial}`）；界面显示 `息屏智音 / 关机 / 重启`。
2. 按返回键（raw `158` → `KEYCODE_BACK`）→ 界面退出，`sys.vt.standby.show=0`，
   电视保持开机。
3. 电源键打开界面后按左键（raw `105` → `DPAD_LEFT`）再按确定（raw `28` →
   `DPAD_CENTER`）选择“息屏智音”：
   - `sys.tvbox.state=1`、`init.svc.drawblack=running`；
   - `mWakefulness=Awake`，`ping 192.168.1.155` 与 adb 正常，后台/前台 App 保持；
   - daemon 自动 `EVIOCGRAB 1` 占用 `event0`。
4. 息屏后按电源键（raw `116`）或任意键（如设置键 raw `188`）：
   - daemon 发 `com.hisense.tvbox.EXIT --ei keyCode 26` 唤醒；
   - `sys.tvbox.state=0`、`init.svc.drawblack=stopped`，屏幕/背光恢复；
   - 唤醒键被吞掉，不会误开设置/点开卡片；前台仍是原来的桌面/App；
   - 之后释放 grab，网络/adb 正常。
5. 设置键（raw `188` → `KEYCODE_SETTINGS`）仍能打开右侧 `QuickSettingsPage`
   （窗口 `com.hisense.framework.page.PageWindow`），返回键可关闭；其余按键映射未动。
6. 关机功能在原厂菜单选择“关机”或 20 秒倒计时结束后会广播
   `com.hisense.tv.do_shutdown` 真正断电（测试中因未操作菜单触发了 20 秒自动关机，
   需要物理遥控器/电源键重新开机）；重启项走原厂 `shutdownType=reboot`。

> ⚠️ 注意：原厂待机选择界面自带 **20 秒无操作自动关机**。打开菜单后请在 20 秒内用
> 方向键操作，或按返回键退出；不要在菜单停留。

## 文件

```
powerkey/
├── powerkey_screenoff.c              # evdev 守护进程源码（调 ViewService 原厂菜单 + 息屏唤醒/退出）
├── Vendor_0018_Product_0001.kl       # 仅 key 116 改为 FUNCTION 的 keylayout
├── module/
│   ├── module.prop
│   ├── customize.sh                  # 设置模块文件权限
│   ├── post-fs-data.sh               # bind mount keylayout
│   └── service.sh                    # nohup 启动 daemon
└── tests/inject_key.c                # 测试用：向 event0 注入一次按键（down+SYN/up+SYN）
scripts/
├── build_powerkey_module.sh          # 宿主编译 daemon 并打包 build/powerkey_screenoff.zip
└── install_powerkey_module.sh        # push + apd module install + 设置 STR/tvbox 属性
```

## 构建、安装、验证

```bash
# 1) 构建模块 zip（Termux 的 aarch64-linux-android-clang）
./scripts/build_powerkey_module.sh
# 产物：build/powerkey_screenoff.zip

# 2) 安装并写入关闭 STR / 打开待机选择设置（需要 APatch root）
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

# 属性已持久化
adb -s $ADB shell 'for p in persist.sys.tvbox.enable persist.sys.str_default_switch persist.sys.str_user_switch persist.sys.tofac_mode; do echo "$p=$(getprop $p)"; done'
# -> 1 / 0 / 0 / M

# daemon 在运行
adb -s $ADB shell 'su -c "ps -ef | grep powerkey_screenoff; cat /data/adb/modules/powerkey_screenoff/module.prop; tail -8 /data/adb/powerkey_screenoff/daemon.log"'

# 用原始 event0 注入模拟遥控器电源键（不要用 input keyevent 26，它会绕过 keylayout）
aarch64-linux-android-clang -O2 -o inject_key powerkey/tests/inject_key.c
adb -s $ADB push inject_key /data/local/tmp/inject_key
adb -s $ADB shell 'su -c "chmod 755 /data/local/tmp/inject_key"'
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 116"'
# 1.5 秒后应看到原厂菜单：
adb -s $ADB shell 'getprop sys.vt.standby.show; dumpsys window windows | grep -E "com.hisense.electronictutorial|Window #1"'

# 如果只是测试界面，20 秒内按返回键退出（raw 158 -> BACK）
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 158"'

# 测试“息屏智音”（在 20 秒内：左键 105，再确定 28）
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 116"'
sleep 1.5
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 105"'
sleep 0.5
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 28"'
sleep 4
# 屏幕/背光应黑：init.svc.drawblack=running, sys.tvbox.state=1；
# 但网络、adb 仍正常，mWakefulness=Awake
ping -c 2 192.168.1.155
adb -s $ADB shell 'su -c "getprop init.svc.drawblack; getprop sys.tvbox.state; dumpsys power | grep -E \"mWakefulness=\""'
# 再按任意遥控键（或电源键 116）恢复画面并退出 TVBox 状态
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 116"'
sleep 3
adb -s $ADB shell 'getprop sys.tvbox.state; getprop init.svc.drawblack'
# -> 0 / stopped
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
`persist.sys.tvbox.enable` 可在电视设置“通用 > 开关机设置 > 遥控器待机”改为直接待机。
本方案不触碰 boot / recovery / APatch / 网口 fastboot。
