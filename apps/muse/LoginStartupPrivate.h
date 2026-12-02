#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QSettings>

class LoginStartup {
public:
    LoginStartup(const QString& softwareRoot, const QString& profile)
        : runKey(softwareRoot + "\\Microsoft\\Windows\\CurrentVersion\\Run"),
          approvalKey(softwareRoot + "\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run"),
          command('"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --login-start")
    {
        if (!profile.isEmpty()) command += " --data-dir \"" + QDir::fromNativeSeparators(profile) + '"';
    }

    static bool supported()
    {
#ifdef Q_OS_WIN
        return true;
#else
        return false;
#endif
    }
    bool enabled() const
    {
        return supported() && QSettings(runKey, QSettings::NativeFormat).value(name).toString().compare(command, Qt::CaseInsensitive) == 0;
    }
    bool disabledByWindows() const
    {
        if (!enabled()) return false;
        const auto approval = QSettings(approvalKey, QSettings::NativeFormat).value(name).toByteArray();
        return approval.size() >= 12 && (approval.front() == 3 || approval.front() == 7);
    }
    QString setEnabled(bool enable)
    {
        if (!supported()) return QStringLiteral("当前系统不支持 Windows 登录启动");
        if (enable == enabled()) return {};
        QSettings startupEntries(runKey, QSettings::NativeFormat);
        if (enable) {
            if (command.size() > 260) return QStringLiteral("安装路径过长，无法登记 Windows 登录启动项");
            startupEntries.setValue(name, command);
        } else {
            startupEntries.remove(name);
        }
        startupEntries.sync();
        if (startupEntries.status() != QSettings::NoError || enabled() != enable)
            return QStringLiteral("无法更改当前用户的 Windows 登录启动项");
        return {};
    }
private:
    const QString name = QStringLiteral("Italink.muse");
    const QString runKey, approvalKey;
    QString command;
};
