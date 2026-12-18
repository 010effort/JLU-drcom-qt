#include "Drcom.h"
#include "NavDialog.h"

#include <QMessageBox>
#include <QCloseEvent>
#include <QEvent>
#include <QMenu>
#include <QActionGroup>
#include <QTimer>
#include <QDialog>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QSpinBox>
#include <QNetworkInterface>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QFont>
#include <QApplication>
#include <QRegularExpression>
#include <QSysInfo>
#include <QVBoxLayout>
#include <QDesktopServices>
#include <QUrl>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCoreApplication>
#include <QDateTime>

#include "Platform.h"
#include "SecretStore.h"

namespace {

// 默认认证服务器参数（吉大校园网）
constexpr const char *kDefaultServer = "10.100.61.3";
constexpr int kDefaultPort = 61440;

QString normalizeMac(const QString &raw)
{
    QString s = raw.trimmed().toLower();
    s.remove(QRegularExpression(QStringLiteral("[:\\- ]")));
    return s;
}

bool isValidMac(const QString &mac)
{
    if (mac.size() != 12)
        return false;
    for (const QChar &c : mac) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    }
    return true;
}

} // namespace

Drcom::Drcom(QWidget *parent)
    : QMainWindow(parent)
    , m_settings(QSettings::IniFormat, QSettings::UserScope,
                 QStringLiteral("JLU"), QStringLiteral("DrcomJLU"))
{
    ui.setupUi(this);
    setWindowIcon(makeAppIcon());

    // ---- 后台认证客户端 ----
    m_client = new DrcomClient(this);
    connect(m_client, &DrcomClient::loginStarted,    this, &Drcom::onClientLoginStarted);
    connect(m_client, &DrcomClient::loginSucceeded,  this, &Drcom::onClientLoginSucceeded);
    connect(m_client, &DrcomClient::loginFailed,     this, &Drcom::onClientLoginFailed);
    connect(m_client, &DrcomClient::loggedOut,       this, &Drcom::onClientLoggedOut);
    connect(m_client, &DrcomClient::connectionLost,  this, &Drcom::onClientConnectionLost);

    // ---- 按钮与输入 ----
    connect(ui.btnLogin,       &QPushButton::clicked, this, &Drcom::onLoginClicked);
    connect(ui.btnLogout,      &QPushButton::clicked, this, &Drcom::onLogoutClicked);
    connect(ui.btnSettings,    &QPushButton::clicked, this, &Drcom::onSettingsClicked);
    connect(ui.btnRefreshMac,  &QPushButton::clicked, this, &Drcom::onRefreshMacClicked);
    connect(ui.btnNav,         &QPushButton::clicked, this, &Drcom::onNavClicked);
    connect(ui.btnWindow,      &QPushButton::clicked, this, &Drcom::onWindowClicked);
    connect(ui.editPassword,   &QLineEdit::returnPressed, this, &Drcom::onLoginClicked);
    connect(ui.chkAuto, &QCheckBox::toggled, this, [this](bool on) {
        if (on)
            ui.chkRemember->setChecked(true);
    });
    connect(ui.chkRemember, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loadingSettings)
            return;
        if (!on) {
            ui.chkAuto->setChecked(false);
            // 取消“记住密码”立即清除已保存的加密密码与系统钥匙串条目
            if (m_settings.contains(QStringLiteral("conf/passwordEnc"))
                || m_settings.contains(QStringLiteral("conf/password"))) {
                m_settings.remove(QStringLiteral("conf/passwordEnc"));
                m_settings.remove(QStringLiteral("conf/password"));
                m_settings.sync();
                SecretStore::forget();
            }
        }
    });
    connect(ui.chkReconnect, &QCheckBox::toggled, this, [this](bool on) {
        if (!on)
            cancelReconnect();
        if (!m_loadingSettings)
            saveCheckStates();          // 立即持久化，避免掉线时仍按旧配置自动重连
    });

    // ---- 保持唤醒 / 屏幕常亮 / 开机自启 ----
    connect(ui.chkAwake, &QCheckBox::toggled, this, [this](bool on) {
        if (!on)
            ui.chkAwakeDisplay->setChecked(false);
        if (m_loadingSettings)
            return;
        updateAwakeModeControls();
        setKeepAwakeState();
        saveCheckStates();
        if (m_actAwakeToggle)
            m_actAwakeToggle->setChecked(on);   // 同步托盘开关
    });
    connect(ui.chkAwakeDisplay, &QCheckBox::toggled, this, [this](bool on) {
        if (on)
            ui.chkAwake->setChecked(true);
        if (m_loadingSettings)
            return;
        setKeepAwakeState();
        saveCheckStates();
    });
    connect(ui.comboAwakeMode, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_loadingSettings)
            return;
        updateAwakeModeControls();
        setKeepAwakeState();
        saveCheckStates();
        for (int i = 0; i < 3; ++i)             // 同步托盘模式选项
            if (m_actAwakeMode[i])
                m_actAwakeMode[i]->setChecked(ui.comboAwakeMode->currentIndex() == i);
    });
    connect(ui.spinAwakeMinutes, &QSpinBox::valueChanged, this, [this](int) {
        if (m_loadingSettings)
            return;
        if (ui.chkAwake->isChecked() && ui.comboAwakeMode->currentIndex() == 1)
            setKeepAwakeState();
        saveCheckStates();
    });
    connect(ui.timeAwakeUntil, &QTimeEdit::timeChanged, this, [this](const QTime &) {
        if (m_loadingSettings)
            return;
        if (ui.chkAwake->isChecked() && ui.comboAwakeMode->currentIndex() == 2)
            setKeepAwakeState();
        saveCheckStates();
    });
    connect(ui.chkAutoStart, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loadingSettings)
            return;
        setAutoStart(on);
        saveCheckStates();
    });

    // ---- 自动重连定时器（心跳掉线后触发，退避重连） ----
    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    connect(m_reconnectTimer, &QTimer::timeout, this, &Drcom::onReconnectTick);

    // ---- 保持唤醒倒计时定时器（时长/直到时刻模式） ----
    m_awakeTimer = new QTimer(this);
    m_awakeTimer->setInterval(1000);
    connect(m_awakeTimer, &QTimer::timeout, this, &Drcom::onAwakeTick);

    // ---- 系统托盘 ----
    m_tray = new QSystemTrayIcon(makeAppIcon(), this);
    m_tray->setToolTip(QStringLiteral("吉林大学校园网认证客户端 · 未连接"));
    QMenu *trayMenu = new QMenu(this);
    QAction *actShow   = trayMenu->addAction(QStringLiteral("显示主界面"));
    QAction *actLogin  = trayMenu->addAction(QStringLiteral("立即登录"));
    QAction *actLogout = trayMenu->addAction(QStringLiteral("注销下线"));
    // ---- 托盘唤醒控制（独立于登录状态，随时可用） ----
    trayMenu->addSeparator();
    m_actAwakeToggle = trayMenu->addAction(QStringLiteral("保持唤醒"));
    m_actAwakeToggle->setCheckable(true);
    m_actAwakeToggle->setChecked(ui.chkAwake->isChecked());
    connect(m_actAwakeToggle, &QAction::toggled, this, [this](bool on) {
        ui.chkAwake->setChecked(on);   // 统一走主界面入口，避免两套状态
    });
    QMenu *awakeModeMenu = new QMenu(QStringLiteral("唤醒模式"), trayMenu);
    QActionGroup *awakeGrp = new QActionGroup(awakeModeMenu);
    awakeGrp->setExclusive(true);
    const QStringList awakeModes = {QStringLiteral("无限期"),
                                    QStringLiteral("持续时长"),
                                    QStringLiteral("直到时刻")};
    for (int i = 0; i < awakeModes.size(); ++i) {
        QAction *a = awakeModeMenu->addAction(awakeModes.at(i));
        a->setCheckable(true);
        a->setChecked(ui.comboAwakeMode->currentIndex() == i);
        awakeGrp->addAction(a);
        m_actAwakeMode[i] = a;
        connect(a, &QAction::triggered, this, [this, i] {
            ui.comboAwakeMode->setCurrentIndex(i);
        });
    }
    trayMenu->addMenu(awakeModeMenu);
    trayMenu->addSeparator();
    QAction *actExit   = trayMenu->addAction(QStringLiteral("退出"));
    connect(actShow, &QAction::triggered, this, [this] {
        showNormal();
        activateWindow();
        raise();
    });
    connect(actLogin, &QAction::triggered, this, [this] { attemptLogin(false); });
    connect(actLogout, &QAction::triggered, this, [this] { onLogoutClicked(); });
    m_actLogin = actLogin;
    m_actLogout = actLogout;
    connect(actExit, &QAction::triggered, this, [this] {
        m_closing = true;
        m_client->requestStop();
        m_tray->hide();
        QApplication::quit();
    });
    m_tray->setContextMenu(trayMenu);
    connect(m_tray, &QSystemTrayIcon::activated, this, &Drcom::onTrayActivated);
    m_tray->show();

    // ---- 读取配置并填充界面 ----
    loadSettings();
    applyTheme();                     // 按配置/系统主题加载浅色或深色样式
    if (ui.editMac->text().isEmpty())
        detectMac();

    setUiState(StateOffline);

    // 首次运行提示（密码加密保存说明）
    if (!m_settings.value(QStringLiteral("conf/warningSeen"), false).toBool()) {
        m_settings.setValue(QStringLiteral("conf/warningSeen"), true);
        m_settings.sync();
        QMessageBox::information(
            this, QStringLiteral("提示"),
            QStringLiteral("勾选「记住密码」时，密码会加密保存：\n"
                           "· Windows：DPAPI（绑定当前 Windows 用户）\n"
                           "· macOS：系统登录钥匙串\n"
                           "· Linux：系统密钥环（secret-tool），无则使用本机密钥文件加密\n"
                           "仅当前系统用户可解密，请勿将配置文件复制到公共电脑。\n\n"
                           "MAC 地址请填写 12 位小写十六进制，可点击「自动获取」。"));
    }

    // 启动时自动连接（勾选「自动连接」且已保存密码时生效）
    QTimer::singleShot(800, this, &Drcom::tryAutoConnect);
}

