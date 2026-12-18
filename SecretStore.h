#pragma once

#include <QString>

// ============================================================================
// 密码加密存储（按平台使用系统凭据保护）
//   Windows : DPAPI —— 绑定当前 Windows 用户，token 前缀 "dpapi:"
//   macOS   : 登录钥匙串（/usr/bin/security），token 为 "kc:"（内容在钥匙串中）
//   Linux   : libsecret secret-tool（GNOME Keyring / KWallet），token "sc:"
//   回退    : 本机随机密钥文件(0600) + 机器标识派生密钥的 HMAC-SHA256
//             计数器模式认证加密（encrypt-then-MAC），token "enc1:"
// ============================================================================
namespace SecretStore {

// 是否为加密 token（否则视为旧版明文，需迁移）
bool isToken(const QString &value);

// 加密明文密码；成功返回可存入配置文件的 token，失败返回空字符串
QString encrypt(const QString &plainText);

// 解密 token；失败（密钥不匹配 / 数据篡改 / 跨机器）返回空字符串
QString decrypt(const QString &token);

// 仅用本机密钥文件（enc1:）加解密、不触碰系统钥匙串；供 --self-test 等场景使用
QString encryptLocal(const QString &plainText);
QString decryptLocal(const QString &token);

// 清除系统钥匙串 / secret-tool 中保存的条目（关闭“记住密码”时调用）
void forget();

} // namespace SecretStore