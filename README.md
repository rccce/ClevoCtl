# ClevoCtl r3：在 macOS 下控制键盘灯（风扇以后再做）

对应报告第 8.16 节（问题 14）。风扇等键盘灯用顺了再加。

## r3 改了什么（11-30 晚）

**r2 的实测（你 11-30 晚补上 `_Q50 to XQ50` 之后）：** `Fn / * - +` 都生效：`_Q50` 收到 63 次，`Fn /` 40 次、`Fn -` 9 次、`Fn +` 12 次、`Fn *` 2 次，固件调用 183 次、失败 0；开机日志里 CLVQ 不再报错；唤醒后键盘灯保持；其他 Fn 键正常。

**你的问题：** `Fn /` 只换颜色，没有 `mode breathe` 那样的灯效。r2 就是这样设计的（照 ClevoService：7 种颜色加一组三色）。Windows 下 `Fn /` 是否也会切到灯效，我查不到可靠的说法，不知道（Control Center 里能选灯效，这一点是确定的）。

**r3：** `ColorCycle` 里除了颜色，也可以写 `mode 名字`（和 `mode` 命令的名字一样）。默认改为 12 步：原来的 8 种颜色，然后 `mode breathe`、`mode cycle`、`mode wave`、`mode random`，再回到白色。按到颜色那一步时会先切回静态。顺序和内容可以在 `Info.plist` 里自己改（见"可调参数"），最多 12 项。`mode static` 写进循环时会重发上一次的颜色。其他没变。本地编译、链接通过，没在你的 Mac 上运行过。

**换法：** 仓库里更新 `ClevoCtl/ClevoCtl.cpp` 和 `ClevoCtl/Info.plist`，编译后备份 EFI 里的 `ClevoCtl.kext`，用新的整个替换，重启。SSDT 和 `config.plist` 都不用动。重启后 `sysctl debug.clevoctl` 应以 `ClevoCtl r3` 开头。连按 `Fn /` 12 次，告诉我每一步的样子，尤其是 4 种灯效：是否用了当前颜色、和 `mode` 命令看到的是否一样。回退：放回备份的 kext。

## r2 的改动（保留）

**r1 的实测（你 11-30 晚的结果）：** 键盘是三区 RGB（0x52 = 0x00600000），三个固件方法都在；`off`、`on`、`level 64`、`level 255`、单色和三色 `color`、`mode breathe`、`mode static` 都回答 `ok:`，键盘基本照做。Fn 加小键盘的 `/ * - +` 没有反应。`dmesg` 里没有 `ClevoCtl:` 行：r1 只在开机和出错时记日志，开机那一行推断已经被挤出内核日志缓冲区，不是问题。

**为什么快捷键没反应（读你的 DSDT，已证实）：** 这几个键由 EC 发出查询 `_Q50`，事件码放在 EC 的 `OEM4`（0x80 换色、0x81 调暗、0x82 调亮、0x9F 开关）。`_Q50` 只有在 `\_SB.WMI.HKDR` 为 1 时才往系统送，否则直接丢掉；HKDR 由命令 0x46 打开，Windows 下 Control Center 会发，macOS 下没人发。键在 macOS 下没反应，说明 EC 自己不处理这几个键（你的测试证实），全靠驱动。

**改法（和 ClevoService 一样）：**
- 新表 `SSDT-CLVQ.aml` 加一条改名补丁 `_Q50 to XQ50`：macOS 下由新的 `_Q50` 先读 `OEM4`，是这 4 个码就通知 `\_SB.CLVK`，其他码照旧交给原来的方法（现在叫 XQ50）。不发 0x46，不动 HKDR。
- 新表单独一张：万一补丁没加、这张表加载失败，SSDT-CLVK 和 r1 的 sysctl 命令照常可用。
- `ClevoCtl.kext` r2 收到通知后像 Control Center 那样处理：`Fn *` 开关，`Fn -`、`Fn +` 按 `KeyLevels`（默认 32、64、128、192、255）降一级或升一级，`Fn /` 按 `ColorCycle` 换下一种颜色（默认白、红、绿、蓝、黄、青、品红，最后一种是左红中绿右蓝）。灯关着时调亮度和换色的键不起作用（和 ClevoService 一样）。
- 开机以来没发过命令时，kext 不知道键盘灯的实际状态，按"开着、最亮、颜色未知"算：如果开机时灯其实是关的，第一次按 `Fn *` 看不出变化，再按一次就开了。
- 按键后的状态和 sysctl 命令一样记着，唤醒后照样重发。
- `sysctl debug.clevoctl` 多了一段 `keys ...`：每个键被处理的次数，以及 `_Q50 seen N times, last code 0x..`（SSDT-CLVQ 收到的 EC 查询次数和最后一个码）。按键没反应时，看这两个数就知道是 EC 没发事件，还是事件到了没处理。