Drcom::~Drcom()
{
    if (m_awakeApplied)
        Platform::setKeepAwake(false, false);   // 退出前主动释放保持唤醒（Linux 结束 systemd-inhibit 进程组）
    if (m_client)
        m_client->requestStop();
}

void Drcom::closeEvent(QCloseEvent *event)
{
    if (m_closing) {
        event->accept();
        return;
    }
    // 关闭按钮 = 最小化到托盘；系统无托盘（部分 Linux 桌面）时直接退出
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        event->accept();
        return;
    }
    event->ignore();
    hide();
    showTrayMessage(QStringLiteral("吉林大学校园网认证客户端"),
                    QStringLiteral("程序仍在后台运行，双击托盘图标可显示主界面。"));
}

void Drcom::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    // 最小化按钮同样隐藏到托盘（认证需持续发送心跳包，保持后台运行）
    if (event->type() == QEvent::WindowStateChange && isMinimized()
        && QSystemTrayIcon::isSystemTrayAvailable()) {
        QTimer::singleShot(0, this, [this] {
            hide();
            showTrayMessage(QStringLiteral("吉林大学校园网认证客户端"),
                            QStringLiteral("已最小化到托盘，认证连接保持运行。"));
        });
    }
}

// ------------------------------------------------------------------
// 登录 / 注销
// ------------------------------------------------------------------
void Drcom::onLoginClicked()
{
    attemptLogin(false);
}

