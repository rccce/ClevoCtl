# ClevoCtl r1：在 macOS 下控制键盘灯（风扇以后再做）

对应报告第 8.16 节（问题 14）。r1 只做键盘灯，风扇等键盘灯用顺了再加。r1 已在本地用 MacKernelSDK 编译、链接通过，SSDT 用 iasl 编译通过，都还没在你的 Mac 上运行过。

## 原理

- Windows 下的 Control Center（你装的 5.0001.1.69）调用的是 BIOS 里的 WMI 方法 `\_SB.WMI.WMBB`，键盘灯是命令 0x67（RGB 键盘）或 0x27（单色键盘）。macOS 下照样能调用这个方法，只是没有驱动去调。
- 参考了你给的两个项目，以及 Linux 的 tuxedo-drivers：
  - [ClevoControl](https://github.com/datasone/ClevoControl)：命令格式（开关、三个区的颜色、亮度、灯效）。它说 kext 直接调用 WMI 设备上的 WMBB 会内核崩溃，所以要在自己的 ACPI 设备里转一道。
  - [ClevoService](https://github.com/FreeJHack/ClevoService)：同样的转法，以及唤醒后重新设置键盘灯。
  - tuxedo-drivers：0x52 的返回值能看出是单色还是三区 RGB 键盘；7 代及更早的单色键盘亮度是 0 到 5。
- 你这台用的命令接口（推断）：你 EFI 里的 SSDT-BATT 引用的 `\_SB.WMI`、`GCMD`、EC 的 `FCMD`/`FDAT`/`FBUF`/`RINF` 等名字，和网上一份 P950HR 的 DSDT 完全一样。那份 DSDT 的 WMBB 把 0x67、0x27 交给 `SCMD`，0x52 交给 `GCMD`；0x52 按 EC 的 `RINF` 第 4 位回答"单色"或"三区 RGB"。你自己的 DSDT 这次没有读，所以 kext 启动时先查一遍这些方法在不在（`KCAP`），不在就什么都不发。

## 它做什么

- **SSDT-CLVK.aml**：新建一个只在 macOS 下出现的设备 `\_SB.CLVK`，里面有三个方法：
  - `KCAP`：返回 WMBB、CMDG、GCMD 三个方法存在与否；
  - `KSET`：只放行 0x67 和 0x27 两个"设置"命令，交给 WMBB；
  - `KGET`：只放行 0x52、0x7A、0x3D 三个"读取"命令。
  其他命令一律返回 Ones，不碰固件。Windows 用 F7 启动，看不到这张表。不需要改名补丁。
- **ClevoCtl.kext**：挂在这个设备上。
  - 开机时只读：KCAP、0x52、0x7A。按 0x52 判断键盘类型，键盘灯原样不动。
  - 你用 `sysctl` 发命令时才去改键盘灯，每条命令最多 5 次固件调用。
  - 唤醒后 1.5 秒（`WakeDelayMs`），如果开机以来你发过命令，就把最后的状态重发一遍（`RestoreOnWake`）。没发过命令就什么都不做。
  - 状态用 `sysctl debug.clevoctl` 查看，内核日志以 `ClevoCtl:` 开头（只在 dmesg 里）。
- **发现的一个小问题（不影响这次）：** SSDT-BATT 在 macOS 下替换了 `GCMD`，但替换后的版本调用 `CMDG` 时没有 `Return`，所以经 WMBB 的"读取"命令在 macOS 下可能拿不到返回值。这是 SSDT-BATT 原来就有的：11-17 你发来的那份就是这样，第 7 版我只改了其中一句 Notify。电池功能不经过这里，不受影响。`KGET` 直接调用 `CMDG` 绕开了它，SSDT-BATT 这次不用动。

## 编译（GitHub Actions，和 BTWakeGate 同一个仓库即可）

| 仓库里的路径 | 内容 |
|---|---|
| `ClevoCtl/ClevoCtl.cpp` | 本目录的 `ClevoCtl.cpp` |
| `ClevoCtl/Info.plist` | 本目录的 `Info.plist` |
| `.github/workflows/clevoctl.yml` | 本目录的 `clevoctl.yml` |

提交后 Actions 里的 "ClevoCtl build" 会自动运行，完成后下载 `ClevoCtl`，解压得到 `ClevoCtl.kext`。失败时下载 `ClevoCtl-build-log` 发我。

## 安装

**建议顺序：** 先按 `BTWakeGate/README.md` 换上 r2、重启、确认 `"Version" = "r2"`，再装这个。ClevoCtl 在你发第一条命令之前，唤醒时什么都不做，不会干扰 r2 的观察（推断）。

1. 先备份整个 EFI 文件夹。
2. 把 `SSDT-CLVK.aml` 放进 `EFI/OC/ACPI/`（md5 `a8d5b023506a648f82703645488cf50c`），把 `ClevoCtl.kext` 放进 `EFI/OC/Kexts/`。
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

## 测试（会改键盘灯，每条约 1 秒）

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
| `KeyboardType` | `auto` | `auto` 按 0x52 判断；0x52 认错时可写 `rgb` 或 `white` |
| `RestoreOnWake` | true | 唤醒后重发最后的状态（只在开机以来发过命令时） |
| `WakeDelayMs` | 1500 | 唤醒后等多久再重发，200 到 10000 毫秒 |

## 还没做的

- 开机自动恢复上次的设置（ClevoService 用 NVRAM 存，下一版再加）。
- Fn 快捷键（看你测试第 4 项的结果）。
- 风扇：固件里有读转速（0x63、0x64、0x6E）和设定转速、恢复自动（0x68、0x69、0x79）的命令，键盘灯稳定后再做。

## 文件

| 文件 | 说明 |
|---|---|
| `ClevoCtl.cpp` | kext 源码 |
| `Info.plist` | kext 的 Info.plist（匹配 `HACK0C1E`） |
| `clevoctl.yml` | GitHub Actions 编译 |
| `SSDT-CLVK.dsl` / `SSDT-CLVK.aml` | ACPI 表，408 字节，md5 `a8d5b023506a648f82703645488cf50c`（iasl 编译） |

## 参考

- [datasone/ClevoControl](https://github.com/datasone/ClevoControl)：0x67 的命令格式和灯效参数，kext 要经自己的设备调用 WMBB。
- [FreeJHack/ClevoService](https://github.com/FreeJHack/ClevoService)（BSD 3-Clause）：`CLVE` 转调方法、唤醒后恢复、颜色表。
- [tuxedocomputers/tuxedo-drivers](https://github.com/tuxedocomputers/tuxedo-drivers)（`clevo_leds.h`、`clevo_interfaces.h`）：0x52 的键盘类型位、单色键盘 0x27 的亮度范围。
- [JesseVelden/Clevo-P950HR-Hackintosh](https://github.com/JesseVelden/Clevo-P950HR-Hackintosh)：P950HR 的 DSDT，`WMBB`、`SCMD`（0x67、0x27）和 `GCMD`（0x52）的实现。
