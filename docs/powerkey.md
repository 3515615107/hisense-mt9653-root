# 电源键：单点直接息屏待机，长按 2 秒原厂待机选择菜单

目标：
- **单击遥控器电源键（<2 秒）**：直接关闭屏幕/背光进入息屏待机，不显示菜单；
  **Android 系统、CPU、网络、音频、adb、后台任务继续运行**（不进入 STR 待机）。
- **长按遥控器电源键满 2 秒**：调出 Hisense/VIDAA 原厂“待机选择”界面
  （不是 Android GlobalActions 菜单）。
- 息屏后按任意遥控键恢复画面并退出息屏/TVBox 状态，且不会把唤醒键传给前台 App。

## 原厂行为与根因

- 红外接收器是 `/dev/input/event0`（`Hisense Smart TV IR Receiver`），电源键原始
  kernel 事件为 `EV_KEY KEY_POWER (116)`。
- `/vendor/usr/keylayout/Vendor_0018_Product_0001.kl` 把 `key 116` 映射为 Android
  `POWER`（KEYCODE_POWER=26）。
- 原厂 `PhoneWindowManager.interceptPowerKeyDownInternal()` 的原厂菜单路径需要：
  `persist.sys.tofac_mode != "M"`、`persist.sys.factory.mode != 1`、
  `persist.sys.tvbox.enable != 0`、`sys.tvbox.state == 0`、`sys.child.reminder == 0`、
  `persist.sys.vod.kidsmode != 1`、非 fake standby、OLED protect 条件满足、
  `persist.sys.hdmiout.mode == 0`、`device_provisioned == 1`、`sys.factory.do_ok != 1`
  等，随后调用 `startTvboxAnim()`：向
  `com.hisense.electronictutorial/.service.ViewService` 发送
  `com.hisense.tvbox.ENTRY`。
- 本机 `persist.sys.tofac_mode=M`（`TVServices` 的 `BaseService.initAPP` 按 TIL
  配置 `TIL_TOFAC_MODE` 每次开机写入），原厂电源键会跳过菜单直接走
  `HisensePowerManagerService.powerPress()`；又因 `str_default_switch=1` 进入
  **STR 待机（Suspend-to-RAM）**，关背光/面板、关网口 PHY、挂起系统。
- 原厂待机选择界面实际位于 `com.hisense.electronictutorial`（HisenseElectronicinstruction
  APK）的 `com.hisense.moonlightmode.view.SoundBoxAnimationView`。本机实测打开后显示
  `息屏智音 / 关机 / 重启`（底部提示“如果希望按待机键直接关机，可到【设置>通用>开关机设置>遥控器待机】更改设置。”）。
  艺术画廊需要机型支持并安装对应应用（`ro.his.artsource_support` /
  `isArtTvSupport` / 艺术电视应用），本机原厂布局未显示该项。
- 原厂关屏底层是广播 `com.hisense.tvbox.CONTROL_SCREEN --ei type 0`：
  `KeyCodeIntentHandler` 调用 `SystemManager.setScreenShutdownState(false, audio_on, mode)`，
  `init.svc.drawblack=running`、`sys.tvbox.state=1`；Android 保持 `Awake`，
  网络与 adb 在线。唤醒退出则用原厂广播
  `com.hisense.tvbox.EXIT --ei keyCode 26`（对应原厂 TVBox 模式下电源键退出路径）。
- 原厂界面由电源键触发时自带 20 秒无操作倒计时，倒计时结束会发送
  `com.hisense.tv.do_shutdown --ei triggerMode 0` 真正关机；按遥控器返回键可退出界面。

## 实现方案（模块 2.1 / versionCode 9）

APatch 模块 `powerkey_screenoff`（不修改 `vendor` 分区，不改 boot）：

1. **keylayout 重映射（post-fs-data 阶段 bind mount）**
   - 用模块目录里的 `Vendor_0018_Product_0001.kl` bind mount 覆盖
     `/vendor/usr/keylayout/Vendor_0018_Product_0001.kl`。
   - 只改一行：`key 116 POWER` → `key 116 FUNCTION`。
   - 这样 Android 侧永远收不到 `KEYCODE_POWER`，避免在 `tofac_mode=M` 或异常状态下
     误走 `powerPress()`（STR 或直接关机）；同时保留原厂其余按键映射。
   - 为什么用 `FUNCTION`：Android 11 的 keylayout 解析器不接受 `F13`
     （整份文件解析失败会回退 `Generic.kl`，设置键等其他键位失效，电源键又回到
     `POWER`）；也不能用 `BUTTON_1`（`Generic.kcm` fallback 成 `DPAD_CENTER`，
     按电源键会点开桌面聚焦卡片）。`FUNCTION`（KEYCODE_FUNCTION=119）合法且
     系统/桌面/输入法都不对它动作。