bool Drcom::attemptLogin(bool silent, bool fromReconnect)
{
    if (m_client->isRunning())
        return false;

    const QString account = ui.editAccount->text().trimmed();
    const QString password = ui.editPassword->text();
    QString mac = normalizeMac(ui.editMac->text());

    QString error;
    if (account.isEmpty() || password.isEmpty())
        error = QStringLiteral("请输入账号和密码。");
    else if (!isValidMac(mac))
        error = QStringLiteral("MAC 地址格式不正确，应为 12 位十六进制，例如 f83dc6de1cf6。");
    else if (password.size() > 16)
        error = QStringLiteral("密码过长，请控制在 16 位以内（协议限制）。");
    if (!error.isEmpty()) {
        if (!silent)
            QMessageBox::warning(this, QStringLiteral("提示"), error);
        return false;
    }
    ui.editMac->setText(mac);

    // 用户手动登录：接管控制，退出自动重连流程
    if (!fromReconnect)
        cancelReconnect();

    // 保存选项与凭据（密码加密存储）
    const bool saved = saveCredentials();
    saveCheckStates();
    if (!saved && ui.chkRemember->isChecked() && !silent)
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("密码加密保存失败，本次密码未写入配置文件。"));

    m_silentLogin = silent;   // 静默自动登录/自动重连：失败时不重复弹托盘通知
    m_client->startLogin(account, password, QByteArray::fromHex(mac.toLatin1()), buildConfig());
    return true;
}

void Drcom::tryAutoConnect()
{
    if (!ui.chkAuto->isChecked())
        return;
    if (!hasSavedCredentials())   // 未保存密码时不自动连接
        return;
    attemptLogin(true);
}

bool Drcom::hasSavedCredentials() const
{
    return !ui.editAccount->text().trimmed().isEmpty()
        && !ui.editPassword->text().isEmpty()
        && isValidMac(normalizeMac(ui.editMac->text()));
}

void Drcom::onLogoutClicked()
{
    cancelReconnect();                    // 无论是否在重连等待中，注销即退出重连流程
    if (!m_client->isRunning())
        return;
    setStatusText(QStringLiteral("正在注销…"));
    m_client->requestStop();
}

// ------------------------------------------------------------------
// 校园网址导航 / 校园网之窗
// ------------------------------------------------------------------
void Drcom::onNavClicked()
{
    NavDialog dlg(this);
    dlg.exec();
}

void Drcom::onWindowClicked()
{
    // 校园网之窗：认证成功后的校园网信息推送门户
    QDesktopServices::openUrl(QUrl(QStringLiteral("http://login.jlu.edu.cn/notice.php")));
}

// ------------------------------------------------------------------
// 自动重连（心跳掉线后触发）
// ------------------------------------------------------------------
void Drcom::handleDropped()
{
    if (m_reconnectArmed)
        return;                       // 已在重连流程中
    if (!ui.chkReconnect->isChecked())   // 以界面开关为准（取消勾选即持久化）
        return;
    if (!hasSavedCredentials())
        return;                       // 没有可用凭据，无法自动重连
    m_reconnectArmed = true;
    m_reconnectDelay = 5;
    scheduleReconnect();
}

void Drcom::scheduleReconnect()
{
    if (!m_reconnectArmed)
        return;
    setStatusText(QStringLiteral("已断开，%1 秒后自动重连…").arg(m_reconnectDelay));
    m_reconnectTimer->start(m_reconnectDelay * 1000);
}

void Drcom::cancelReconnect()
{
    m_reconnectArmed = false;
    if (m_reconnectTimer)
        m_reconnectTimer->stop();
}

