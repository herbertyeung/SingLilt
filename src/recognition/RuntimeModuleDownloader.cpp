// SPDX-License-Identifier: MIT
#include "RuntimeModuleDownloader.h"
#include "platform/RuntimePaths.h"
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QtCore/private/qzipreader_p.h>

namespace singlilt
{
namespace
{
QJsonObject readObject(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536)
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

struct Module
{
    GpuProbe gpu;
    QString backend;
    QJsonObject entry;

    QString id() const
    {
        return entry["id"].toString();
    }
    QString target() const
    {
        return entry["targetSubdir"].toString();
    }
    qint64 size() const
    {
        return entry["size"].toInteger();
    }
    QJsonObject marker() const
    {
        return {{"sha256", entry["sha256"]}, {"version", entry["version"]}};
    }
};

Module selectModule()
{
    // The external manifest cannot introduce new downloads or replace the pinned hashes.
    QFile manifest(runtimeResourceDirectory() + "/runtime-modules.json");
    QFile embedded(":/runtime-modules.json");
    QJsonArray entries;
    if (manifest.open(QIODevice::ReadOnly) && manifest.size() <= 65536 && embedded.open(QIODevice::ReadOnly))
    {
        entries = QJsonDocument::fromJson(manifest.readAll()).array();
        if (entries != QJsonDocument::fromJson(embedded.readAll()).array())
            entries = {};
    }
    auto find = [&](const QString &backend)
    {
        for (const auto &value : entries)
        {
            const auto item = value.toObject();
            if (item["backend"] == backend && item["archiveType"] == "zip" &&
                QUrl(item["url"].toString()).scheme() == "https")
                return item;
        }
        return QJsonObject{};
    };
    Module module;
    const auto cuda = find("Cuda");
    module.gpu = probeGpuBackend(!cuda.isEmpty());
    if (module.gpu.backend == GpuBackend::Cuda)
    {
        module.backend = "CUDA";
        module.entry = cuda;
    }
    else if (module.gpu.backend == GpuBackend::Vulkan)
    {
        module.backend = "Vulkan";
        module.entry = find("Vulkan");
    }
    return module;
}

const Module &selectedModule()
{
    static const auto module = selectModule();
    return module;
}

bool matches(QFile &file, const QByteArray &expected, const std::atomic_bool &cancelled)
{
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd())
    {
        const auto block = file.read(1024 * 1024);
        if (block.isEmpty() || cancelled)
            return false;
        hash.addData(block);
    }
    return file.error() == QFileDevice::NoError && hash.result().toHex() == expected;
}

bool filesPresent(const Module &module, const QString &root, bool verify)
{
    if (module.entry.isEmpty() || root.isEmpty() ||
        readObject(root + "/" + module.id() + ".installed") != module.marker())
        return false;
    const QDir directory(root + "/" + module.target());
    const auto files = module.entry["files"].toObject();
    if (QFileInfo(root + "/tools").isSymLink() || QFileInfo(directory.path()).isSymLink() ||
        directory.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot).size() !=
            files.size())
        return false;
    for (auto it = files.begin(); it != files.end(); ++it)
    {
        QFile file(directory.filePath(it.key()));
        const QFileInfo info(file);
        if (!info.isFile() || info.isSymLink() || !info.size() ||
            (verify && !matches(file, it.value().toString().toLatin1(), false)))
            return false;
    }
    return true;
}

