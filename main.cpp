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
        const QString token = SecretStore::encrypt(secret);
        const QString back = SecretStore::decrypt(token);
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
                    SecretStore::decrypt(prefix + QString::fromLatin1(blob.toBase64())).isEmpty();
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
        SecretStore::forget();
        return (encrypted && roundtrip && tamperRejected) ? 0 : 1;
    }

    Drcom window;
    window.show();
    return app.exec();
}