void Drcom::onReconnectTick()
{
    if (!m_reconnectArmed)
        return;
    if (!hasSavedCredentials()) {
        cancelReconnect();
        return;
    }
    if (m_client->isRunning()) {      // 上一次尝试还在进行中
        scheduleReconnect();
        return;
    }
    if (attemptLogin(true, true))
        m_reconnectDelay = qMin(m_reconnectDelay * 2, 60);   // 下次失败间隔翻倍
    else
        cancelReconnect();            // 账号/密码/MAC 校验不通过，继续重试没有意义
}

// ------------------------------------------------------------------
// 客户端信号处理
// ------------------------------------------------------------------
void Drcom::onClientLoginStarted()
{
    setUiState(StateLoggingIn);
    setStatusText(QStringLiteral("正在认证…"));
}

void Drcom::onClientLoginSucceeded(const QString &ip)
{
    m_onlineIp = ip;
    cancelReconnect();                    // 认证成功，退出重连流程
    setUiState(StateOnline);
    setIpText(ip);
    setStatusText(QStringLiteral("已连接"));
    m_tray->setToolTip(QStringLiteral("吉林大学校园网认证客户端 · 已连接 %1").arg(ip));
    showTrayMessage(QStringLiteral("认证成功"),
                    QStringLiteral("校园网认证成功，当前 IP：%1").arg(ip));
}

void Drcom::onClientLoginFailed(int code, const QString &message)
{
    setUiState(StateOffline);
    setIpText(QString());
    setStatusText(QStringLiteral("认证失败：%1").arg(message));

    // 账号或密码错误时清除已保存的密码（与官方客户端一致）。
    // 注：0x15 为真实的“客户端版本号错误”（服务器对 servicePack/AUTH_VERSION
    // 不一致客户端的拒绝），不按凭据错误处理；本客户端已与现网可登录客户端
    // （github.com/ZincGluxx/drcom-net-client）的协议常量逐字节对齐。
    const bool credentialError = (code == DrcomClient::ErrWrongPass);
    if (credentialError) {
        m_settings.remove(QStringLiteral("conf/password"));
        m_settings.remove(QStringLiteral("conf/passwordEnc"));
        m_settings.sync();
        SecretStore::forget();
    }

    if (m_reconnectArmed) {
        // 自动重连中：凭据错误则放弃，其余错误按退避继续重试
        if (credentialError || code == DrcomClient::ErrUserTerminated)
            cancelReconnect();
        else
            scheduleReconnect();
    }

    if (!m_silentLogin)   // 静默自动重连失败只更新状态栏，不反复弹托盘通知
        showTrayMessage(QStringLiteral("认证失败"), message, QSystemTrayIcon::Warning);
    if (isVisible() && !m_reconnectArmed) {
        QMessageBox::warning(this, QStringLiteral("认证失败"), message);
    }
}

void Drcom::onClientLoggedOut()
{
    cancelReconnect();                    // 用户主动注销，不再自动重连
    setUiState(StateOffline);
    setIpText(QString());
    setStatusText(QStringLiteral("已注销"));
    m_tray->setToolTip(QStringLiteral("吉林大学校园网认证客户端 · 未连接"));
}

void Drcom::onClientConnectionLost()
{
    setUiState(StateOffline);
    setIpText(QString());
    setStatusText(QStringLiteral("已断开：与服务器心跳中断"));
    m_tray->setToolTip(QStringLiteral("吉林大学校园网认证客户端 · 已断开"));
    showTrayMessage(QStringLiteral("连接已断开"),
                    QStringLiteral("与认证服务器心跳中断，网络可能已断开。"),
                    QSystemTrayIcon::Warning);
    handleDropped();                      // 尝试自动重连
}

void Drcom::onTrayActivated(QSystemTrayIcon::ActivationReason reason)
{
    if (reason == QSystemTrayIcon::DoubleClick || reason == QSystemTrayIcon::Trigger) {
        showNormal();
        activateWindow();
        raise();
    }
}

