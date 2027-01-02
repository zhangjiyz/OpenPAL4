package org.pal4.port;

import android.content.pm.PackageInstaller;

/** Installer messages are vendor-specific and may contain paths or internal error codes. */
final class InstallFailure {
    static final String PERMISSION = "未获安装权限。请在系统设置中找到「安装未知应用」，选择「开源仙剑4」，开启「允许来自此来源的应用」，然后返回启动器。";
    static final String MANUAL = "仍无法更新？请从官方发布页下载新版安装包，直接覆盖安装。不要卸载旧版，以免丢失存档。";

    private InstallFailure() {}

    static String reason(int status, String detail) {
        switch (status) {
            case PackageInstaller.STATUS_FAILURE_BLOCKED:
                return "系统限制了本次安装。请查看系统安全提示；如果设备由单位管理，请联系管理员。";
            case PackageInstaller.STATUS_FAILURE_STORAGE:
                return "安装时无法写入存储空间。请检查可用空间，清理后重试。";
            case PackageInstaller.STATUS_FAILURE_CONFLICT:
                return "更新包与已安装的应用冲突。请确认新旧版本来自同一官方渠道。";
            case PackageInstaller.STATUS_FAILURE_INCOMPATIBLE:
                return "此版本与设备不兼容。请核对系统版本和设备要求。";
            case PackageInstaller.STATUS_FAILURE_INVALID:
                return "系统无法验证安装包。请重新下载官方版本。";
            default:
                // Some installers only send the legacy reason with a generic failure.
                if (status == PackageInstaller.STATUS_FAILURE_ABORTED ||
                        (detail != null && (detail.contains("INSTALL_FAILED_ABORTED") ||
                                            detail.contains("User rejected permissions"))))
                    return "未完成安装确认。请重新下载更新，等系统弹出安装窗口后，点「安装」或「更新」。";
                return "系统未能安装更新。请查看系统安装提示后重试。";
        }
    }
}
