# 吉林大学校园网认证客户端（DrcomJLU）

基于 **Qt 6** 编写的吉林大学 Dr.COM 校园网认证客户端，带完整的图形界面、系统托盘和跨平台支持.
主界面：浅色 / 深色主题（默认跟随系统，可在高级设置中切换)

## 独立校园网址导航

- 主界面「校园网址导航」打开独立导航窗口,点击即用默认浏览器打开。
- 主界面「校园网之窗」一键打开 Dr.COM 认证成功后的校园网信息推送门户。
- 导航窗口与主界面共用浅色 / 深色主题。

<p align="center">
  <img src="docs/images/light-nav.png" width="380" alt="校园网址导航（浅色）">
  &nbsp;&nbsp;
  <img src="docs/images/dark-nav.png" width="380" alt="校园网址导航（深色）">
</p>
<p align="center"><sub>校园网址导航：浅色 / 深色主题</sub></p>

## 保持唤醒

- 独立于登录状态的防休眠功能；主界面勾选「保持唤醒」，或在**托盘右键菜单**中直接开关。
- 三种模式：
  - **无限期**：一直保持唤醒，直到手动关闭；
  - **持续时长**：1 ~ 720 分钟，界面实时显示剩余时间；
  - **直到时刻**：保持到指定时间（若该时刻已过则顺延到次日）。
- 可选「屏幕常亮」，同时阻止显示器熄灭；关闭「保持唤醒」时自动释放。

## 系统托盘与后台运行

- 校园网认证需要持续发送心跳包，点击关闭按钮或最小化窗口都会**隐藏到系统托盘**继续运行，首次提示气泡说明。
- 单击 / 双击托盘图标恢复主界面。
- 托盘右键菜单：**显示主界面、立即登录、注销下线、保持唤醒（及唤醒模式：无限期 / 持续时长 / 直到时刻）、退出**。
- 部分没有系统托盘的 Linux 桌面环境，关闭窗口直接退出。

## 开机自启

- 主界面勾选「开机自启」即可：

## 界面与高级设置

- 浅色 / 深色主题：默认跟随系统，可在「高级设置 → 界面主题」手动切换，即时生效。
- 「高级设置」支持修改：认证服务器、服务器端口、本机 IP（`0.0.0.0` 自动）、首选 DNS、主机名、界面主题。

## 密码加密保存

配置文件不保存明文密码，只保存带防篡改校验的加密令牌 `passwordEnc`。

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


## 打包发布（解压即用）

| 平台 | 产物 | 使用方式 |
| --- | --- | --- |
| Windows x64 | `dist/DrcomJLU-2.0.0-windows-x64.zip` | 解压后双击 `Drcom.exe`（已附带 Qt DLL/插件与 VC 运行库，无需另装） |
| Linux x64 | `dist/DrcomJLU-2.0.0-linux-x86_64.tar.gz` | 解压后运行 `./DrcomJLU.sh`（Qt 库已随包附带，依赖系统桌面环境） |
| macOS | `dist/DrcomJLU-2.0.0-macos-src.zip`（源码包，内含 `packaging/package_macos.sh`） | 在 Mac 上执行 `bash packaging/package_macos.sh` 生成 `DrcomJLU.app` 压缩包 |

- 打包后的程序内「开机自启」登记的是当前可执行文件路径，移动解压目录后需重新勾选一次。
- Mac 首次打开需右键 → 打开，或执行 `xattr -dr com.apple.quarantine DrcomJLU.app`。

## 免责声明

本项目仅用于学习交流，请遵守《吉林大学校园网络用户守则》及校园网相关管理规定，账号密码请勿泄露给他人。