// ------------------------------------------------------------------
// 高级设置对话框
// ------------------------------------------------------------------
void Drcom::onSettingsClicked()
{
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("高级设置"));
    dlg.setMinimumWidth(360);

    auto *editServer = new QLineEdit(
        m_settings.value(QStringLiteral("conf/server"), QString::fromLatin1(kDefaultServer)).toString(), &dlg);
    auto *spinPort = new QSpinBox(&dlg);
    spinPort->setRange(1, 65535);
    spinPort->setValue(m_settings.value(QStringLiteral("conf/port"), kDefaultPort).toInt());
    auto *editHostIp = new QLineEdit(
        m_settings.value(QStringLiteral("conf/hostIp"), QStringLiteral("0.0.0.0")).toString(), &dlg);
    editHostIp->setPlaceholderText(QStringLiteral("0.0.0.0 表示自动"));
    auto *editDns = new QLineEdit(
        m_settings.value(QStringLiteral("conf/dns"), QStringLiteral("10.10.10.10")).toString(), &dlg);
    auto *editHostName = new QLineEdit(
        m_settings.value(QStringLiteral("conf/hostName"),
                         QSysInfo::machineHostName()).toString(), &dlg);

    auto *comboTheme = new QComboBox(&dlg);
    comboTheme->addItem(QStringLiteral("跟随系统"));
    comboTheme->addItem(QStringLiteral("浅色"));
    comboTheme->addItem(QStringLiteral("深色"));
    comboTheme->setCurrentIndex(
        m_settings.value(QStringLiteral("conf/theme"), 0).toInt());

    auto *form = new QFormLayout;
    form->addRow(QStringLiteral("认证服务器"), editServer);
    form->addRow(QStringLiteral("服务器端口"), spinPort);
    form->addRow(QStringLiteral("本机 IP"), editHostIp);
    form->addRow(QStringLiteral("首选 DNS"), editDns);
    form->addRow(QStringLiteral("主机名"), editHostName);
    form->addRow(QStringLiteral("界面主题"), comboTheme);

    auto *hint = new QLabel(QStringLiteral("以上参数一般无需修改，仅当校园网认证服务器变更时使用。"), &dlg);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color:#8a9199;font-size:12px;"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    auto *layout = new QVBoxLayout(&dlg);
    layout->addLayout(form);
    layout->addWidget(hint);
    layout->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted)
        return;

    m_settings.setValue(QStringLiteral("conf/server"), editServer->text().trimmed().isEmpty()
                            ? QString::fromLatin1(kDefaultServer) : editServer->text().trimmed());
    m_settings.setValue(QStringLiteral("conf/port"), spinPort->value());
    m_settings.setValue(QStringLiteral("conf/hostIp"), editHostIp->text().trimmed().isEmpty()
                            ? QStringLiteral("0.0.0.0") : editHostIp->text().trimmed());
    m_settings.setValue(QStringLiteral("conf/dns"), editDns->text().trimmed().isEmpty()
                            ? QStringLiteral("10.10.10.10") : editDns->text().trimmed());
    m_settings.setValue(QStringLiteral("conf/hostName"), editHostName->text().trimmed());
    m_settings.setValue(QStringLiteral("conf/theme"), comboTheme->currentIndex());
    m_settings.sync();
    applyTheme();   // 主题切换立即生效
    ui.appSubLabel->setText(QStringLiteral("Dr.COM 校园网认证客户端 · 服务器 %1:%2")
                                .arg(m_settings.value(QStringLiteral("conf/server")).toString())
                                .arg(m_settings.value(QStringLiteral("conf/port")).toInt()));
}

// ------------------------------------------------------------------
// MAC 地址自动获取
// ------------------------------------------------------------------
void Drcom::onRefreshMacClicked()
{
    detectMac();
}

void Drcom::detectMac()
{
    const QList<QNetworkInterface> ifaces = QNetworkInterface::allInterfaces();
    QString best;
    for (const QNetworkInterface &iface : ifaces) {
        if (!(iface.flags() & QNetworkInterface::IsUp))
            continue;
        if (iface.flags() & QNetworkInterface::IsLoopBack)
            continue;
        const QString name = iface.name().toLower();
        if (name.contains(QStringLiteral("virtual")) ||
            name.contains(QStringLiteral("vmnet")) ||
            name.contains(QStringLiteral("vbox")) ||
            name.contains(QStringLiteral("docker")) ||
            name.contains(QStringLiteral("npcap")) ||
            name.contains(QStringLiteral("bluetooth")) ||
            name.contains(QStringLiteral("tunnel")))
            continue;
        const QString hw = iface.hardwareAddress().remove(QLatin1Char(':')).toLower();
        if (hw.size() == 12 && hw != QString(12, QLatin1Char('0'))) {
            best = hw;
            // 优先以太网 / WiFi
            if (iface.type() == QNetworkInterface::Ethernet ||
                iface.type() == QNetworkInterface::Wifi)
                break;
        }
    }
    if (!best.isEmpty())
        ui.editMac->setText(best);
}

