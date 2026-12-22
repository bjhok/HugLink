#include "credentials.h"
#include "core/logging.h"
#include "core/agent/provider.h"
#include <qt_windows.h>
#include <wincred.h>
#include <array>

namespace hug {
namespace {
std::wstring credentialName(const QUrl &endpoint) {
    return ("HugLink:" + endpoint.toString(QUrl::FullyEncoded)).toStdWString();
}
}

QByteArray credential(const QUrl &endpoint) {
    const auto name = credentialName(endpoint);
    PCREDENTIALW entry{};
    if (!CredReadW(name.c_str(), CRED_TYPE_GENERIC, 0, &entry)) return {};
    auto key = QString::fromWCharArray(reinterpret_cast<wchar_t *>(entry->CredentialBlob),
                                      entry->CredentialBlobSize / sizeof(wchar_t)).toUtf8();
    SecureZeroMemory(entry->CredentialBlob, entry->CredentialBlobSize);
    CredFree(entry);
    return key;
}

QString configureCredential(const QUrl &endpoint) {
    auto name = credentialName(endpoint);
    const auto host=endpoint.host().toStdWString();
    CREDUI_INFOW prompt{sizeof(CREDUI_INFOW)};
    prompt.hwndParent = GetActiveWindow();
    prompt.pszCaptionText = L"HugLink · API Key";
    prompt.pszMessageText = L"保留默认用户名，在密码栏粘贴 API Key。确认后保存到本机 Windows 凭据管理器。";
    wchar_t user[CREDUI_MAX_USERNAME_LENGTH + 1] = L"HugLink";
    wchar_t secret[CREDUI_MAX_PASSWORD_LENGTH + 1]{};
    BOOL save = FALSE;
    const auto result = CredUIPromptForCredentialsW(&prompt, host.c_str(), nullptr, 0,
        user, std::size(user), secret, std::size(secret), &save,
        CREDUI_FLAGS_GENERIC_CREDENTIALS | CREDUI_FLAGS_ALWAYS_SHOW_UI | CREDUI_FLAGS_DO_NOT_PERSIST);
    QString status = QStringLiteral("已取消，未更改密钥");
    if (result == NO_ERROR) {
        const size_t length = wcslen(secret);
        if (!length || wcsspn(secret, L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~+/=") != length) {
            status = QStringLiteral("密钥为空或包含无效字符，请仅粘贴 API Key");
        } else {
            CREDENTIALW entry{};
            entry.Type = CRED_TYPE_GENERIC;
            entry.TargetName = name.data();
            entry.UserName = user;
            entry.CredentialBlob = reinterpret_cast<LPBYTE>(secret);
            entry.CredentialBlobSize = DWORD(length * sizeof(wchar_t));
            entry.Persist = CRED_PERSIST_LOCAL_MACHINE;
            status = CredWriteW(&entry, 0) ? QStringLiteral("已保存至 Windows 凭据管理器")
                                          : QStringLiteral("无法写入 Windows 凭据管理器");
        }
    } else if (result != ERROR_CANCELLED) {
        status = QStringLiteral("无法打开 Windows 凭据窗口（%1）").arg(result);
    }
    if (result == NO_ERROR && status.startsWith(QStringLiteral("已保存")))
        log("hug.prefs")->info(QStringLiteral("API Key 已写入 Windows 凭据管理器: 主机 %1").arg(host.empty() ? QStringLiteral("(本地)") : QString::fromStdWString(host)));
    else
        log("hug.prefs")->warn(QStringLiteral("API Key 未保存: %1").arg(status));
    SecureZeroMemory(secret, sizeof(secret));
    return status;
}
}
