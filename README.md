# 吉林大学校园网认证客户端（DrcomJLU）

基于 **Qt 6** 编写的吉林大学 Dr.COM 校园网认证客户端，带完整的图形界面、系统托盘和跨平台支持（Windows / Linux / macOS）。打包后**解压即用**，无需安装 Qt 或运行库。

<p align="center">
  <img src="docs/images/light-main.png" width="390" alt="主界面（浅色）">
  &nbsp;&nbsp;
  <img src="docs/images/dark-main.png" width="390" alt="主界面（深色）">
</p>
<p align="center"><sub>主界面：浅色 / 深色主题（默认跟随系统，可在高级设置中切换）</sub></p>

## 功能特性

### 认证与连接

- **Dr.COM 认证**：账号 / 密码 / MAC 地址登录，协议报文与现网可登录客户端（5.2.0D 等）对齐，默认服务器 `10.100.61.3:61440`。
- **自动获取 MAC**：点击「自动获取」自动识别当前网卡 MAC，无需手动填写。
- **实时状态**：状态卡片实时显示 未连接 / 认证中 / 已连接 / 已注销，连接成功后显示服务器分配到的 IP。
- **心跳保活**：连接后每 20 秒发送一次保活心跳，持续维持在线；连续失败自动判定掉线并通知。
- **启动自动连接**：勾选「记住密码」后可选「自动连接」，启动程序时自动完成认证。

### 断线自动重连

- 心跳检测到掉线后，按 **5 → 10 → 20 → 30 → 60 秒** 退避间隔自动重新登录，连接成功即恢复。
- 重连失败不会反复弹托盘通知；若服务器提示账号或密码错误，则停止重连并清除已保存的密码。
- 可在主界面通过「断线自动重连」开关控制，开关状态实时保存。

### 独立校园网址导航

- 主界面「校园网址导航」打开独立导航窗口，按 **校园网络与服务 / 综合门户 / 教学科研 / 生活服务** 四类收录 19 个吉大常用站点，点击即用默认浏览器打开。
- 主界面「校园网之窗」一键打开 Dr.COM 认证成功后的校园网信息推送门户。
- 导航窗口与主界面共用浅色 / 深色主题。

<p align="center">
  <img src="docs/images/light-nav.png" width="380" alt="校园网址导航（浅色）">
  &nbsp;&nbsp;
  <img src="docs/images/dark-nav.png" width="380" alt="校园网址导航（深色）">
</p>
<p align="center"><sub>校园网址导航：浅色 / 深色主题</sub></p>

### 保持唤醒（PowerToys Awake 风格）

- 独立于登录状态的防休眠功能，**未认证也可使用**；主界面勾选「保持唤醒」，或在**托盘右键菜单**中直接开关。
- 三种模式：
  - **无限期**：一直保持唤醒，直到手动关闭；
  - **持续时长**：1 ~ 720 分钟，界面实时显示剩余时间；
  - **直到时刻**：保持到指定时间（若该时刻已过则顺延到次日）。
- 可选「屏幕常亮」，同时阻止显示器熄灭；关闭「保持唤醒」时自动释放。
- 平台实现：Windows 使用 `SetThreadExecutionState`；macOS 使用 `caffeinate`；Linux 使用 `systemd-inhibit`。

### 系统托盘与后台运行

- 校园网认证需要持续发送心跳包，点击关闭按钮或最小化窗口都会**隐藏到系统托盘**继续运行，首次提示气泡说明。
- 单击 / 双击托盘图标恢复主界面。
- 托盘右键菜单：**显示主界面、立即登录、注销下线、保持唤醒（及唤醒模式：无限期 / 持续时长 / 直到时刻）、退出**。
- 部分没有系统托盘的 Linux 桌面环境，关闭窗口直接退出。

### 开机自启

- 主界面勾选「开机自启」即可，三平台分别使用系统原生机制，无需批处理脚本：
  - **Windows**：登录触发计划任务（失败时回退 `HKCU\…\Run` 注册表项），启动快；自动清理旧版启动目录快捷方式；
  - **Linux**：写入 `~/.config/autostart/drcom-jlu.desktop`；
  - **macOS**：写入 `~/Library/LaunchAgents/com.jlu.drcomjlu.plist`。

### 界面与高级设置

- 浅色 / 深色主题：默认跟随系统，可在「高级设置 → 界面主题」手动切换，即时生效。
- 「高级设置」支持修改：认证服务器、服务器端口、本机 IP（`0.0.0.0` 自动）、首选 DNS、主机名、界面主题。
- 账号、MAC 输入校验与错误提示；认证过程中可随时注销取消。

### 密码加密保存

配置文件不保存明文密码，只保存带防篡改校验的加密令牌 `passwordEnc`；旧版本留下的明文密码会在首次启动时自动加密迁移并删除明文。

