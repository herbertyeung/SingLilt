// Project switching, saving, and file identity.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once
#include "MaterialHistory.h"
#include "domain/Timeline.h"
#include "storage/ProjectStore.h"
#include <QFileInfo>
#include <QTimer>
#include <functional>

class QLockFile;
namespace singlilt
{
struct AppSettings;
class ProjectSession : public QObject
{
    Q_OBJECT
  public:
    using InstallProject = std::function<void(Project)>;
    explicit ProjectSession(std::function<ProjectPracticeSettings()> practice);
    ~ProjectSession() override;
    Project &project()
    {
        return project_;
    }
    const Project &project() const
    {
        return project_;
    }
    const Timeline &timeline() const
    {
        return timeline_;
    }
    void rebuildTimeline(const Score &playbackScore);
    const QString &path() const
    {
        return projectPath_;
    }
    void setPath(const QString &path)
    {
        projectPath_ = QFileInfo(path).absoluteFilePath();
    }
    bool dirty() const
    {
        return !history_.stack().isClean();
    }
    bool loading() const
    {
        return loading_;
    }
    void setLoading(bool loading)
    {
        loading_ = loading;
    }
    void markModified();
    MaterialHistory &history()
    {
        return history_;
    }
    const MaterialHistory &history() const
    {
        return history_;
    }
    static Project newNumberedProject(Score score, const AppSettings &settings);
    bool open(const QString &path, bool hasDraft, const std::function<bool()> &confirmDiscard,
              const InstallProject &install);
    void replace(Project project, bool modified, const AppSettings &settings);
    void save(const QString &path);

    void scheduleStaffEditRecovery();
    bool flushStaffRecovery();
    void recoverStaffEdits(const InstallProject &install);
    void scheduleNumberedDraft();
    void saveNumberedDraft();
    bool writeNumberedDraft(Project snapshot);
    bool clearNumberedDraft();
    void recoverNumberedDraft(const std::function<bool()> &confirmDiscard, const InstallProject &install);
    const QString &numberedDraftPath() const
    {
        return numberedDraftPath_;
    }
    bool numberedDraftPending() const
    {
        return numberedDraftTimer_->isActive();
    }

  Q_SIGNALS:
    void statusChanged(const char *key, const QStringList &arguments = {});
    void modified();
    void numberedDraftFinished();

  private:
    bool saveStaffEditRecoverySnapshot();
    std::function<ProjectPracticeSettings()> practice_;
    Project project_;
    MaterialHistory history_{project_};
    Timeline timeline_;
    bool loading_ = false;
    QString projectPath_;
    QTimer *staffRecoveryTimer_ = nullptr;
    QString staffRecoverySession_;
    QString staffRecoveryPath_;
    bool staffRecoveryPending_ = false;
    QTimer *numberedDraftTimer_ = nullptr;
    QString numberedDraftPath_;
    std::unique_ptr<QLockFile> numberedDraftLock_;
};
} // namespace singlilt