// ------------------------------------------------------------------
// 配置读写
// ------------------------------------------------------------------
void Drcom::loadSettings()
{
    // 加载期间抑制控件信号的副作用：不写回配置、不重建自启项、不反复应用唤醒；加载完成后统一应用一次
    m_loadingSettings = true;

    ui.editAccount->setText(m_settings.value(QStringLiteral("conf/account")).toString());

    // 密码：新格式为加密 token（conf/passwordEnc），跨平台由 SecretStore 解密；
    // 旧版明文 conf/password 自动迁移为加密存储并删除明文
    QString password;
    const QString token = m_settings.value(QStringLiteral("conf/passwordEnc")).toString();
    if (SecretStore::isToken(token)) {
        password = SecretStore::decrypt(token);
    } else if (m_settings.contains(QStringLiteral("conf/password"))) {
        const QString legacy = m_settings.value(QStringLiteral("conf/password")).toString();
        password = legacy;
        if (!legacy.isEmpty()) {
            const QString newToken = SecretStore::encrypt(legacy);
            if (!newToken.isEmpty()) {
                m_settings.setValue(QStringLiteral("conf/passwordEnc"), newToken);
                m_settings.remove(QStringLiteral("conf/password"));
                m_settings.sync();
            }
        } else {
            m_settings.remove(QStringLiteral("conf/password"));
            m_settings.sync();
        }
    }
    ui.editPassword->setText(password);
    ui.editMac->setText(m_settings.value(QStringLiteral("conf/mac")).toString());
    ui.chkRemember->setChecked(m_settings.value(QStringLiteral("conf/remember"), false).toBool());
    ui.chkAuto->setChecked(m_settings.value(QStringLiteral("conf/autoLogin"), false).toBool());
    ui.chkReconnect->setChecked(m_settings.value(QStringLiteral("conf/autoReconnect"), true).toBool());
    // 先恢复唤醒模式控件，再恢复勾选
    ui.comboAwakeMode->setCurrentIndex(
        m_settings.value(QStringLiteral("conf/awakeMode"), 0).toInt());
    ui.spinAwakeMinutes->setValue(
        m_settings.value(QStringLiteral("conf/awakeMinutes"), 60).toInt());
    ui.timeAwakeUntil->setTime(QTime::fromString(
        m_settings.value(QStringLiteral("conf/awakeUntil"),
                         QTime::currentTime().addSecs(3600)
                             .toString(QStringLiteral("HH:mm"))).toString(),
        QStringLiteral("HH:mm")));
    ui.chkAwake->setChecked(m_settings.value(QStringLiteral("conf/keepAwake"), false).toBool());
    ui.chkAwakeDisplay->setChecked(m_settings.value(QStringLiteral("conf/keepDisplay"), false).toBool());
    ui.chkAutoStart->setChecked(
        m_settings.value(QStringLiteral("conf/autoStart"), false).toBool()
        && Platform::isAutoStartEnabled());

    m_loadingSettings = false;

    // 加载完成：统一应用一次界面/系统状态并同步托盘菜单
    updateAwakeModeControls();
    setKeepAwakeState();
    if (m_actAwakeToggle)
        m_actAwakeToggle->setChecked(ui.chkAwake->isChecked());
    for (int i = 0; i < 3; ++i)
        if (m_actAwakeMode[i])
            m_actAwakeMode[i]->setChecked(ui.comboAwakeMode->currentIndex() == i);
    saveCheckStates();   // 与磁盘配置对齐（例如系统里的自启项被外部删除时同步为未勾选）

    ui.appSubLabel->setText(QStringLiteral("Dr.COM 校园网认证客户端 · 服务器 %1:%2")
                                .arg(m_settings.value(QStringLiteral("conf/server"),
                                                     QString::fromLatin1(kDefaultServer)).toString())
                                .arg(m_settings.value(QStringLiteral("conf/port"), kDefaultPort).toInt()));
}

bool Drcom::saveCredentials()
{
    m_settings.setValue(QStringLiteral("conf/account"), ui.editAccount->text().trimmed());
    m_settings.remove(QStringLiteral("conf/password"));   // 不再写入明文密码
    bool ok = true;
    if (ui.chkRemember->isChecked()) {
        const QString plain = ui.editPassword->text();
        const QString existing = m_settings.value(QStringLiteral("conf/passwordEnc")).toString();
        // 密码未变则复用已有密文，避免每次登录/自动重连都重写 DPAPI 密文或系统钥匙串条目
        if (!(SecretStore::isToken(existing) && SecretStore::decrypt(existing) == plain)) {
            const QString token = SecretStore::encrypt(plain);
            if (token.isEmpty()) {
                m_settings.remove(QStringLiteral("conf/passwordEnc"));
                ok = false;
            } else {
                m_settings.setValue(QStringLiteral("conf/passwordEnc"), token);
            }
        }
    } else {
        if (m_settings.contains(QStringLiteral("conf/passwordEnc"))
            || m_settings.contains(QStringLiteral("conf/password"))) {
            m_settings.remove(QStringLiteral("conf/passwordEnc"));
            m_settings.remove(QStringLiteral("conf/password"));
            SecretStore::forget();
        }
    }
    m_settings.setValue(QStringLiteral("conf/mac"), normalizeMac(ui.editMac->text()));
    m_settings.sync();
    return ok;
}

void Drcom::saveCheckStates()
{
    if (m_loadingSettings)
        return;
    m_settings.setValue(QStringLiteral("conf/remember"), ui.chkRemember->isChecked());
    m_settings.setValue(QStringLiteral("conf/autoLogin"), ui.chkAuto->isChecked());
    m_settings.setValue(QStringLiteral("conf/autoReconnect"), ui.chkReconnect->isChecked());
    m_settings.setValue(QStringLiteral("conf/keepAwake"), ui.chkAwake->isChecked());
    m_settings.setValue(QStringLiteral("conf/keepDisplay"), ui.chkAwakeDisplay->isChecked());
    m_settings.setValue(QStringLiteral("conf/awakeMode"), ui.comboAwakeMode->currentIndex());
    m_settings.setValue(QStringLiteral("conf/awakeMinutes"), ui.spinAwakeMinutes->value());
    m_settings.setValue(QStringLiteral("conf/awakeUntil"),
                       ui.timeAwakeUntil->time().toString(QStringLiteral("HH:mm")));
    m_settings.setValue(QStringLiteral("conf/autoStart"), ui.chkAutoStart->isChecked());
    m_settings.sync();
}