2. **root 守护进程 `/data/adb/modules/powerkey_screenoff/powerkey_screenoff`**
   - 等 `sys.boot_completed=1`（开机 45 秒内额外等 15 秒，等 TVServices 的
     `KeyCodeIntentHandler` 连接好 SystemManager/AudioManager）。
   - 监听 `/dev/input/event0` 原始事件（看到重映射前的 `KEY_POWER=116`）。
   - 用单调时钟区分按下/抬起与长按：
     - **单击（按下到抬起 < 2000ms）**：
       1. 设置 `sys.tvbox.state=1`；
       2. 通过 `cmd activity broadcast -a com.hisense.tvbox.CONTROL_SCREEN --ei type 0`
          直接关闭背光/面板（`init.svc.drawblack=running`），毫秒级响应；
       3. 设置 `sys.tvbox.state=1` 使后续唤醒走原厂 TVBox 退出流程。
     - **长按满 2000ms**：保持 `persist.sys.tvbox.enable=1`（如被改动会先设回），
       调用原厂 `ViewService` 入口：
       ```sh
       am start-foreground-service \
         -n com.hisense.electronictutorial/.service.ViewService \
         -a com.hisense.tvbox.ENTRY
       ```
       与 `PhoneWindowManager.startTvboxAnim()` 调用一致，显示原厂待机选择界面
       （`sys.vt.standby.show=1`，窗口 `com.hisense.electronictutorial`）。
       长按触发后继续按住/抬起均不会触发单击息屏。
     - **菜单打开时按电源键**：单击会先用 `input keyevent KEYCODE_BACK` 关闭原厂菜单，
       再执行直接息屏；长按则关闭菜单。避免原厂“再按一次电源键立即关机”的误触。
   - **息屏/TVBox 模式期间**：daemon 检测到 `init.svc.drawblack=running` 后
     `EVIOCGRAB` 独占 `event0`；下一个**任意遥控键按下**只用于唤醒：
     - 若 `sys.tvbox.state` 非 0，发送原厂
       `am broadcast -a com.hisense.tvbox.EXIT --ei keyCode 26` 退出息屏/TVBox
       状态并触发原厂 `controlScreen(type=1)` 恢复背光/画面；
     - 若 2.5 秒内屏幕未亮或 state 为 0，则兜底广播 `CONTROL_SCREEN --ei type=1`；
     - 屏幕亮起且按键松开后释放 `EVIOCGRAB`，唤醒键被吞掉，不会传给前台 App。
   - 日志：`/data/adb/powerkey_screenoff/daemon.log`；
     锁文件：`/data/adb/powerkey_screenoff/daemon.lock`。
   - daemon 直接调用原厂 ViewService/CONTROL_SCREEN，因此**无需修改
     `persist.sys.tofac_mode`**（仍保持 M，不影响工厂/工程模式其他行为）。
   - 模块 `service.sh` 开机执行 `setprop persist.sys.tvbox.enable 1`，保证长按
     `ViewService ENTRY` 走待机选择菜单而不是“直接进入息屏模式”。

3. **关闭 STR 兜底**
   ```bash
   su -c 'setprop persist.sys.str_default_switch 0'
   su -c 'setprop persist.sys.str_user_switch 0'
   su -c 'settings put global str_switch_enabled 0'
   su -c 'setprop persist.sys.tvbox.enable 1'
   ```
   `persist.sys.str_default_switch`/`str_user_switch` 都为 0 时
   `HisensePowerManagerService.powerPress()` 不再走 STR；由于电源键已被
   keylayout/daemon 接管，也不会走到它的 `shutdown()` 分支。
   注意：不要在关闭 STR 后又让 Android 直接收到 `KEYCODE_POWER`（例如
   `input keyevent 26`，它绕过 keylayout）；那会触发 Hisense 的关机路径。

## 操作与实测结果（原始 event0 注入模拟遥控器）

`powerkey/tests/inject_key.c` 支持第二个参数指定按住毫秒数（默认 100ms）：
`inject_key <linux_keycode> [hold_ms]`。raw `116`=电源，`105`=左，`28`=确定，
`158`=返回，`188`=设置。

1. **单击电源键**（raw `116`，100ms）：
   - 约 0.1 秒内 `init.svc.drawblack=running`、`sys.tvbox.state=1`、
     `sys.vt.standby.show=0`（不弹菜单，不等动画/倒计时）；
   - `mWakefulness=Awake`，ping/adb/网络/后台正常；
   - daemon `EVIOCGRAB 1` 占用 `event0`。
2. **息屏后任意键唤醒**（已测电源键 raw `116`、设置键 raw `188`）：
   - daemon 发送 `com.hisense.tvbox.EXIT --ei keyCode 26`；
   - `sys.tvbox.state=0`、`init.svc.drawblack=stopped`，屏幕恢复；
   - 设置键被吞掉，不会误开右侧快捷设置；前台保持原桌面/App；grab 释放。
3. **长按 2 秒**（raw `116`，2200ms）：
   - 按满 2000ms 时 daemon 触发 `ViewService ENTRY`，`sys.vt.standby.show=1`，
     窗口 `com.hisense.electronictutorial`，显示原厂 `息屏智音 / 关机 / 重启`；
   - 按键松开不会触发单击息屏；
   - 按返回键（raw `158`）退出菜单，`sys.vt.standby.show=0`，电视保持开机。
