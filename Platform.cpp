#include "Platform.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QStyleHints>
#include <QtGlobal>

#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#include <string>
#include <vector>
#pragma comment(lib, "advapi32.lib")
#endif

#ifdef Q_OS_LINUX
#include <signal.h>
#include <unistd.h>
#endif

namespace {

// ============================================================================
// 保持唤醒：macOS / Linux 通过子进程持有防休眠断言
// ============================================================================
QProcess *g_inhibitProc = nullptr;

void stopInhibitor()
{
    if (!g_inhibitProc)
        return;
#ifdef Q_OS_LINUX
    // systemd-inhibit 以 setsid() 启动，自身为进程组组长；按进程组结束，连带 sh / sleep
    const qint64 pid = g_inhibitProc->processId();
    if (pid > 0)
        ::kill(-static_cast<pid_t>(pid), SIGTERM);
#endif
    if (g_inhibitProc->state() != QProcess::NotRunning) {
        g_inhibitProc->terminate();
        if (!g_inhibitProc->waitForFinished(1500))
            g_inhibitProc->kill();
        g_inhibitProc->waitForFinished(500);
    }
    delete g_inhibitProc;
    g_inhibitProc = nullptr;
}

#ifdef Q_OS_WIN
// ============================================================================
// Windows 开机自启：登录触发的计划任务（快）+ HKCU\Run 回退
// ============================================================================
QString winTaskName()
{
    return QStringLiteral("Drcom JLU Autostart");
}

QString winRunKeyPath()
{
    return QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows"
                          "\\CurrentVersion\\Run");
}

bool winTaskExists()
{
    QProcess p;
    p.start(QStringLiteral("schtasks"),
            {QStringLiteral("/Query"), QStringLiteral("/TN"), winTaskName()});
    if (!p.waitForFinished(12000))
        return false;
    p.readAllStandardOutput();
    p.readAllStandardError();
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

bool winRunKeyExists()
{
    QSettings runKey(winRunKeyPath(), QSettings::NativeFormat);
    return runKey.contains(QStringLiteral("DrcomJLU"));
}

QString winCurrentUserSid()
{
    HANDLE token = nullptr;
    QString sid;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        if (size > 0) {
            std::vector<char> buf(size);
            if (GetTokenInformation(token, TokenUser, buf.data(), size, &size)) {
                const TOKEN_USER *tu =
                    reinterpret_cast<const TOKEN_USER *>(buf.data());
                LPWSTR str = nullptr;
                if (ConvertSidToStringSidW(tu->User.Sid, &str)) {
                    sid = QString::fromWCharArray(str);
                    LocalFree(str);
                }
            }
        }
        CloseHandle(token);
    }
    return sid;
}

// 创建登录触发计划任务（XML 导入，UTF-16 编码，路径含中文安全）
bool winCreateTask()
{
    if (winTaskExists())
        return true;

    const QString sid = winCurrentUserSid();
    if (sid.isEmpty())
        return false;

    const QString exe = QDir::toNativeSeparators(
        QCoreApplication::applicationFilePath());
    const QString workDir = QDir::toNativeSeparators(
        QCoreApplication::applicationDirPath());

    const QString xml = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-16\"?>"
        "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
        "<RegistrationInfo><Author>Drcom JLU Client</Author>"
        "<Description>吉林大学校园网认证客户端开机自动启动</Description>"
        "</RegistrationInfo>"
        "<Triggers><LogonTrigger><Enabled>true</Enabled>"
        "<UserId>%1</UserId></LogonTrigger></Triggers>"
        "<Principals><Principal id=\"Author\"><UserId>%1</UserId>"
        "<LogonType>InteractiveToken</LogonType>"
        "<RunLevel>LeastPrivilege</RunLevel></Principal></Principals>"
        "<Settings>"
        "<MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
        "<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
        "<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
        "<AllowHardTerminate>true</AllowHardTerminate>"
        "<StartWhenAvailable>true</StartWhenAvailable>"
        "<RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>"
        "<IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd>"
        "<RestartOnIdle>false</RestartOnIdle></IdleSettings>"
        "<AllowStartOnDemand>true</AllowStartOnDemand>"
        "<Enabled>true</Enabled><Hidden>false</Hidden>"
        "<RunOnlyIfIdle>false</RunOnlyIfIdle><WakeToRun>false</WakeToRun>"
        "<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>"
        "<Priority>4</Priority>"
        "</Settings>"
        "<Actions Context=\"Author\"><Exec><Command>%2</Command>"
        "<WorkingDirectory>%3</WorkingDirectory></Exec></Actions>"
        "</Task>")
                            .arg(sid.toHtmlEscaped(), exe.toHtmlEscaped(),
                                 workDir.toHtmlEscaped());

    // utf-16le + BOM 写入临时文件（schtasks /XML 的推荐编码）
    const QString xmlPath =
        QDir::tempPath() + QStringLiteral("/drcom_autostart.xml");
    QFile f(xmlPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    QByteArray bytes;
    bytes.append('\xFF');
    bytes.append('\xFE');
    const std::u16string u16 = xml.toStdU16String();
    for (char16_t c : u16) {
        bytes.append(static_cast<char>(c & 0xFF));
        bytes.append(static_cast<char>((c >> 8) & 0xFF));
    }
    f.write(bytes);
    f.close();

    QProcess proc;
    proc.start(QStringLiteral("schtasks"),
               {QStringLiteral("/Create"), QStringLiteral("/XML"),
                QDir::toNativeSeparators(xmlPath), QStringLiteral("/TN"),
                winTaskName(), QStringLiteral("/F")});
    const bool ok = proc.waitForFinished(20000)
                    && proc.exitStatus() == QProcess::NormalExit
                    && proc.exitCode() == 0;
    proc.readAllStandardOutput();
    proc.readAllStandardError();
    QFile::remove(xmlPath);
    return ok;
}
#endif // Q_OS_WIN

