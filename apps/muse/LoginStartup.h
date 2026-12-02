#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QSettings>

class LoginStartup {
public:
    explicit LoginStartup(const QString& key)
        : startupEntries(key, QSettings::NativeFormat),
          command('"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --login-start")
    {}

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
        return supported() && startupEntries.value(name).toString().compare(command, Qt::CaseInsensitive) == 0;
    }
    QString setEnabled(bool enable)
    {
        if (!supported()) return QStringLiteral("当前系统不支持 Windows 登录启动");
        if (enable == enabled()) return {};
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
    QSettings startupEntries;
    const QString command;
};