4. **菜单内选择**：
   - 原始菜单“息屏智音”（左 raw `105` + 确定 raw `28`）走原厂动画/流程后
     `sys.tvbox.state=1`、`drawblack=running`，同样是仅关屏状态；
   - 菜单 20 秒无操作会执行原厂关机（`com.hisense.tv.do_shutdown`），请在 20 秒内操作或返回。
5. **菜单打开时单击电源键**：daemon 先 `KEYCODE_BACK` 关闭菜单再直接息屏
   （`standby.show=0`、`state=1`、`drawblack=running`），不会关机。
6. **设置键**（raw `188`）仍能打开右侧 `QuickSettingsPage`
   （`com.hisense.framework.page.PageWindow`），返回键关闭；其余按键未受影响。
7. **重启验证**：模块 2.1 / versionCode 9 安装并重启后，keylayout、属性、daemon、
   单击息屏、任意键唤醒、长按 2 秒菜单均正常。

> ⚠️ 注意：长按打开的原厂待机选择界面自带 **20 秒无操作自动关机**；请在 20 秒内用
> 方向键选择，或按返回键退出。

## 文件

```
powerkey/
├── powerkey_screenoff.c              # evdev 守护进程（单击息屏/长按2秒菜单/唤醒退出）
├── Vendor_0018_Product_0001.kl       # 仅 key 116 改为 FUNCTION 的 keylayout
├── module/
│   ├── module.prop
│   ├── customize.sh                  # 设置模块文件权限
│   ├── post-fs-data.sh               # bind mount keylayout
│   └── service.sh                    # 保持 tvbox.enable=1 + nohup 启动 daemon
└── tests/inject_key.c                # 测试用：向 event0 注入一次按键（可指定按住毫秒）
scripts/
├── build_powerkey_module.sh          # 宿主编译 daemon 并打包 build/powerkey_screenoff.zip
└── install_powerkey_module.sh        # push + apd module install + 设置 STR/tvbox 属性
```

## 构建、安装、验证

```bash
# 1) 构建模块 zip（Termux 的 aarch64-linux-android-clang）
./scripts/build_powerkey_module.sh
# 产物：build/powerkey_screenoff.zip

# 2) 安装并写入关闭 STR / 待机选择属性（需要 APatch root）
./scripts/install_powerkey_module.sh
# 3) 重启电视使模块和 keylayout 生效
adb -s 192.168.1.155:5555 reboot
```

重启后验证：

```bash
ADB=192.168.1.155:5555

# keylayout 已生效
adb -s $ADB shell 'su -c "grep -n \"key  116\" /vendor/usr/keylayout/Vendor_0018_Product_0001.kl"'
# -> 41:key  116  FUNCTION
adb -s $ADB shell 'dumpsys input | grep -A16 "Hisense Smart TV IR Receiver" | grep KeyLayoutFile'
# -> /vendor/usr/keylayout/Vendor_0018_Product_0001.kl

# 属性
adb -s $ADB shell 'for p in persist.sys.tvbox.enable persist.sys.str_default_switch persist.sys.str_user_switch persist.sys.tofac_mode; do echo "$p=$(getprop $p)"; done'
# -> 1 / 0 / 0 / M

# 模块与 daemon
adb -s $ADB shell 'su -c "head -4 /data/adb/modules/powerkey_screenoff/module.prop; ps -ef | grep powerkey_screenoff; tail -5 /data/adb/powerkey_screenoff/daemon.log"'
# -> version=2.1, versionCode=9

# 编译并推送测试注入工具
aarch64-linux-android-clang -O2 -o inject_key powerkey/tests/inject_key.c
adb -s $ADB push inject_key /data/local/tmp/inject_key
adb -s $ADB shell 'su -c "chmod 755 /data/local/tmp/inject_key"'

# 单击（100ms）-> 直接息屏待机
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 116 100"'
sleep 1
adb -s $ADB shell 'getprop sys.vt.standby.show; getprop sys.tvbox.state; getprop init.svc.drawblack; dumpsys power | grep -m1 mWakefulness='
# -> 0 / 1 / running / Awake；ping 仍通
ping -c 2 192.168.1.155

# 任意键唤醒（如设置键 188 应只唤醒且不打开设置）
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 188 100"'
sleep 3
adb -s $ADB shell 'getprop sys.tvbox.state; getprop init.svc.drawblack'
# -> 0 / stopped

# 长按 2 秒 -> 原厂待机选择菜单（务必 20 秒内返回退出）
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 116 2200"'
# 应看到 sys.vt.standby.show=1 和窗口 com.hisense.electronictutorial
adb -s $ADB shell 'getprop sys.vt.standby.show; dumpsys window windows | grep -E "com.hisense.electronictutorial|Window #1"'
adb -s $ADB shell 'su -c "/data/local/tmp/inject_key 158 100"'
sleep 1
adb -s $ADB shell 'getprop sys.vt.standby.show'
# -> 0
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
