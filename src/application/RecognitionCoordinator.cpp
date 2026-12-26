// Recognition task lifecycle and review candidates.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "RecognitionCoordinator.h"

namespace singlilt
{
Project recognitionProject(const RecognitionResult &result, QImage image)
{
    Project candidate{result.score, std::move(image), result.warnings};
    candidate.staffPerformance = result.staffPerformance;
    if (candidate.staffPerformance)
        candidate.practiceMix.accompanimentEnabled = candidate.staffPerformance->staffCount > 1;
    return candidate;
}

Project transcriptionProject(const AudioTranscriptionResult &result, const AudioTranscriptionOptions &options,
                             const RenderScore &render)
{
    Project project;
    project.score = result.score;
    project.image = render(project.score);
    project.warnings = result.warnings;
    project.generatedNotation = true;
    AudioSourceInfo source;
    source.path = result.sourcePath.toStdString();
    source.durationSeconds = result.sourceDurationSeconds;
    source.selectedStartSeconds = result.selectedStartSeconds;
    source.selectedEndSeconds = result.selectedEndSeconds;
    source.timings = result.timings;
    source.lyricTimings = result.lyricTimings;
    source.timingFingerprint = audioTimingFingerprint(project.score);
    source.vocalsPath = result.vocalsPath.toStdString();
    source.instrumentalPath = result.instrumentalPath.toStdString();
    source.separationModel = result.separationModel.toStdString();
    source.vocalsSeparated = result.vocalsSeparated;
    project.audioSource = std::move(source);
    project.processing = audioProcessingMetadata(result, options);
    return project;
}

RecognitionCoordinator::RecognitionCoordinator()
{
    cloud_.stateChanged = [this]
    {
        Q_EMIT stateChanged();
        using State = CloudRecognitionTask::State;
        if (cloud_.state() == State::Ready || cloud_.state() == State::Failed)
            Q_EMIT attentionRequested();
    };
    staff_.stateChanged = [this]
    {
        Q_EMIT stateChanged();
        using State = LocalStaffRecognitionTask::State;
        if (staff_.state() == State::Ready)
            Q_EMIT staffReady();
        if (staff_.state() == State::Ready || staff_.state() == State::Failed)
            Q_EMIT attentionRequested();
    };
    audio_.stateChanged = [this]
    {
        using State = AudioTranscriptionTask::State;
        if (audio_.state() != State::Ready)
            audioCandidate_.reset();
        Q_EMIT stateChanged();
        if (audio_.state() == State::Ready || audio_.state() == State::Failed)
            Q_EMIT attentionRequested();
    };
    audio_.progress = [this](int percentage, const QString &stage) { Q_EMIT audioProgress(percentage, stage); };
}

RecognitionCoordinator::~RecognitionCoordinator()
{
    audio_.progress = {};
    audio_.stateChanged = {};
    cloud_.stateChanged = {};
    staff_.stateChanged = {};
    cancelAll();
}

void RecognitionCoordinator::cancelAll()
{
    cloud_.cancel();
    staff_.cancel();
    audio_.cancel();
}

bool RecognitionCoordinator::isRunning() const
{
    return audio_.isRunning() || cloud_.isRunning() || staff_.isRunning();
}

bool RecognitionCoordinator::staffPending() const
{
    return staff_.isRunning() || staff_.state() == LocalStaffRecognitionTask::State::Ready;
}

bool RecognitionCoordinator::cloudPending() const
{
    return cloud_.isRunning() || cloud_.state() == CloudRecognitionTask::State::Ready;
}

bool RecognitionCoordinator::canStartStaff() const
{
    return !cloudPending() && !staffPending() && !audio_.isRunning();
}

bool RecognitionCoordinator::prepareStaff()
{
    if (!canStartStaff())
        return false;
    if (staff_.state() != LocalStaffRecognitionTask::State::Idle)
        staff_.discard();
    return true;
}

bool RecognitionCoordinator::startStaff(QImage image, QString path, QString label,
                                        LocalStaffRecognitionOptions options)
{
    return prepareStaff() && staff_.start(std::move(image), std::move(path), std::move(label), std::move(options));
}

bool RecognitionCoordinator::startStaffPages(std::vector<StaffPageInput> pages, QString label,
                                             LocalStaffRecognitionOptions options)
{
    return prepareStaff() && staff_.startPages(std::move(pages), std::move(label), std::move(options));
}

Project RecognitionCoordinator::cloudCandidate() const
{
    const auto *result = cloud_.result();
    auto candidate = recognitionProject(*result, cloud_.image());
    if (result->staffNotation)
    {
        candidate.notationStyle = NotationStyle::Staff;
        candidate.staffBassClef = result->staffBass;
        candidate.staffKeyFifths = result->staffKeyFifths;
        candidate.staffMinor = result->staffMinor;
    }
    return candidate;
}

Project RecognitionCoordinator::staffCandidate(const QString &pendingMessage) const
{
    Project candidate;
    if (staff_.state() == LocalStaffRecognitionTask::State::Ready)
        candidate = *staff_.result()->project;
    else
    {
        candidate.image = staff_.image();
        candidate.staffImagePlayback = true;
        candidate.notationStyle = NotationStyle::Staff;
        candidate.score.title = staff_.sourceLabel().toStdString();
        candidate.warnings.append(pendingMessage);
        if (staff_.pageInputs().size() > 1)
            for (const auto &page : staff_.pageInputs())
                candidate.staffPages.push_back({page.label, page.image, page.image, 0, 0});
    }
    return candidate;
}

const Project &RecognitionCoordinator::prepareAudioCandidate(const RenderScore &render)
{
    if (!audioCandidate_)
        audioCandidate_ = transcriptionProject(*audio_.result(), audio_.options(), render);
    return *audioCandidate_;
}
} // namespace singlilt
