// SPDX-License-Identifier: MIT
#include "RuntimePaths.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
namespace singlilt
{
QString runtimeResourceDirectory(const QString &directory)
{
    QString path = QDir::cleanPath(directory);
    if (path.endsWith("/Contents/MacOS"))
    {
        path.chop(5);
        return path + "Resources";
    }
    return path;
}
QString runtimeResourceDirectory()
{
    return runtimeResourceDirectory(QCoreApplication::applicationDirPath());
}
QString runtimeModuleDirectory()
{
#ifdef Q_OS_WIN
    // AppDataLocation roams on Windows. Keep large downloads local and avoid SingLilt/SingLilt.
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (root.endsWith("/SingLilt/SingLilt", Qt::CaseInsensitive))
        root.chop(9);
#else
    const QString root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#endif
    const QString path = root + "/runtime-modules";
    if (root.isEmpty() || !QDir().mkpath(path) || !QFileInfo(path).isWritable())
        return {};
    return path;
}

QString resolveToolPath(const QString &relativePath)
{
    const QString root = runtimeModuleDirectory();
    const QString candidate = QDir(root).absoluteFilePath(relativePath);
    if (!root.isEmpty() && QFileInfo(candidate).isFile())
        return candidate;
    return QDir(runtimeResourceDirectory()).absoluteFilePath(relativePath);
}

QString resolveCpuExecutable(const QString &relativePath)
{
    const QString candidate = resolveToolPath(relativePath);
    const QString bundled = QDir(runtimeResourceDirectory()).absoluteFilePath(relativePath);
    if (candidate == bundled)
        return bundled;

    const QDir local = QFileInfo(candidate).dir();
    const QDir installed = QFileInfo(bundled).dir();
    // Also check adjacent libraries, since the OS may load them before installed ones.
    const auto files = local.entryInfoList(QDir::Files | QDir::Hidden | QDir::System);
    if (files.isEmpty())
        return bundled;
    for (const auto &info : files)
    {
        QFile copy(info.absoluteFilePath());
        QFile original(installed.filePath(info.fileName()));
        QCryptographicHash localHash(QCryptographicHash::Sha256);
        QCryptographicHash installedHash(QCryptographicHash::Sha256);
        if (info.isSymLink() || !copy.open(QIODevice::ReadOnly) || !original.open(QIODevice::ReadOnly) ||
            copy.size() != original.size() || !localHash.addData(&copy) || !installedHash.addData(&original) ||
            localHash.result() != installedHash.result())
            return bundled;
    }
    return candidate;
}

QString helperExecutableName(const QString &name)
{
#ifdef Q_OS_WIN
    return name + ".exe";
#else
    return name;
#endif
}
} // namespace singlilt
