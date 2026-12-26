// Project switching, saving, and file identity.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "ProjectSession.h"
#include "i18n/LanguageManager.h"
#include "settings/AppSettings.h"
#include "storage/StaffEditRecovery.h"
#include <QDir>
#include <QLockFile>
#include <QStandardPaths>
#include <QUuid>

namespace singlilt
{
namespace
{
constexpr auto NumberedDraftMarker = "numberedDraft";

std::unique_ptr<QLockFile> lockNumberedDraft(const QString &path)
{
    auto lock = std::make_unique<QLockFile>(path + ".lock");
    lock->setStaleLockTime(0); // A draft can remain active in a window for hours.
    if (!lock->tryLock(0))
        return {};
    return lock;
}

bool isNumberedDraft(const Project &project)
{
    if (project.notationStyle != NotationStyle::Numbered || project.staffPerformance ||
        project.staffImagePlayback || project.audioSource)
        return false;
    if (project.generatedNotation)
        return project.score.editorMinimumBars > 0;
    return !project.image.isNull() && (!project.score.notes.empty() || project.score.editorMinimumBars > 0);
}

QString numberedDraftDirectory()
{
    const auto overridePath = qEnvironmentVariable("SINGLILT_NUMBERED_DRAFT_DIRECTORY");
    if (QDir::isAbsolutePath(overridePath))
        return QDir::cleanPath(overridePath);
    const auto appData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return appData.isEmpty() ? QString{} : QDir(appData).filePath("numbered-drafts");
}
void applyDefaults(Project &project, const AppSettings &settings)
{
    project.score.baseVelocity = settings.velocity;
    project.score.accentBeats = settings.accentBeats;
    project.score.versePrograms = {settings.programA, settings.programB};
    project.practiceMix.melodyVolume = settings.melodyVolume;
    project.practiceMix.accompanimentVolume = settings.accompanimentVolume;
}
} // namespace

ProjectSession::ProjectSession(std::function<ProjectPracticeSettings()> practice) : practice_(std::move(practice))
{
    staffRecoverySession_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    staffRecoveryTimer_ = new QTimer(this);
    staffRecoveryTimer_->setSingleShot(true);
    connect(staffRecoveryTimer_, &QTimer::timeout, this, [this] { saveStaffEditRecoverySnapshot(); });
    numberedDraftTimer_ = new QTimer(this);
    numberedDraftTimer_->setSingleShot(true);
    connect(numberedDraftTimer_, &QTimer::timeout, this, [this] { saveNumberedDraft(); });
}
ProjectSession::~ProjectSession()
{
    // QUndoStack clears itself during destruction, after session state has started to expire.
    disconnect(&history_.stack(), &QUndoStack::indexChanged, nullptr, nullptr);
}

Project ProjectSession::newNumberedProject(Score score, const AppSettings &settings)
{
    Project project;
    project.score = std::move(score);
    applyDefaults(project, settings);
    project.generatedNotation = true;
    return project;
}

bool ProjectSession::open(const QString &path, bool hasDraft, const std::function<bool()> &confirmDiscard,
                          const InstallProject &install)
{
    auto candidate = loadProject(path);
    const bool hadChanges = dirty() || hasDraft;
    if (!confirmDiscard())
        return false;
    // Save or Save As may have just replaced the file we validated.
    if (hadChanges && !dirty() && QFileInfo(path) == QFileInfo(projectPath_))
        candidate = loadProject(path);
    install(std::move(candidate));
    setPath(path);
    return true;
}

void ProjectSession::replace(Project project, bool modified, const AppSettings &settings)
{
    numberedDraftLock_.reset();
    numberedDraftPath_.clear();
    staffRecoverySession_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    staffRecoveryPath_.clear();
    if (project.staffPerformance && project.processing.value("local").toBool() &&
        (project.processing.contains("engine") || project.processing.contains("musicSource")) &&
        !project.staffImagePlayback && !project.staffPages.empty() &&
        std::all_of(project.staffPages.begin(), project.staffPages.end(),
                    [](const auto &page) { return !page.sourceImage.isNull(); }))
    {
        project.staffImagePlayback = true;
        project.generatedNotation = false;
        for (auto &page : project.staffPages)
            page.renderedImage = page.sourceImage;
        project.image = project.staffPages.front().sourceImage;
        for (auto &note : project.score.notes)
        {
            note.hasImageAnchor = false;
            note.source = {};
        }
        for (auto &note : project.staffPerformance->notes)
        {
            note.hasImageAnchor = false;
            note.source = {};
        }
        project.processing.insert("sourceAnchorProvenance", "legacy-generated-coordinates-not-reused");
        project.warnings.append("messages.original_playback.legacy_positions");
    }
    if (modified)
        applyDefaults(project, settings);
    project_ = std::move(project);
    projectPath_.clear();
    history_.reset(modified);
}

void ProjectSession::rebuildTimeline(const Score &playbackScore)
{
    timeline_ = project_.numberedComposition  ? compositionTimeline(project_.score, *project_.numberedComposition)
                : playbackScore.notes.empty() ? Timeline{}
                                              : buildTimeline(playbackScore);
}

void ProjectSession::save(const QString &path)
{
    auto snapshot = project_;
    snapshot.practiceSettings = practice_();
    saveProject(path, snapshot);
    project_.practiceSettings = snapshot.practiceSettings;
    projectPath_ = QFileInfo(path).absoluteFilePath();
    staffRecoveryTimer_->stop();
    staffRecoveryPending_ = false;
    history_.markSaved();
    if (clearNumberedDraft())
        Q_EMIT statusChanged("ui.status.saved", {path});
}

void ProjectSession::markModified()
{
    if (loading_)
        return;
    history_.markNonUndoable();
    Q_EMIT modified();
    scheduleNumberedDraft();
}

bool ProjectSession::flushStaffRecovery()
{
    staffRecoveryTimer_->stop();
    return !staffRecoveryPending_ || saveStaffEditRecoverySnapshot();
}

void ProjectSession::scheduleNumberedDraft()
{
    if (loading_ || !isNumberedDraft(project_))
        return;
    if (!dirty())
    {
        clearNumberedDraft();
        return;
    }
    numberedDraftTimer_->start(750);
}

void ProjectSession::saveNumberedDraft()
{
    numberedDraftTimer_->stop();
    if (!dirty() || !isNumberedDraft(project_))
        return;
    writeNumberedDraft(project_);
    Q_EMIT numberedDraftFinished();
}

bool ProjectSession::writeNumberedDraft(Project snapshot)
{
    try
    {
        auto path = numberedDraftPath_;
        std::unique_ptr<QLockFile> newLock;
        if (path.isEmpty())
        {
            const auto folder = numberedDraftDirectory();
            if (folder.isEmpty() || !QDir().mkpath(folder))
                throw std::runtime_error(trText("ui.editor.draft_directory_error").toStdString());
            path = QDir(folder).filePath("numbered-draft-" + QUuid::createUuid().toString(QUuid::WithoutBraces) +
                                         ".jpp");
            newLock = lockNumberedDraft(path);
            if (!newLock)
                throw std::runtime_error(trText("ui.editor.draft_directory_error").toStdString());
        }
        const QFileInfo draft(path);
        if (draft.isSymLink() || (!projectPath_.isEmpty() && draft == QFileInfo(projectPath_)))
            throw std::runtime_error(trText("ui.editor.draft_directory_error").toStdString());
        snapshot.processing.insert(NumberedDraftMarker, true);
        snapshot.practiceSettings = practice_();
        saveProject(path, snapshot);
        numberedDraftPath_ = path;
        if (newLock)
            numberedDraftLock_ = std::move(newLock);
        return true;
    }
    catch (const std::exception &error)
    {
        Q_EMIT statusChanged("ui.editor.draft_save_error", {QString::fromUtf8(error.what())});
        return false;
    }
}

bool ProjectSession::clearNumberedDraft()
{
    numberedDraftTimer_->stop();
    if (numberedDraftPath_.isEmpty())
        return true;
    const QFileInfo draft(numberedDraftPath_);
    if (!projectPath_.isEmpty() && draft == QFileInfo(projectPath_))
    {
        numberedDraftLock_.reset();
        numberedDraftPath_.clear();
        return true;
    }
    if (draft.exists() && !QFile::remove(numberedDraftPath_))
    {
        Q_EMIT statusChanged("ui.editor.draft_cleanup_error", {numberedDraftPath_});
        return false;
    }
    numberedDraftLock_.reset();
    numberedDraftPath_.clear();
    return true;
}

void ProjectSession::recoverNumberedDraft(const std::function<bool()> &confirmDiscard,
                                          const InstallProject &install)
{
    const auto folder = numberedDraftDirectory();
    if (folder.isEmpty())
    {
        Q_EMIT statusChanged("ui.editor.no_draft");
        return;
    }
    const auto files =
        QDir(folder).entryInfoList({"numbered-draft-*.jpp"}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    QString lastError;
    int inspected = 0;
    for (const auto &file : files)
    {
        const auto path = file.absoluteFilePath();
        if (path == numberedDraftPath_ || (!projectPath_.isEmpty() && file == QFileInfo(projectPath_)))
            continue;
        if (++inspected > 16)
            break;
        auto lock = lockNumberedDraft(path);
        if (!lock)
            continue;
        Project recovered;
        try
        {
            recovered = loadProject(path);
            if (!isNumberedDraft(recovered) || !recovered.processing.value(NumberedDraftMarker).toBool())
                continue;
            recovered.processing.remove(NumberedDraftMarker);
        }
        catch (const std::exception &error)
        {
            lastError = QString::fromUtf8(error.what());
            continue;
        }
        if (!confirmDiscard())
            return;
        install(std::move(recovered));
        numberedDraftPath_ = path;
        numberedDraftLock_ = std::move(lock);
        markModified();
        Q_EMIT statusChanged("ui.editor.draft_loaded");
        return;
    }
    if (lastError.isEmpty())
        Q_EMIT statusChanged("ui.editor.no_draft");
    else
        Q_EMIT statusChanged("ui.editor.draft_load_error", {lastError});
}

void ProjectSession::scheduleStaffEditRecovery()
{
    if (staffRecoveryTimer_ && !loading_ && project_.staffImagePlayback && project_.staffPerformance)
    {
        staffRecoveryPending_ = true;
        staffRecoveryTimer_->start(400);
    }
}

bool ProjectSession::saveStaffEditRecoverySnapshot()
{
    if (!project_.staffImagePlayback || !project_.staffPerformance)
        return true;
    try
    {
        auto snapshot = project_;
        snapshot.practiceSettings = practice_();
        staffRecoveryPath_ = saveStaffEditRecovery(snapshot, projectPath_, staffRecoverySession_,
                                                   qEnvironmentVariable("JIANPU_STAFF_RECOVERY_DIRECTORY"));
        staffRecoveryPending_ = false;
        Q_EMIT statusChanged("ui.original_playback.recovery_saved", {staffRecoveryPath_});
        return true;
    }
    catch (const std::exception &error)
    {
        Q_EMIT statusChanged("ui.original_playback.recovery_failed", {QString::fromUtf8(error.what())});
        return false;
    }
}

void ProjectSession::recoverStaffEdits(const InstallProject &install)
{
    const auto path = latestStaffEditRecovery(qEnvironmentVariable("JIANPU_STAFF_RECOVERY_DIRECTORY"));
    if (path.isEmpty())
    {
        Q_EMIT statusChanged("ui.original_playback.no_recovery");
        return;
    }
    auto recovered = loadProject(path);
    install(std::move(recovered));
    projectPath_.clear();
    staffRecoveryPath_ = path;
    markModified();
    Q_EMIT statusChanged("ui.original_playback.recovery_loaded", {path});
}
} // namespace singlilt