DrcomConfig Drcom::buildConfig() const
{
    DrcomConfig cfg;
    cfg.server = m_settings.value(QStringLiteral("conf/server"),
                                  QString::fromLatin1(kDefaultServer)).toString();
    cfg.port = static_cast<quint16>(m_settings.value(QStringLiteral("conf/port"), kDefaultPort).toInt());
    cfg.hostIp = m_settings.value(QStringLiteral("conf/hostIp"), QStringLiteral("0.0.0.0")).toString();
    cfg.primaryDns = m_settings.value(QStringLiteral("conf/dns"),
                                      QStringLiteral("10.10.10.10")).toString();
    cfg.hostName = m_settings.value(QStringLiteral("conf/hostName"),
                                    QSysInfo::machineHostName()).toString();
    return cfg;
}

// ------------------------------------------------------------------
// 界面状态
// ------------------------------------------------------------------
void Drcom::setUiState(UiState state)
{
    m_state = state;
    const bool logging = (state == StateLoggingIn);
    const bool online = (state == StateOnline);

    ui.editAccount->setEnabled(!logging && !online);
    ui.editPassword->setEnabled(!logging && !online);
    ui.editMac->setEnabled(!logging && !online);
    ui.btnRefreshMac->setEnabled(!logging && !online);
    ui.chkRemember->setEnabled(!logging);
    ui.chkAuto->setEnabled(!logging);
    ui.btnSettings->setEnabled(!logging);

    ui.btnLogin->setEnabled(!logging && !online);
    ui.btnLogin->setText(logging ? QStringLiteral("认证中…") : QStringLiteral("登　录"));
    ui.btnLogout->setEnabled(logging || online);

    if (m_actLogin)
        m_actLogin->setEnabled(!logging && !online);
    if (m_actLogout)
        m_actLogout->setEnabled(logging || online);

    switch (state) {
    case StateOffline:  setStatusDot(QStringLiteral("#c4c9d1")); break;
    case StateLoggingIn:setStatusDot(QStringLiteral("#f5a623")); break;
    case StateOnline:   setStatusDot(QStringLiteral("#22b573")); break;
    }
}

void Drcom::setStatusDot(const QString &color)
{
    ui.statusDot->setStyleSheet(QStringLiteral(
        "background:%1;border-radius:6px;").arg(color));
}

void Drcom::setStatusText(const QString &text)
{
    ui.statusLabel->setText(text);
}

void Drcom::setIpText(const QString &ip)
{
    ui.ipLabel->setText(ip.isEmpty() ? QStringLiteral("IP: --")
                                     : QStringLiteral("IP: %1").arg(ip));
}

void Drcom::showTrayMessage(const QString &title, const QString &msg,
                            QSystemTrayIcon::MessageIcon icon)
{
    if (QSystemTrayIcon::isSystemTrayAvailable() && m_tray)
        m_tray->showMessage(title, msg, icon, 4000);
}

// ------------------------------------------------------------------
// 保持唤醒（PowerToys Awake 式，三模式）：
//   0=无限期  1=持续时长(分钟)  2=直到时刻
// ------------------------------------------------------------------
void Drcom::setKeepAwakeState()
{
    if (m_awakeTimer)
        m_awakeTimer->stop();

    const bool active = ui.chkAwake->isChecked();
    const bool display = ui.chkAwakeDisplay->isChecked();

    if (!active) {
        if (m_awakeApplied) {          // 只在真正应用过时才释放（跨平台，见 Platform.cpp）
            Platform::setKeepAwake(false, false);
            m_awakeApplied = false;
            m_awakeDisplayApplied = false;
        }
        updateAwakeHint();             // 显示「未启用」
        return;
    }

    const int mode = ui.comboAwakeMode->currentIndex();
    if (mode == 1) {
        m_awakeEnd = QDateTime::currentDateTime()
                         .addSecs(ui.spinAwakeMinutes->value() * 60);
    } else if (mode == 2) {
        QDateTime end(QDate::currentDate(), ui.timeAwakeUntil->time());
        if (end <= QDateTime::currentDateTime())
            end = end.addDays(1);       // 目标时刻已过则顺延到次日
        m_awakeEnd = end;
    }

    // 应用系统保持唤醒（Windows: SetThreadExecutionState；macOS: caffeinate；Linux: systemd-inhibit）
    // 仅在开关或「屏幕常亮」变化时才重新申请，避免仅修改时长/模式时反复重启 caffeinate / systemd-inhibit
    if (!m_awakeApplied || display != m_awakeDisplayApplied) {
        Platform::setKeepAwake(true, display);
        m_awakeApplied = true;
        m_awakeDisplayApplied = display;
    }

    updateAwakeHint();
    if (mode != 0 && m_awakeTimer)
        m_awakeTimer->start(1000);      // 时长/直到模式每秒刷新倒计时
}