#ifdef Q_OS_MACOS
QString macLaunchAgentPath()
{
    return QDir::homePath()
           + QStringLiteral("/Library/LaunchAgents/com.jlu.drcomjlu.plist");
}
#endif

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
QString linuxAutostartPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
           + QStringLiteral("/autostart/drcom-jlu.desktop");
}

// .desktop Exec 字段转义（含空格/引号/特殊字符路径）
QString desktopExecQuote(QString path)
{
    path.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    path.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    path.replace(QLatin1Char('$'), QStringLiteral("\\$"));
    path.replace(QLatin1Char('`'), QStringLiteral("\\`"));
    path.replace(QLatin1Char('%'), QStringLiteral("%%"));   // .desktop Exec 字段：% 须转义为 %%
    return QStringLiteral("\"%1\"").arg(path);
}
#endif

} // namespace

namespace Platform {

// ----------------------------------------------------------------------------
// 保持唤醒
// ----------------------------------------------------------------------------
void setKeepAwake(bool on, bool keepDisplay)
{
#ifdef Q_OS_WIN
    if (!on) {
        SetThreadExecutionState(ES_CONTINUOUS);
        return;
    }
    EXECUTION_STATE es = ES_CONTINUOUS | ES_SYSTEM_REQUIRED; // 防止系统睡眠
    if (keepDisplay)
        es |= ES_DISPLAY_REQUIRED;                          // 防止屏幕熄灭
    SetThreadExecutionState(es);
#elif defined(Q_OS_MACOS)
    stopInhibitor();
    if (!on)
        return;
    // caffeinate -i 阻止空闲睡眠，-d 阻止显示器睡眠，-w <pid> 随本进程退出
    const QString caff = QStringLiteral("/usr/bin/caffeinate");
    if (!QFileInfo::exists(caff))
        return;
    QStringList args;
    if (keepDisplay)
        args << QStringLiteral("-d");
    args << QStringLiteral("-i") << QStringLiteral("-w")
         << QString::number(QCoreApplication::applicationPid());
    g_inhibitProc = new QProcess;
    g_inhibitProc->start(caff, args);
#elif defined(Q_OS_UNIX)
    Q_UNUSED(keepDisplay)
    stopInhibitor();
    if (!on)
        return;
    const QString inhibit = QStandardPaths::findExecutable(
        QStringLiteral("systemd-inhibit"));
    if (inhibit.isEmpty())
        return;   // 无 systemd-logind 环境：静默跳过（不影响其他功能）
    // 用 sh 监视本进程 PID，父进程退出后自动结束，防止崩溃后残留抑制锁
    const QString script = QStringLiteral(
        "while kill -0 %1 2>/dev/null; do sleep 10; done")
                               .arg(QCoreApplication::applicationPid());
    g_inhibitProc = new QProcess;
    // 独立会话/进程组：停止时可按进程组结束，sh 与其 sleep 子进程不会残留
    g_inhibitProc->setChildProcessModifier([] { ::setsid(); });
    g_inhibitProc->start(inhibit, {
        QStringLiteral("--what=idle:sleep"),
        QStringLiteral("--who=DrcomJLU"),
        QStringLiteral("--why=keep awake"),
        QStringLiteral("--mode=block"),
        QStringLiteral("sh"), QStringLiteral("-c"), script
    });
#else
    Q_UNUSED(on)
    Q_UNUSED(keepDisplay)
#endif
}

// ----------------------------------------------------------------------------
// 开机自启
// ----------------------------------------------------------------------------
bool setAutoStart(bool on)
{
#ifdef Q_OS_WIN
    // 迁移：清理旧版启动目录快捷方式，避免启动两份
    QFile::remove(
        QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation)
        + QStringLiteral("/Startup/吉林大学校园网认证.lnk"));