**已核对：** kext 本地编译、链接通过，没有警告。SSDT-CLVQ 用 iasl 编译，368 字节，md5 `aba938a6027badb4a47137a1996f2d71`。在 acpiexec 里载入你的 DSDT（打上 `config.plist` 的 13 条补丁和 `_Q50 to XQ50`）、SSDT-BATT、SSDT-CLVK、SSDT-CLVQ，模拟 EC 依次给出 0x80、0x81、0x82、0x9F、0x74：前 4 个都通知到了 `\_SB.CLVK`，0x74 交给了原方法，`KQ50` 从 0x180 数到 0x574。`_Q50` 的字节 `5F51353000` 在你的 DSDT 里只出现 1 次，9 张 SSDT 里都没有。kext 收到通知这一环（`kIOACPIMessageDeviceNotification`）在 macOS 上还没验证，依据是 ClevoService 用的同一机制（推断）。

## r1 的改动（保留）

**11-30 晚按你发来的 DSDT 修订：** 0x27 成功时固件回答的是 Ones 而不是 0x27，kext 原来会把它当成失败，已改；SSDT 拦下的命令改为返回 0xFFFFFFFE，免得和固件的 Ones 混淆。`SSDT-CLVK.aml` 的 md5 因此变了，以下面写的为准。

## 原理