bool fetch(const Module &module, const QString &archive, const std::atomic_bool &cancelled,
           const std::function<void(int)> &progress)
{
    QFile partial(archive + ".part");
    QFile::remove(partial.fileName());
    if (!partial.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    auto cleanup = qScopeGuard([&] { partial.remove(); });
    QNetworkAccessManager manager;
    QNetworkRequest request(QUrl(module.entry["url"].toString()));
    request.setTransferTimeout(60000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    auto *reply = manager.get(request);
    reply->setReadBufferSize(1024 * 1024);
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout,
                     [&]
                     {
                         if (cancelled)
                             reply->abort();
                     });
    QObject::connect(reply, &QNetworkReply::readyRead,
                     [&]
                     {
                         const auto bytes = reply->readAll();
                         if (partial.pos() + bytes.size() > module.size() || partial.write(bytes) != bytes.size())
                             reply->abort();
                         else if (progress)
                             progress(int(partial.pos() * 85 / module.size()));
                     });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    poll.start(100);
    if (!reply->isFinished())
        loop.exec();
    if (cancelled || reply->error() != QNetworkReply::NoError || !partial.flush() ||
        partial.size() != module.size())
        return false;
    partial.close();
    if (!matches(partial, module.entry["sha256"].toString().toLatin1(), cancelled))
        return false;
    partial.close();
    if (!partial.rename(archive))
        return false;
    cleanup.dismiss();
    return true;
}

bool install(const Module &module, const QString &root, const std::atomic_bool &cancelled,
             const std::function<void(int)> &progress)
{
    QLockFile lock(root + "/install.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock() || cancelled)
        return false;
    QFile archive(root + "/" + module.id() + ".zip");
    if (QFileInfo(archive).isSymLink())
        return false;
    const bool offline = archive.exists();
    if (offline)
    {
        if (archive.size() != module.size() ||
            !matches(archive, module.entry["sha256"].toString().toLatin1(), cancelled))
        {
            if (!cancelled)
                archive.remove();
            return false;
        }
        archive.close();
    }
    else if (!fetch(module, archive.fileName(), cancelled, progress))
        return false;

    // Keep a manually supplied ZIP available for an offline retry after cancellation.
    const auto cleanup = qScopeGuard([&] {
        if (!offline)
            archive.remove();
    });
    QTemporaryDir staging(root + "/staging-XXXXXX");
    if (!staging.isValid() || cancelled)
        return false;
    QZipReader zip(archive.fileName());
    auto remaining = module.entry["files"].toObject();
    const int count = remaining.size();
    for (const auto &item : zip.fileInfoList())
    {
        const QString path = item.filePath;
        if (cancelled || !item.isFile || item.isSymLink || !path.startsWith("Release/") || path.contains("..") ||
            path.contains(':') || path.contains('\\') || path.count('/') != 1)
            return false;
        const auto name = path.mid(8);
        // Only write fixed manifest basenames, never paths supplied by the archive.
        if (!remaining.contains(name))
            continue;
        const auto data = zip.fileData(path);
        if (cancelled || data.size() != item.size ||
            QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() !=
                remaining.take(name).toString().toLatin1())
            return false;
        QFile file(staging.filePath(name));
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(data) != data.size() ||
            !file.flush())
            return false;
        if (progress)
            progress(85 + 14 * (count - remaining.size()) / count);
    }
    zip.close();
    if (cancelled || !remaining.isEmpty() || zip.status() != QZipReader::NoError)
        return false;

    const QString target = root + "/" + module.target();
    const QString marker = root + "/" + module.id() + ".installed";
    QTemporaryDir backup(root + "/previous-XXXXXX");
    QDir dir;
    if (QFileInfo(marker).isSymLink() || !backup.isValid() || !dir.mkpath(QFileInfo(target).absolutePath()) ||
        QFileInfo(root + "/tools").isSymLink() || QFileInfo(target).isSymLink())
        return false;
    QSaveFile receipt(marker);
    const auto data = QJsonDocument(module.marker()).toJson();
    if (!receipt.open(QIODevice::WriteOnly) || receipt.write(data) != data.size() || cancelled)
        return false;
    const auto previous = backup.filePath("runtime");
    if (dir.exists(target) && !dir.rename(target, previous))
        return false;
    const bool moved = dir.rename(staging.path(), target);
    if (!moved || !receipt.commit())
    {
        if (moved)
            dir.rename(target, staging.path());
        if (dir.exists(previous) && !dir.rename(previous, target))
            backup.setAutoRemove(false);
        return false;
    }
    if (offline)
        archive.remove();
    return true;
}
} // namespace

RuntimeModuleStatus runtimeModuleStatus()
{
    const auto &module = selectedModule();
    QSettings settings;
    settings.beginGroup("runtimeModules");
    settings.setValue("adapters", module.gpu.adapters);
    settings.setValue("backend", module.backend);
    const bool ready = !module.entry.isEmpty() && filesPresent(module, runtimeModuleDirectory(), false);
    settings.setValue("installed", ready);
    return {module.gpu.adapters, module.backend, module.size(), ready, settings.value("failed").toBool()};
}

QString verifiedWhisperGpuPath()
{
    const auto &module = selectedModule();
    const auto root = runtimeModuleDirectory();
    if (module.entry.isEmpty() || root.isEmpty() || !QFileInfo::exists(root + "/" + module.id() + ".installed"))
        return {};
    QLockFile lock(root + "/install.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock())
        return {};
    if (!filesPresent(module, root, true))
    {
        if (QFile::remove(root + "/" + module.id() + ".installed"))
        {
            QSettings settings;
            settings.setValue("runtimeModules/installed", false);
            settings.setValue("runtimeModules/failed", true);
        }
        return {};
    }
    const QString relative = module.target() + "/whisper-cli.exe";
    const auto path = resolveToolPath(relative);
    return path == root + "/" + relative ? path : QString{};
}

bool downloadRuntimeModule(const std::atomic_bool &cancelled, const std::function<void(int)> &progress)
{
    const auto &module = selectedModule();
    const auto root = runtimeModuleDirectory();
    const bool ok = !module.entry.isEmpty() && !root.isEmpty() && install(module, root, cancelled, progress);
    QSettings().setValue("runtimeModules/failed", !ok && !cancelled);
    runtimeModuleStatus();
    return ok;
}
} // namespace singlilt
