#include "SecretStore.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageAuthenticationCode>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QSysInfo>
#include <QtGlobal>

#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <wincrypt.h>
#pragma comment(lib, "crypt32.lib")
#endif

namespace {

// ============================================================================
// Windows：DPAPI（绑定当前用户 + 附加熵）
// ============================================================================
#ifdef Q_OS_WIN
const char kDpapiEntropy[] = "JLU.DrcomJLU.password.v1";

QByteArray dpapiProtect(const QByteArray &data)
{
    DATA_BLOB in;
    in.cbData = static_cast<DWORD>(data.size());
    in.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(data.constData()));
    DATA_BLOB entropy;
    entropy.cbData = static_cast<DWORD>(sizeof(kDpapiEntropy) - 1);
    entropy.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(kDpapiEntropy));
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"DrcomJLU password", &entropy, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    QByteArray res(reinterpret_cast<const char *>(out.pbData),
                   static_cast<int>(out.cbData));
    LocalFree(out.pbData);
    return res;
}

QByteArray dpapiUnprotect(const QByteArray &data)
{
    DATA_BLOB in;
    in.cbData = static_cast<DWORD>(data.size());
    in.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(data.constData()));
    DATA_BLOB entropy;
    entropy.cbData = static_cast<DWORD>(sizeof(kDpapiEntropy) - 1);
    entropy.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(kDpapiEntropy));
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, &entropy, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    QByteArray res(reinterpret_cast<const char *>(out.pbData),
                   static_cast<int>(out.cbData));
    LocalFree(out.pbData);
    return res;
}
#endif

// ============================================================================
// macOS：登录钥匙串（security 命令行）
// ============================================================================
#ifdef Q_OS_MACOS
const QString kKeychainService = QStringLiteral("com.jlu.drcomjlu.password");
const QString kKeychainAccount = QStringLiteral("drcomjlu");

bool macKeychainStore(const QString &plain)
{
    QProcess p;
    p.start(QStringLiteral("/usr/bin/security"),
            {QStringLiteral("add-generic-password"),
             QStringLiteral("-U"),
             QStringLiteral("-a"), kKeychainAccount,
             QStringLiteral("-s"), kKeychainService,
             QStringLiteral("-w"), plain});
    if (!p.waitForFinished(8000))
        return false;
    p.readAllStandardOutput();
    p.readAllStandardError();
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

QString macKeychainLoad()
{
    QProcess p;
    p.start(QStringLiteral("/usr/bin/security"),
            {QStringLiteral("find-generic-password"),
             QStringLiteral("-a"), kKeychainAccount,
             QStringLiteral("-s"), kKeychainService,
             QStringLiteral("-w")});
    if (!p.waitForFinished(8000))
        return {};
    const QByteArray out = p.readAllStandardOutput();
    p.readAllStandardError();
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        return {};
    QByteArray s = out;
    while (s.endsWith('\n') || s.endsWith('\r'))
        s.chop(1);
    return QString::fromUtf8(s);
}

void macKeychainClear()
{
    QProcess p;
    p.start(QStringLiteral("/usr/bin/security"),
            {QStringLiteral("delete-generic-password"),
             QStringLiteral("-a"), kKeychainAccount,
             QStringLiteral("-s"), kKeychainService});
    p.waitForFinished(5000);
    p.readAllStandardOutput();
    p.readAllStandardError();
}
#endif

// ============================================================================
// Linux：libsecret secret-tool
// ============================================================================
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
const QString kSecretAttrService = QStringLiteral("drcomjlu");
const QString kSecretAttrAccount = QStringLiteral("default");

bool secretToolStore(const QString &plain)
{
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("secret-tool"));
    if (tool.isEmpty())
        return false;
    QProcess p;
    p.start(tool, {QStringLiteral("store"),
                   QStringLiteral("--label=DrcomJLU password"),
                   QStringLiteral("service"), kSecretAttrService,
                   QStringLiteral("account"), kSecretAttrAccount});
    if (!p.waitForStarted(2000))
        return false;
    p.write(plain.toUtf8());
    p.closeWriteChannel();
    if (!p.waitForFinished(5000)) {
        p.kill();
        p.waitForFinished(1000);
        return false;
    }
    p.readAllStandardOutput();
    p.readAllStandardError();
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

QString secretToolLookup()
{
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("secret-tool"));
    if (tool.isEmpty())
        return {};
    QProcess p;
    p.start(tool, {QStringLiteral("lookup"),
                   QStringLiteral("service"), kSecretAttrService,
                   QStringLiteral("account"), kSecretAttrAccount});
    if (!p.waitForFinished(5000))
        return {};
    const QByteArray out = p.readAllStandardOutput();
    p.readAllStandardError();
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        return {};
    QByteArray s = out;
    while (s.endsWith('\n') || s.endsWith('\r'))
        s.chop(1);
    return QString::fromUtf8(s);
}

