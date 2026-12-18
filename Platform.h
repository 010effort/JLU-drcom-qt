#pragma once

#include <QStringList>

// ============================================================================
// 跨平台系统功能封装（Windows / macOS / Linux）
//   - 保持唤醒（阻止系统睡眠 / 可选阻止屏幕熄灭）
//   - 开机自启（登录时自动启动本程序）
//   - 系统深色主题检测
//   - 各平台推荐字体族（含中文）
// ============================================================================
namespace Platform {

// 保持唤醒：on=false 时释放所有保持状态。
// Windows: SetThreadExecutionState；macOS: caffeinate（-w <pid> 随进程退出）；
// Linux: systemd-inhibit（shell 监视父进程，父进程退出即释放）。
void setKeepAwake(bool on, bool keepDisplay);

// 开机自启：
//   Windows  —— 登录时触发计划任务（Priority 4），失败回退 HKCU\Run
//   macOS    —— ~/Library/LaunchAgents/com.jlu.drcomjlu.plist（RunAtLoad）
//   Linux    —— ~/.config/autostart/drcom-jlu.desktop（XDG Autostart）
// 返回是否设置成功（关闭时表示清理完成）。
bool setAutoStart(bool on);
bool isAutoStartEnabled();

// 系统当前是否处于深色模式
bool isSystemDarkMode();

// 界面 / 图标字体族（按优先级排列，Qt 会自动回退到首个可用字体）
QStringList uiFontFamilies();
QStringList iconFontFamilies();

} // namespace Platform