| 平台 | 加密方式 | 令牌前缀 |
| --- | --- | --- |
| Windows | 系统 DPAPI（绑定当前 Windows 用户） | `dpapi:` |
| macOS | 登录钥匙串（Keychain） | `kc:` |
| Linux | 优先系统密钥环 `secret-tool`（GNOME Keyring / KWallet），无则回退本机密钥文件 | `sc:` / `enc1:` |

- `enc1:` 回退方案：在配置目录生成 32 字节随机密钥文件 `drcom.key`（权限 0600），再用「设备唯一标识 + 用户名 + 密钥」派生密钥，采用 HMAC-SHA256 计数器模式加密 + HMAC 校验（先加密后认证），密文被篡改无法解密。
- 取消「记住密码」会立即删除保存的密文及系统钥匙串条目。
- 配置文件位置：
  - Windows：`%APPDATA%\JLU\DrcomJLU.ini`
  - Linux：`~/.config/JLU/DrcomJLU.ini`
  - macOS：`~/Library/Preferences/JLU/DrcomJLU.ini`

## 各平台差异一览

| 能力 | Windows | Linux | macOS |
| --- | --- | --- | --- |
| 图形界面 / 托盘 | ✔ | ✔（需系统托盘） | ✔ |
| 开机自启 | 计划任务（回退注册表 Run） | XDG autostart `.desktop` | LaunchAgent plist |
| 保持唤醒 | `SetThreadExecutionState` | `systemd-inhibit` | `caffeinate` |
| 密码保护 | DPAPI | `secret-tool` → `enc1:` 回退 | 登录钥匙串 |
| 系统主题检测 | 注册表 | `gsettings` | `defaults` |

## 构建

### Windows（Qt 6 + MSVC 2022 已验证）

用 Qt Visual Studio Tools 打开 `Drcom/Drcom.vcxproj`（Release | x64）直接生成，或：

```
qmake Drcom/Drcom.pro && nmake   # 或 mingw32-make
```

### Linux（Ubuntu 22.04 + Qt 6.2.4 已验证）

```
sudo apt install qt6-base-dev cmake g++ libsecret-tools   # libsecret-tools 可选，提供 secret-tool
cmake -S Drcom -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/DrcomJLU
```

### macOS（Qt 6.2+，源码打包未在真机实测）

```
brew install qt cmake
cmake -S Drcom -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
open build/DrcomJLU.app
```

### 自检

`DrcomJLU --self-test`（或 `Drcom.exe --self-test`）会校验密码加密往返、防篡改、主题检测与开机自启状态，结果写入临时目录 `drcom_selftest.txt`，也可用环境变量 `DRCOM_SELFTEST_OUT` 指定输出文件。自检不会读写系统钥匙串中的真实密码。

## 打包发布（解压即用）

`dist/` 下提供各平台打包产物：

| 平台 | 产物 | 使用方式 |
| --- | --- | --- |
| Windows x64 | `dist/DrcomJLU-2.0.0-windows-x64.zip` | 解压后双击 `Drcom.exe`（已附带 Qt DLL/插件与 VC 运行库，无需另装） |
| Linux x64 | `dist/DrcomJLU-2.0.0-linux-x86_64.tar.gz` | 解压后运行 `./DrcomJLU.sh`（Qt 库已随包附带，依赖系统桌面环境） |
| macOS | `dist/DrcomJLU-2.0.0-macos-src.zip`（源码包，内含 `packaging/package_macos.sh`） | 在 Mac 上执行 `bash packaging/package_macos.sh` 生成 `DrcomJLU.app` 压缩包 |

- 打包后的程序内「开机自启」登记的是当前可执行文件路径，移动解压目录后需重新勾选一次。
- macOS 若未做 Developer ID 签名 / 公证，另一台 Mac 首次打开需右键 → 打开，或执行 `xattr -dr com.apple.quarantine DrcomJLU.app`。

## 项目结构

```
Drcom/                   Qt Widgets（C++17）源码
  Drcom.h / Drcom.cpp    主窗口：登录流程、自动重连、保持唤醒、主题、托盘
  DrcomClient.*          Dr.COM 认证协议与心跳保活线程
  NavDialog.*            校园网址导航窗口
  Platform.*             平台抽象：开机自启、保持唤醒、主题/字体检测
  SecretStore.*          密码加密存储（DPAPI / Keychain / secret-tool / enc1）
  main.cpp               程序入口与 --self-test
  Drcom.ui / style*.qss  界面定义与浅色 / 深色样式
  images/                箭头小图标资源
docs/images/             README 截图
dist/                    各平台打包产物
```

## 免责声明

本项目仅用于学习交流，请遵守《吉林大学校园网络用户守则》及校园网相关管理规定，账号密码请勿泄露给他人。