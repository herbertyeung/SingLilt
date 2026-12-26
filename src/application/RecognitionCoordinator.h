// Recognition task lifecycle and review candidates.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once
#include "recognition/AudioTranscriptionTask.h"
#include "recognition/CloudRecognitionTask.h"
#include "recognition/LocalStaffRecognitionTask.h"
#include "storage/ProjectStore.h"

namespace singlilt
{
using RenderScore = std::function<QImage(Score &)>;
Project recognitionProject(const RecognitionResult &result, QImage image);
Project transcriptionProject(const AudioTranscriptionResult &result, const AudioTranscriptionOptions &options,
                             const RenderScore &render);

class RecognitionCoordinator final : public QObject
{
    Q_OBJECT
  public:
    RecognitionCoordinator();
    ~RecognitionCoordinator() override;
    CloudRecognitionTask &cloud()
    {
        return cloud_;
    }
    LocalStaffRecognitionTask &staff()
    {
        return staff_;
    }
    AudioTranscriptionTask &audio()
    {
        return audio_;
    }
    const CloudRecognitionTask &cloud() const
    {
        return cloud_;
    }
    const LocalStaffRecognitionTask &staff() const
    {
        return staff_;
    }
    const AudioTranscriptionTask &audio() const
    {
        return audio_;
    }

    bool isRunning() const;
    bool staffPending() const;
    bool cloudPending() const;
    bool canStartStaff() const;
    bool startStaff(QImage image, QString path, QString label, LocalStaffRecognitionOptions options);
    bool startStaffPages(std::vector<StaffPageInput> pages, QString label, LocalStaffRecognitionOptions options);
    void cancelAll();
    Project cloudCandidate() const;
    Project staffCandidate(const QString &pendingMessage) const;
    const Project &prepareAudioCandidate(const RenderScore &render);
    const std::optional<Project> &audioCandidate() const
    {
        return audioCandidate_;
    }

  Q_SIGNALS:
    void stateChanged();
    void staffReady();
    void attentionRequested();
    void audioProgress(int percentage, const QString &stage);

  private:
    bool prepareStaff();
    CloudRecognitionTask cloud_;
    LocalStaffRecognitionTask staff_;
    AudioTranscriptionTask audio_;
    std::optional<Project> audioCandidate_;
};
} // namespace singlilt