// 按模式显示/启用对应输入控件
void Drcom::updateAwakeModeControls()
{
    const bool active = ui.chkAwake->isChecked();
    const int mode = ui.comboAwakeMode->currentIndex();
    ui.comboAwakeMode->setEnabled(active);
    ui.spinAwakeMinutes->setEnabled(active && mode == 1);
    ui.timeAwakeUntil->setEnabled(active && mode == 2);
    ui.labelAwakeHint->setVisible(true);   // 未启用也显示「未启用」文字
}

// 刷新提示：未启用 / 无限期 / 剩余时间 / 目标时刻
void Drcom::updateAwakeHint()
{
    if (!ui.chkAwake->isChecked()) {
        ui.labelAwakeHint->setText(QStringLiteral("未启用"));
        return;
    }
    const int mode = ui.comboAwakeMode->currentIndex();
    if (mode == 1) {
        const qint64 remainMs = QDateTime::currentDateTime().msecsTo(m_awakeEnd);
        const int secs = remainMs > 0 ? static_cast<int>(remainMs / 1000) : 0;
        ui.labelAwakeHint->setText(
            QStringLiteral("剩余 %1:%2:%3")
                .arg(secs / 3600, 2, 10, QLatin1Char('0'))
                .arg((secs % 3600) / 60, 2, 10, QLatin1Char('0'))
                .arg(secs % 60, 2, 10, QLatin1Char('0')));
    } else if (mode == 2) {
        ui.labelAwakeHint->setText(
            QStringLiteral("至 %1").arg(ui.timeAwakeUntil->time()
                                            .toString(QStringLiteral("HH:mm"))));
    } else {
        ui.labelAwakeHint->setText(QStringLiteral("无限期"));
    }
}

// 倒计时到点：自动结束保持唤醒（恢复系统自动睡眠）
void Drcom::onAwakeTick()
{
    if (!ui.chkAwake->isChecked()) {
        if (m_awakeTimer)
            m_awakeTimer->stop();
        return;
    }
    const int mode = ui.comboAwakeMode->currentIndex();
    if (mode == 0) {
        if (m_awakeTimer)
            m_awakeTimer->stop();
        updateAwakeHint();
        return;
    }
    if (QDateTime::currentDateTime() >= m_awakeEnd) {
        ui.chkAwake->setChecked(false);   // 触发 toggled -> 清除保持状态
        showTrayMessage(QStringLiteral("保持唤醒"),
                        QStringLiteral("设置的保持唤醒时长已结束，系统恢复自动睡眠。"));
        return;
    }
    updateAwakeHint();
}

// ------------------------------------------------------------------
// 开机自启（跨平台，具体实现见 Platform.cpp）
//   Windows: 登录时触发计划任务（失败回退 HKCU\Run）
//   macOS:   ~/Library/LaunchAgents/com.jlu.drcomjlu.plist（RunAtLoad）
//   Linux:   ~/.config/autostart/drcom-jlu.desktop（XDG Autostart）
// ------------------------------------------------------------------
void Drcom::setAutoStart(bool on)
{
    if (!Platform::setAutoStart(on))
        showTrayMessage(QStringLiteral("开机自启"),
                        on ? QStringLiteral("设置开机自启失败，请检查系统权限。")
                           : QStringLiteral("关闭开机自启失败。"),
                        QSystemTrayIcon::Warning);
}
// ------------------------------------------------------------------
// 界面主题：按配置/系统主题加载浅色或深色样式表
//   conf/theme: 0=跟随系统  1=浅色  2=深色
// ------------------------------------------------------------------
void Drcom::applyTheme()
{
    const int theme = m_settings.value(QStringLiteral("conf/theme"), 0).toInt();
    const bool dark = (theme == 2) || (theme == 0 && Platform::isSystemDarkMode());
    QFile f(dark ? QStringLiteral(":/Drcom/style_dark.qss")
                 : QStringLiteral(":/Drcom/style.qss"));
    if (f.open(QIODevice::ReadOnly | QIODevice::Text))
        qApp->setStyleSheet(QString::fromUtf8(f.readAll()));
}
// ------------------------------------------------------------------
// 应用图标（运行时绘制，蓝色圆角方块 + “吉”字）
// ------------------------------------------------------------------
QIcon Drcom::makeAppIcon()
{
    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient grad(0, 0, 0, 64);
    grad.setColorAt(0.0, QColor(QStringLiteral("#3d7bd6")));
    grad.setColorAt(1.0, QColor(QStringLiteral("#1e4e8c")));

    QPainterPath path;
    path.addRoundedRect(QRectF(2, 2, 60, 60), 14, 14);
    p.fillPath(path, grad);

    QFont font;
    font.setFamilies(Platform::iconFontFamilies());
    font.setPixelSize(40);
    font.setBold(true);
    p.setFont(font);
    p.setPen(Qt::white);
    p.drawText(pm.rect().adjusted(0, -3, 0, -3), Qt::AlignCenter,
               QStringLiteral("吉"));
    p.end();

    return QIcon(pm);
}