- Windows 下的 Control Center（你装的 5.0001.1.69）调用的是 BIOS 里的 WMI 方法 `\_SB.WMI.WMBB`，键盘灯是命令 0x67（RGB 键盘）或 0x27（单色键盘）。macOS 下照样能调用这个方法，只是没有驱动去调。
- 参考了你给的两个项目，以及 Linux 的 tuxedo-drivers：
  - [ClevoControl](https://github.com/datasone/ClevoControl)：命令格式（开关、三个区的颜色、亮度、灯效）。它说 kext 直接调用 WMI 设备上的 WMBB 会内核崩溃，所以要在自己的 ACPI 设备里转一道。
  - [ClevoService](https://github.com/FreeJHack/ClevoService)：同样的转法，以及唤醒后重新设置键盘灯。
  - tuxedo-drivers：0x52 的返回值能看出是单色还是三区 RGB 键盘；7 代及更早的单色键盘亮度是 0 到 5。
- 你这台用的命令接口（已证实，读的是你的 `dsdt/DSDT.aml`，md5 `a4a4fd3ff2af17d489b128487d906fd3`）：`\_SB.WMI.WMBB` 把 0x67、0x27 交给 `SCMD`，0x52、0x7A、0x3D 交给 `GCMD`；`SCMD` 里 0x67 的处理和网上那份 P950HR 的 DSDT 逐行一样。0x52 按 EC 的 `RINF` 第 4 位回答"单色"（0x40000000）或"三区 RGB"（0x00400000）。kext 启动时仍先查一遍这些方法在不在（`KCAP`），不在就什么都不发。

## 用你的 DSDT 核对（11-30 晚）

在 acpiexec 里载入你的 DSDT（先按你 `config.plist` 的 13 条改名补丁改好）、你 EFI 里的 SSDT-BATT 和新的 SSDT-CLVK，逐条执行：

| 调用 | 结果 | 说明 |
|---|---|---|
| `KCAP` | 7 | WMBB、CMDG、GCMD 都在 |
| `KGET 0x52` | 0x00600000 | 走的是 CMDG，有返回值；acpiexec 里 EC 内存全是 0，所以显示 RGB。你机器上的真实值要看 kext 的记录 |
| `KGET 0x7A` | 0x500A4056 | 有返回值 |
| `KSET 0x67 0xE007F001`（开）、`0xF000FF00`（左区颜色）、`0xF40000FF`（亮度） | 都是 0x67 | 和 kext 的判断一致 |
| `KSET 0x27 3` | Ones | 0x27 那段没有 Return，固件落到 `SCMD` 末尾的 `Return (Ones)`；kext 已按这个判断 |
| `KSET 0x79 …`、`KGET 0x63` | 0xFFFFFFFE | 被 SSDT 拦下，没进固件 |
| `\_SB.WMI.WMBB 0 0x52 0`（经 SSDT-BATT 的 GCMD） | 没有返回值 | 证实下面说的 SSDT-BATT 的问题 |

`_STA` 在 acpiexec 里是 0，因为 acpiexec 不认 `_OSI ("Darwin")`；你的 SSDT-ADJP、SSDT-BIX 也是这样写的，在 macOS 下已证明可用。

## 它做什么

- **SSDT-CLVK.aml**：新建一个只在 macOS 下出现的设备 `\_SB.CLVK`，里面有三个方法：
  - `KCAP`：返回 WMBB、CMDG、GCMD 三个方法存在与否；
  - `KSET`：只放行 0x67 和 0x27 两个"设置"命令，交给 WMBB；
  - `KGET`：只放行 0x52、0x7A、0x3D 三个"读取"命令。
  其他命令一律返回 0xFFFFFFFE，不碰固件。Windows 用 F7 启动，看不到这张表。不需要改名补丁。
- **ClevoCtl.kext**：挂在这个设备上。
  - 开机时只读：KCAP、0x52、0x7A。按 0x52 判断键盘类型，键盘灯原样不动。
  - 你用 `sysctl` 发命令时才去改键盘灯，每条命令最多 5 次固件调用。
  - 唤醒后 1.5 秒（`WakeDelayMs`），如果开机以来你发过命令，就把最后的状态重发一遍（`RestoreOnWake`）。没发过命令就什么都不做。
  - 状态用 `sysctl debug.clevoctl` 查看，内核日志以 `ClevoCtl:` 开头（只在 dmesg 里）。
- **发现的一个小问题（不影响这次）：** SSDT-BATT 在 macOS 下替换了 `GCMD`，但替换后的版本调用 `CMDG` 时没有 `Return`，所以经 WMBB 的"读取"命令在 macOS 下拿不到返回值（acpiexec 证实，见上表最后一行）。这是 SSDT-BATT 原来就有的：11-17 你发来的那份就是这样，第 7 版我只改了其中一句 Notify。电池功能不经过这里，不受影响。`KGET` 直接调用 `CMDG` 绕开了它，SSDT-BATT 这次不用动。

## 编译（GitHub Actions，和 BTWakeGate 同一个仓库即可）

| 仓库里的路径 | 内容 |
|---|---|
| `ClevoCtl/ClevoCtl.cpp` | 本目录的 `ClevoCtl.cpp` |
| `ClevoCtl/Info.plist` | 本目录的 `Info.plist` |
| `.github/workflows/clevoctl.yml` | 本目录的 `clevoctl.yml` |

提交后 Actions 里的 "ClevoCtl build" 会自动运行，完成后下载 `ClevoCtl`，解压得到 `ClevoCtl.kext`。失败时下载 `ClevoCtl-build-log` 发我。

## 安装

### 从 r1 换成 r2（你现在的情况）

1. 先备份整个 EFI 文件夹。仓库里更新 `ClevoCtl/ClevoCtl.cpp` 和 `ClevoCtl/Info.plist`（`clevoctl.yml` 没变），编译出新的 `ClevoCtl.kext`。
2. 用新的 `ClevoCtl.kext` 整个替换 `EFI/OC/Kexts/ClevoCtl.kext`（`config.plist` 里 kext 那一项不用改）。
3. 把 `SSDT-CLVQ.aml` 放进 `EFI/OC/ACPI/`（368 字节，md5 `aba938a6027badb4a47137a1996f2d71`）。`SSDT-CLVK.aml` 不用换。
4. `config.plist` → `ACPI → Add` 最后新增一项（**必须排在 SSDT-CLVK 后面**：它往 `\_SB.CLVK` 里加方法，CLVK 还没加载时整张表会失败）：

| 键 | 值 |
|---|---|
| Comment | CLVQ: Fn backlight keys for ClevoCtl (pair with _Q50 to XQ50) |
| Enabled | True |
| Path | SSDT-CLVQ.aml |

5. `config.plist` → `ACPI → Patch` 最后新增一项（和 SSDT-CLVQ 必须一起加）：

| 键 | 值 |
|---|---|
| Comment | _Q50 to XQ50 (pair with SSDT-CLVQ) |
| Enabled | True |
| TableSignature | 44534454（即 DSDT） |
| Find | 5F51353000 |
| Replace | 5851353000 |
| Count | 1 |
| 其余（Skip、Limit、Mask、ReplaceMask、OemTableId、TableLength、Base、BaseSkip） | 0 或留空 |

`5F51353000` 是 `_Q50` 加它的参数字节，在你的 DSDT 里只出现 1 次；和现有的 13 条补丁不重叠（你已有 `_Q11`、`_Q12`、`_Q15` 的改名，没有 `_Q50`）。

6. 重启，做下面"r2 的测试"。

**回退到 r1：** 把这两项的 `Enabled` 改成 False，放回备份的 r1 kext，重启。

### 第一次安装（r1 时的步骤，保留）

**建议顺序：** 先按 `BTWakeGate/README.md` 换上 r2、重启、确认 `"Version" = "r2"`，再装这个。ClevoCtl 在你发第一条命令之前，唤醒时什么都不做，不会干扰 r2 的观察（推断）。

1. 先备份整个 EFI 文件夹。
2. 把 `SSDT-CLVK.aml` 放进 `EFI/OC/ACPI/`（416 字节，md5 `015309f6ed0797cde0c4f1775216852e`），把 `ClevoCtl.kext` 放进 `EFI/OC/Kexts/`。
3. `config.plist` → `ACPI → Add` 最后新增一项：

| 键 | 值 |
|---|---|
| Comment | CLVK: Clevo WMI for ClevoCtl |
| Enabled | True |
| Path | SSDT-CLVK.aml |

4. `config.plist` → `Kernel → Add` 新增一项（位置随意，它不依赖 Lilu）：

| 键 | 值 |
|---|---|
| Arch | x86_64 |
| BundlePath | ClevoCtl.kext |
| Comment | Clevo keyboard backlight |
| Enabled | True |
| ExecutablePath | Contents/MacOS/ClevoCtl |
| MaxKernel | （空） |
| MinKernel | （空） |
| PlistPath | Contents/Info.plist |

5. 重启。

## 检查（只读，不用 sudo）

```sh
sysctl debug.clevoctl
```

| 看到 | 说明 |
|---|---|
| `firmware WMBB yes, CMDG yes, GCMD yes` | 三个方法都在，和预计一致 |
| `keyboard rgb-3zone (from 0x52)` 或 `keyboard white (from 0x52)` | 键盘类型已认出，可以往下测 |
| `keyboard unknown` | 0x52 没读到，把整行发我，我再看 |
| `unknown oid 'debug.clevoctl'` | kext 没加载：看 `ioreg -p IOACPIPlane -w0 \| grep -i clvk` 有没有设备，以及 `kmutil showloaded \| grep -i clevo`，都发我 |

## r1 的命令测试（会改键盘灯，每条约 1 秒）

每条命令之后看一下键盘。终端会打印一行 `debug.clevoctl_cmd: 上一条的回答 -> 这一条的回答`，`->` 后面以 `ok:` 或 `error:` 开头：

```sh
sudo sysctl debug.clevoctl_cmd="off"
sudo sysctl debug.clevoctl_cmd="on"
sudo sysctl debug.clevoctl_cmd="level 64"
sudo sysctl debug.clevoctl_cmd="level 255"
sudo sysctl debug.clevoctl_cmd="color ff0000"
sudo sysctl debug.clevoctl_cmd="color ff0000 00ff00 0000ff"
sudo sysctl debug.clevoctl_cmd="mode breathe"
sudo sysctl debug.clevoctl_cmd="mode static"
sysctl debug.clevoctl_cmd
```

单色键盘只有 `on`、`off` 和 `level 0` 到 `level 5`，颜色和灯效会回答 `error: ... white-only`。

全部命令：

| 命令 | 作用 |
|---|---|
| `on` / `off` | 开、关 |
| `level N` | 亮度：RGB 键盘 0 到 255，单色键盘 0 到 5 |
| `color RRGGBB` | 三个区同一颜色（十六进制，如 `ffffff` 白、`00ff00` 绿） |
| `color 左 中 右` | 三个区各一种颜色 |
| `mode 名字` | 灯效：static breathe cycle dance flash random tempo wave |
| `refresh` | 重新读 0x52、0x7A 和 0x3D（只读） |
| `raw 67 十六进制` / `raw 27 十六进制` | 直接发 0x67 或 0x27 的原始参数，排查用，不会在唤醒后重发 |

然后睡一次（合盖 1 分钟再开），看键盘灯是不是还是你最后设的样子。

**测完把这些发我：**
1. 每条命令后键盘的实际表现（对、不对、没反应），写成一张简单的表就行；
2. `sysctl debug.clevoctl` 的输出；
3. `sudo dmesg | grep ClevoCtl` 的输出；
4. 顺便试一下 Fn 加小键盘的 `/`、`*`、`-`、`+`（Windows 下调键盘灯的那几个键），在 macOS 下现在有没有反应。下一版要不要接管这几个键，看这个结果。

## r2 的测试

1. 只读确认：`sysctl debug.clevoctl`。开头应是 `ClevoCtl r2`，`keys on`，末尾有 `_Q50 seen 0 times`（或几次）。看到 `SSDT-CLVQ not loaded` 就是新表没加载。三个可能的原因：`ACPI → Add` 里没有这一项或没启用；`_Q50 to XQ50` 补丁没加或没启用（新表和原来的 `_Q50` 重名，报 `AE_ALREADY_EXISTS`）；这一项排在 SSDT-CLVK 前面（`\_SB.CLVK` 还不存在，报 `AE_NOT_FOUND`）。
2. 依次按 `Fn *`（关）、`Fn *`（开）、`Fn -` 两下、`Fn +` 两下、`Fn /` 三下，每次看键盘。
3. 再运行一次 `sysctl debug.clevoctl`，以及 `sudo dmesg | grep ClevoCtl`（这次每按一下都有一行）。
4. 合盖睡 1 分钟再开，看键盘灯是不是还是最后的样子（r1 这一项还没测）。
5. 顺便按一下其他 Fn 组合（比如调屏幕亮度、飞行模式），确认它们和以前一样。

把每一步键盘的表现和第 3 步的两段输出发我。上次你说 r1 的命令"基本符合预期"，哪条和预期不完全一样也请写一下。

| 看到 | 说明 |
|---|---|
| 按键有反应，`keys` 计数增加 | 这条路通了 |
| 按键没反应，`_Q50 seen` 增加，`keys` 计数不变 | 事件到了 SSDT-CLVQ，但 kext 没收到通知，告诉我 |
| 按键没反应，`_Q50 seen` 不变 | EC 没有为这几个键发查询，下一步要发 0x46（Control Center 的做法） |
| 其他 Fn 键不正常了 | 先把两项 `Enabled` 改成 False 回退，再告诉我 |

## 看结果

| 现象 | 说明 |
|---|---|
| 命令回答 `ok:`，键盘照做 | 这条路通了 |
| 回答 `ok:`，键盘没变化 | 固件收下了，但这条命令在你的键盘上不起作用（比如单色键盘收到颜色命令），告诉我是哪条 |
| 回答 `error: ... ACPI 0x...` | ACPI 调用失败，把整行发我 |
| 睡醒后灯和睡前一样 | EC 自己记得，或者唤醒重发起了作用；`wake restores` 计数会加 1 |

## 回退

把 `config.plist` 里这两项的 `Enabled` 改成 False（或删掉），重启。键盘灯会回到 EC 自己的状态（关机重开后一般是 BIOS 默认）。

## 可调参数（`ClevoCtl.kext/Contents/Info.plist`）

| 键 | 默认 | 含义 |
|---|---|---|
| `Hotkeys` | true | r2：处理 `Fn / * - +` |
| `KeyLevels` | 32, 64, 128, 192, 255 | r2：`Fn -`、`Fn +` 的亮度档位（RGB 键盘，递增，1 到 255）；单色键盘固定 1 到 5 |
| `ColorCycle` | 白 红 绿 蓝 黄 青 品红，左红中绿右蓝，`mode breathe`、`mode cycle`、`mode wave`、`mode random` | `Fn /` 依次切换的项，每项一个 `RRGGBB`、三个（左 中 右），或 r3 起的 `mode 名字`（static breathe cycle dance flash random tempo wave），最多 12 项 |
| `KeyboardType` | `auto` | `auto` 按 0x52 判断；0x52 认错时可写 `rgb` 或 `white` |
| `RestoreOnWake` | true | 唤醒后重发最后的状态（只在开机以来发过命令时） |
| `WakeDelayMs` | 1500 | 唤醒后等多久再重发，200 到 10000 毫秒 |

## 还没做的

- 开机自动恢复上次的设置（ClevoService 用 NVRAM 存，下一版再加）。
- Fn 快捷键：r2 已做，待测。你的 DSDT 里，这几个键经 EC 事件 `_Q50` 读 `OEM4`（0x80 换色、0x81 调暗、0x82 调亮、0x9F 开关），但只有 `\_SB.WMI.HKDR` 为 1 时才通知系统；HKDR 要由命令 0x46 打开，这条命令同时会给 EC 发一条指令（`FDAT 5`、`FBUF 1`、`FCMD 0xC4`），推断是告诉 EC"由驱动处理快捷键"。所以要先知道现在不开它时，EC 自己会不会处理这几个键。
- 风扇：固件里有读转速（0x63、0x64、0x6E）和设定转速、恢复自动（0x68、0x69、0x79）的命令，键盘灯稳定后再做。

## 文件

| 文件 | 说明 |
|---|---|
| `ClevoCtl.cpp` | kext 源码 |
| `Info.plist` | kext 的 Info.plist（匹配 `HACK0C1E`） |
| `clevoctl.yml` | GitHub Actions 编译 |
| `SSDT-CLVQ.dsl` / `SSDT-CLVQ.aml` | r2：`Fn` 键灯快捷键，368 字节，md5 `aba938a6027badb4a47137a1996f2d71`，要和改名补丁 `_Q50 to XQ50` 一起用 |
| `SSDT-CLVK.dsl` / `SSDT-CLVK.aml` | ACPI 表，416 字节，md5 `015309f6ed0797cde0c4f1775216852e`（iasl 编译） |

## 参考

- [datasone/ClevoControl](https://github.com/datasone/ClevoControl)：0x67 的命令格式和灯效参数，kext 要经自己的设备调用 WMBB。
- [FreeJHack/ClevoService](https://github.com/FreeJHack/ClevoService)（BSD 3-Clause）：`CLVE` 转调方法、唤醒后恢复、颜色表。
- [tuxedocomputers/tuxedo-drivers](https://github.com/tuxedocomputers/tuxedo-drivers)（`clevo_leds.h`、`clevo_interfaces.h`）：0x52 的键盘类型位、单色键盘 0x27 的亮度范围。
- [JesseVelden/Clevo-P950HR-Hackintosh](https://github.com/JesseVelden/Clevo-P950HR-Hackintosh)：P950HR 的 DSDT，`WMBB`、`SCMD`（0x67、0x27）和 `GCMD`（0x52）的实现。