    QSettings runKey(winRunKeyPath(), QSettings::NativeFormat);

    if (!on) {
        QProcess delTask;
        delTask.start(QStringLiteral("schtasks"),
                      {QStringLiteral("/Delete"), QStringLiteral("/TN"),
                       winTaskName(), QStringLiteral("/F")});
        delTask.waitForFinished(15000);
        delTask.readAllStandardOutput();
        delTask.readAllStandardError();
        runKey.remove(QStringLiteral("DrcomJLU"));
        runKey.sync();
        return true;
    }

    if (winCreateTask()) {                 // 首选：登录触发计划任务
        runKey.remove(QStringLiteral("DrcomJLU"));
        runKey.sync();
        return true;
    }

    // 回退：HKCU Run 注册表项（普通用户也可写，无需提权）
    runKey.setValue(QStringLiteral("DrcomJLU"),
                    QDir::toNativeSeparators(
                        QCoreApplication::applicationFilePath()));
    runKey.sync();
    return runKey.status() == QSettings::NoError;
#elif defined(Q_OS_MACOS)
    const QString plistPath = macLaunchAgentPath();
    if (!on) {
        QFile::remove(plistPath);
        return true;
    }
    QDir().mkpath(QFileInfo(plistPath).absolutePath());
    const QString exe = QCoreApplication::applicationFilePath();
    const QString workDir = QCoreApplication::applicationDirPath();
    // 若是 .app 包，使用 open -a 启动整个应用包（保证 Dock/激活行为正常）
    QStringList progArgs;
    const int bundlePos = exe.indexOf(QStringLiteral(".app/Contents/MacOS/"));
    if (bundlePos >= 0) {
        const QString bundle = exe.left(bundlePos + 4);
        progArgs << QStringLiteral("/usr/bin/open") << QStringLiteral("-a") << bundle;
    } else {
        progArgs << exe;
    }
    QString argsXml;
    for (const QString &a : progArgs)
        argsXml += QStringLiteral("<string>%1</string>").arg(a.toHtmlEscaped());
    const QString plist = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "  <key>Label</key><string>com.jlu.drcomjlu</string>\n"
        "  <key>ProgramArguments</key>\n"
        "  <array>%1</array>\n"
        "  <key>WorkingDirectory</key><string>%2</string>\n"
        "  <key>RunAtLoad</key><true/>\n"
        "  <key>KeepAlive</key><false/>\n"
        "  <key>ProcessType</key><string>Interactive</string>\n"
        "</dict>\n"
        "</plist>\n")
                              .arg(argsXml, workDir.toHtmlEscaped());
    QFile f(plistPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(plist.toUtf8());
    f.close();
    return true;
#elif defined(Q_OS_UNIX)
    const QString desktopPath = linuxAutostartPath();
    if (!on) {
        QFile::remove(desktopPath);
        return true;
    }
    QDir().mkpath(QFileInfo(desktopPath).absolutePath());
    const QString exe = QCoreApplication::applicationFilePath();
    const QString workDir = QCoreApplication::applicationDirPath();
    const QString desktop = QStringLiteral(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=吉林大学校园网认证客户端\n"
        "Comment=JLU Dr.COM campus network client\n"
        "Exec=%1\n"
        "Path=%2\n"
        "Terminal=false\n"
        "X-GNOME-Autostart-enabled=true\n")
                                .arg(desktopExecQuote(exe), workDir);
    QFile f(desktopPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(desktop.toUtf8());
    f.close();
    return true;
#else
    Q_UNUSED(on)
    return false;
#endif
}

bool isAutoStartEnabled()
{
#ifdef Q_OS_WIN
    return winTaskExists() || winRunKeyExists();
#elif defined(Q_OS_MACOS)
    return QFile::exists(macLaunchAgentPath());
#elif defined(Q_OS_UNIX)
    return QFile::exists(linuxAutostartPath());
#else
    return false;
#endif
}

// ----------------------------------------------------------------------------
// 系统深色模式检测
// ----------------------------------------------------------------------------
bool isSystemDarkMode()
{
    // Qt 6.5+：Windows 11 / macOS / Linux 桌面（通过 portal）可直接获得
    // （Ubuntu 22.04 仓库中的 Qt 6.2 没有 colorScheme()，走下方平台回退）
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    if (const QStyleHints *hints = QGuiApplication::styleHints()) {
        const Qt::ColorScheme scheme = hints->colorScheme();
        if (scheme == Qt::ColorScheme::Dark)
            return true;
        if (scheme == Qt::ColorScheme::Light)
            return false;
    }
#endif

#ifdef Q_OS_WIN
    QSettings reg(
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows"
                       "\\CurrentVersion\\Themes\\Personalize"),
        QSettings::NativeFormat);
    return reg.value(QStringLiteral("AppsUseLightTheme"), 1).toInt() == 0;
#elif defined(Q_OS_MACOS)
    QProcess p;
    p.start(QStringLiteral("/usr/bin/defaults"),
            {QStringLiteral("read"), QStringLiteral("-g"),
             QStringLiteral("AppleInterfaceStyle")});
    if (!p.waitForFinished(1500))
        return false;
    const QString out = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    return p.exitCode() == 0 && out.compare(QStringLiteral("Dark"), Qt::CaseInsensitive) == 0;
#elif defined(Q_OS_UNIX)
    QProcess gsettings;
    gsettings.start(QStringLiteral("gsettings"),
                    {QStringLiteral("get"),
                     QStringLiteral("org.gnome.desktop.interface"),
                     QStringLiteral("color-scheme")});
    if (gsettings.waitForFinished(1500)) {
        const QString out = QString::fromUtf8(gsettings.readAllStandardOutput());
        if (out.contains(QStringLiteral("prefer-dark"), Qt::CaseInsensitive))
            return true;
        if (out.contains(QStringLiteral("prefer-light"), Qt::CaseInsensitive))
            return false;
    }
    QProcess gtk;
    gtk.start(QStringLiteral("gsettings"),
              {QStringLiteral("get"),
               QStringLiteral("org.gnome.desktop.interface"),
               QStringLiteral("gtk-theme")});
    if (gtk.waitForFinished(1500)) {
        const QString out = QString::fromUtf8(gtk.readAllStandardOutput());
        return out.contains(QStringLiteral("-dark"), Qt::CaseInsensitive);
    }
    return false;
#else
    return false;
#endif
}

// ----------------------------------------------------------------------------
// 字体族
// ----------------------------------------------------------------------------
QStringList uiFontFamilies()
{
#ifdef Q_OS_WIN
    return {QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Microsoft YaHei")};
#elif defined(Q_OS_MACOS)
    return {QStringLiteral("PingFang SC"), QStringLiteral("Hiragino Sans GB"),
            QStringLiteral("Heiti SC")};
#else
    return {QStringLiteral("Noto Sans CJK SC"), QStringLiteral("Noto Sans SC"),
            QStringLiteral("WenQuanYi Micro Hei"), QStringLiteral("Droid Sans Fallback"),
            QStringLiteral("DejaVu Sans")};
#endif
}

QStringList iconFontFamilies()
{
#ifdef Q_OS_WIN
    return {QStringLiteral("Microsoft YaHei"), QStringLiteral("Microsoft YaHei UI")};
#elif defined(Q_OS_MACOS)
    return {QStringLiteral("PingFang SC"), QStringLiteral("STHeiti")};
#else
    return {QStringLiteral("Noto Sans CJK SC"), QStringLiteral("WenQuanYi Micro Hei"),
            QStringLiteral("DejaVu Sans")};
#endif
}

} // namespace Platform