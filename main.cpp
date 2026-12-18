#include "Drcom.h"
#include "Platform.h"
#include "SecretStore.h"
#include <QtWidgets/QApplication>
#include <QFont>
#include <QFile>
#include <QDir>

int main(int argc, char *argv[])
{
    // 高分屏支持
    QApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("JLU"));
    QApplication::setApplicationName(QStringLiteral("DrcomJLU"));
    QApplication::setApplicationDisplayName(QStringLiteral("吉林大学校园网认证客户端"));

    // 界面字体（按平台选择中文字体族，Qt 自动回退）
    QFont font;
    font.setFamilies(Platform::uiFontFamilies());
    font.setPointSize(10);
    app.setFont(font);

    // 加载样式表
    QFile qss(QStringLiteral(":/Drcom/style.qss"));
    if (qss.open(QIODevice::ReadOnly | QIODevice::Text))
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));

    // 隐藏自检入口：Drcom.exe --self-test
    // 校验密码加密/解密往返、防篡改，结果写入自检文件（默认临时目录）
    if (app.arguments().contains(QStringLiteral("--self-test"))) {
        const QString secret = QStringLiteral("JluTest#2026");
#ifdef Q_OS_WIN
        // Windows DPAPI 无状态，不会改动已有密文
        const QString token = SecretStore::encrypt(secret);
        auto dec = [](const QString &t) { return SecretStore::decrypt(t); };
#else
        // 非 Windows 平台 encrypt() 会写入系统钥匙串（service/account 与真实密码相同会将其覆盖），
        // 自检改用只依赖本地密钥文件的 enc1 路径，不触碰用户真实凭据
        const QString token = SecretStore::encryptLocal(secret);
        auto dec = [](const QString &t) { return SecretStore::decryptLocal(t); };
#endif
        const QString back = dec(token);
        const bool encrypted = SecretStore::isToken(token) && token != secret;
        const bool roundtrip = !token.isEmpty() && back == secret;

        // 篡改测试：翻转密文中一位应导致解密失败
        bool tamperRejected = true;
        const int colon = token.indexOf(QLatin1Char(':'));
        const QString prefix = token.left(colon + 1);
        if (prefix == QStringLiteral("dpapi:") || prefix == QStringLiteral("enc1:")) {
            QByteArray blob = QByteArray::fromBase64(token.mid(colon + 1).toLatin1());
            if (!blob.isEmpty()) {
                blob[blob.size() / 2] = static_cast<char>(blob.at(blob.size() / 2) ^ 0x01);
                tamperRejected =
                    dec(prefix + QString::fromLatin1(blob.toBase64())).isEmpty();
            }
        }

        const QString out = QStringLiteral(
            "encrypted=%1\nroundtrip=%2\ntamperRejected=%3\ntokenPrefix=%4\n"
            "darkMode=%5\nautoStart=%6\n")
            .arg(encrypted ? 1 : 0)
            .arg(roundtrip ? 1 : 0)
            .arg(tamperRejected ? 1 : 0)
            .arg(token.left(colon))
            .arg(Platform::isSystemDarkMode() ? 1 : 0)
            .arg(Platform::isAutoStartEnabled() ? 1 : 0);
        const QString outPath = qEnvironmentVariable(
            "DRCOM_SELFTEST_OUT",
            QDir::tempPath() + QStringLiteral("/drcom_selftest.txt"));
        QFile f(outPath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(out.toUtf8());
        return (encrypted && roundtrip && tamperRejected) ? 0 : 1;
    }

    Drcom window;
    window.show();
    return app.exec();
}