void secretToolClear()
{
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("secret-tool"));
    if (tool.isEmpty())
        return;
    QProcess p;
    p.start(tool, {QStringLiteral("clear"),
                   QStringLiteral("service"), kSecretAttrService,
                   QStringLiteral("account"), kSecretAttrAccount});
    p.waitForFinished(4000);
    p.readAllStandardOutput();
    p.readAllStandardError();
}
#endif

// ============================================================================
// 通用回退：本机密钥文件（0600）+ HMAC-SHA256 计数器模式认证加密
// ============================================================================
QString keyFilePath()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (dir.isEmpty())
        dir = QDir::homePath() + QStringLiteral("/.config/JLU/DrcomJLU");
    return dir + QStringLiteral("/drcom.key");
}

QByteArray loadKeyFile(bool create)
{
    const QString path = keyFilePath();
    QFile f(path);
    if (f.exists() && f.open(QIODevice::ReadOnly)) {
        const QByteArray k = f.readAll();
        f.close();
        if (k.size() >= 32)
            return k.left(32);
    }
    if (!create)
        return {};
    QDir().mkpath(QFileInfo(path).absolutePath());
    QByteArray k(32, Qt::Uninitialized);
    QRandomGenerator *rng = QRandomGenerator::system();
    for (int i = 0; i < k.size(); ++i)
        k[i] = static_cast<char>(rng->generate() & 0xFF);
    QFile wf(path);
    if (!wf.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return {};
    // 先收紧权限（仅当前用户可读写）再写入密钥，避免短暂的宽松权限窗口
    wf.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    wf.write(k);
    wf.close();
    return k;
}

QByteArray deriveMachineKey(bool create)
{
    const QByteArray fileKey = loadKeyFile(create);
    if (fileKey.isEmpty())
        return {};
    QByteArray material = fileKey;
    material += '\x1f';
    material += QSysInfo::machineUniqueId();
    material += '\x1f';
    const QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    material += user.toUtf8();
    return QCryptographicHash::hash(material, QCryptographicHash::Sha256);
}

QByteArray xorKeystream(const QByteArray &key, const QByteArray &nonce,
                        const QByteArray &data)
{
    QByteArray out(data.size(), Qt::Uninitialized);
    for (int off = 0; off < data.size(); off += 32) {
        const quint32 idx = static_cast<quint32>(off / 32);
        QByteArray counter(4, Qt::Uninitialized);
        counter[0] = static_cast<char>((idx >> 24) & 0xFF);
        counter[1] = static_cast<char>((idx >> 16) & 0xFF);
        counter[2] = static_cast<char>((idx >> 8) & 0xFF);
        counter[3] = static_cast<char>(idx & 0xFF);
        const QByteArray block = QMessageAuthenticationCode::hash(
            nonce + counter, key, QCryptographicHash::Sha256);
        const int n = qMin(32, static_cast<int>(data.size()) - off);
        for (int i = 0; i < n; ++i)
            out[off + i] = static_cast<char>(data.at(off + i) ^ block.at(i));
    }
    return out;
}

bool constantTimeEq(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (int i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

QString enc1Encrypt(const QString &plainText)
{
    const QByteArray key = deriveMachineKey(true);
    if (key.isEmpty())
        return {};
    const QByteArray pt = plainText.toUtf8();
    QByteArray nonce(16, Qt::Uninitialized);
    QRandomGenerator *rng = QRandomGenerator::system();
    for (int i = 0; i < nonce.size(); ++i)
        nonce[i] = static_cast<char>(rng->generate() & 0xFF);
    const QByteArray ct = xorKeystream(key, nonce, pt);
    const QByteArray tag = QMessageAuthenticationCode::hash(
        QByteArrayLiteral("tag") + nonce + ct, key, QCryptographicHash::Sha256);
    return QStringLiteral("enc1:")
           + QString::fromLatin1((nonce + ct + tag).toBase64());
}

QString enc1Decrypt(const QString &payload)
{
    const QByteArray blob = QByteArray::fromBase64(payload.toLatin1());
    if (blob.size() < 16 + 32)
        return {};
    const QByteArray nonce = blob.left(16);
    const QByteArray ct = blob.mid(16, blob.size() - 16 - 32);
    const QByteArray tag = blob.right(32);
    const QByteArray key = deriveMachineKey(false);
    if (key.isEmpty())
        return {};
    const QByteArray calc = QMessageAuthenticationCode::hash(
        QByteArrayLiteral("tag") + nonce + ct, key, QCryptographicHash::Sha256);
    if (!constantTimeEq(tag, calc))
        return {};
    return QString::fromUtf8(xorKeystream(key, nonce, ct));
}

} // namespace

namespace SecretStore {

bool isToken(const QString &value)
{
    return value.startsWith(QStringLiteral("dpapi:"))
        || value.startsWith(QStringLiteral("kc:"))
        || value.startsWith(QStringLiteral("sc:"))
        || value.startsWith(QStringLiteral("enc1:"));
}

QString encrypt(const QString &plainText)
{
    if (plainText.isEmpty())
        return {};
#ifdef Q_OS_WIN
    const QByteArray blob = dpapiProtect(plainText.toUtf8());
    if (blob.isEmpty())
        return {};
    return QStringLiteral("dpapi:") + QString::fromLatin1(blob.toBase64());
#elif defined(Q_OS_MACOS)
    if (macKeychainStore(plainText))
        return QStringLiteral("kc:");
    return enc1Encrypt(plainText);
#elif defined(Q_OS_UNIX)
    if (secretToolStore(plainText))
        return QStringLiteral("sc:");
    return enc1Encrypt(plainText);
#else
    return enc1Encrypt(plainText);
#endif
}

QString decrypt(const QString &token)
{
    if (token.isEmpty())
        return {};
    if (token.startsWith(QStringLiteral("dpapi:"))) {
#ifdef Q_OS_WIN
        const QByteArray blob = QByteArray::fromBase64(token.mid(6).toLatin1());
        if (blob.isEmpty())
            return {};
        return QString::fromUtf8(dpapiUnprotect(blob));
#else
        return {};
#endif
    }
    if (token.startsWith(QStringLiteral("kc:"))) {
#ifdef Q_OS_MACOS
        return macKeychainLoad();
#else
        return {};
#endif
    }
    if (token.startsWith(QStringLiteral("sc:"))) {
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        return secretToolLookup();
#else
        return {};
#endif
    }
    if (token.startsWith(QStringLiteral("enc1:")))
        return enc1Decrypt(token.mid(5));
    return {};
}

// 仅使用本机密钥文件（enc1:）加解密，不读写系统钥匙串 —— 供 --self-test 使用，
// 避免自检覆盖或清除用户真实保存的密码条目
QString encryptLocal(const QString &plainText)
{
    if (plainText.isEmpty())
        return {};
    return enc1Encrypt(plainText);
}

QString decryptLocal(const QString &token)
{
    if (!token.startsWith(QStringLiteral("enc1:")))
        return {};
    return enc1Decrypt(token.mid(5));
}

void forget()
{
#ifdef Q_OS_MACOS
    macKeychainClear();
#elif defined(Q_OS_UNIX) && !defined(Q_OS_WIN)
    secretToolClear();
#endif
}

} // namespace SecretStore