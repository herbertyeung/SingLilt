// Project switching, saving, and file identity.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "MainWindow.h"
#include "NewScoreDialog.h"
#include "PianoInputPanel.h"
#include "PianoPerformanceDialog.h"
#include "ScoreView.h"
#include "i18n/LanguageManager.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <cmath>
#include <stdexcept>

namespace singlilt
{
ProjectPracticeSettings MainWindow::currentProjectPractice() const
{
    ProjectPracticeSettings settings;
    settings.transpose = player_.transpose();
    settings.speed = player_.speed();
    settings.metronome = metronome_->isChecked();
    settings.originalSpeed = findChild<QDoubleSpinBox *>("originalSpeed")->value();
    settings.originalVolume = findChild<QSlider *>("originalVolume")->value() / 100.0;
    settings.playbackSource = playbackSource_->currentData().toInt();
    settings.loopEnabled = loop_->isChecked();
    settings.loopStart = loopStart_;
    settings.loopEnd = loopEnd_;
    if (settings.loopStart > settings.loopEnd)
    {
        settings.loopStart = 0;
        settings.loopEnd = timeline().durationTicks;
    }
    return settings;
}
void MainWindow::restoreProjectPractice()
{
    ProjectPracticeSettings settings;
    settings.metronome = settings_.metronome;
    settings.originalSpeed = settings_.originalSpeed;
    settings.originalVolume = settings_.originalVolume;
    if (session_.project().practiceSettings)
        settings = *session_.project().practiceSettings;
    session_.setLoading(true);
    const QSignalBlocker transposeBlocker(transpose_);
    transpose_->setValue(player_.transpose());
    player_.setSpeed(settings.speed);
    practiceSpeed_->setValue(settings.speed);
    metronome_->setChecked(settings.metronome);
    player_.setMetronome(settings.metronome);
    findChild<QDoubleSpinBox *>("originalSpeed")->setValue(settings.originalSpeed);
    findChild<QSlider *>("originalVolume")->setValue(int(std::lround(settings.originalVolume * 100)));
    loopStart_ = settings.loopStart;
    loopEnd_ = settings.loopEnd;
    loop_->setChecked(settings.loopEnabled);
    playbackSource_->setCurrentIndex(playbackSource_->findData(settings.playbackSource));
    session_.setLoading(false);
    refreshSourceControls();
}
void MainWindow::newProject()
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || recognition_.audio().isRunning())
        return;
    NewScoreDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted || !confirmDiscard())
        return;
    try
    {
        createNumberedProject(dialog.score(), true);
    }
    catch (const std::exception &error)
    {
        showError(QString::fromUtf8(error.what()));
    }
}
void MainWindow::createNumberedProject(Score score, bool modified)
{
    auto project = ProjectSession::newNumberedProject(std::move(score), settings_);
    NumberedScoreLayout layout;
    project.image = renderNumberedScore(project.score, &layout);
    setProject(std::move(project), modified, std::move(layout));
    setCorrectionMode(true);
    view_->setFocus(Qt::OtherFocusReason);
    setStatus("ui.editor.new_ready");
}
void MainWindow::openPianoPerformance()
{
    if (isRecognizing() || audioLoading_ || notePreviewLoading_ || keyboardHost_->capturing())
        return;

    Score defaults;
    defaults.bpm = 120;
    if (numberedEditorActive())
    {
        defaults.bpm = session_.project().score.bpm;
        defaults.tonic = session_.project().score.tonic;
        defaults.beatsPerBar = session_.project().score.beatsPerBar;
        defaults.beatUnit = session_.project().score.beatUnit;
    }
    playIntent_ = false;
    keyboardHost_->releaseAudio();
    player_.releaseAudioDevice();
    originalAudio_.pause();
    updatePlayback();

    PianoPerformanceDialog dialog(defaults, this);
    dialog.importRequested = [this](Score score, NumberedComposition composition)
    { return importPianoTake(std::move(score), std::move(composition)); };
    dialog.exec();
}

void MainWindow::namePianoVoices(NumberedComposition &composition, int firstNewId)
{
    int right = 0, left = 0;
    for (auto &voice : composition.voices)
    {
        if (voice.hand == PianoHand::Unspecified)
        {
            if (voice.id >= firstNewId)
                voice.name = trText("ui.editor.voice_name").arg(voice.id).toStdString();
            continue;
        }
        const int number = voice.hand == PianoHand::Right ? ++right : ++left;
        if (voice.id < firstNewId)
            continue;
        auto name = trText(voice.hand == PianoHand::Right ? "ui.piano.right_hand" : "ui.piano.left_hand");
        if (number > 1)
            name += " " + QString::number(number);
        voice.name = name.toStdString();
    }
}

bool MainWindow::importPianoTake(Score score, NumberedComposition composition)
{
    try
    {
        Project project;
        project.generatedNotation = true;
        project.score = std::move(score);
        NumberedScoreLayout layout;
        if (composition.voices.size() == 1 && composition.voices.front().hand == PianoHand::Unspecified)
        {
            project.score.notes = std::move(composition.voices.front().notes);
            project.image = renderNumberedScore(project.score, &layout);
        }
        else
        {
            namePianoVoices(composition, 1);
            project.image =
                renderNumberedComposition(project.score, composition, composition.voices.front().id, layout);
            project.numberedComposition = std::move(composition);
        }
        if (!confirmDiscard())
            return false;
        setProject(std::move(project), true, std::move(layout));
    }
    catch (const std::exception &error)
    {
        showError(QString::fromUtf8(error.what()));
        return false;
    }
    setCorrectionMode(true);
    setStatus("ui.piano.created");
    return true;
}

void MainWindow::save(bool saveAs)
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || recognition_.audio().isRunning() || !resolveNoteDraft())
        return;
    QString path = saveAs ? QString() : session_.path();
    if (path.isEmpty())
        path = chooseFile(true);
    if (path.isEmpty())
        return;
    if (!path.endsWith(".jpp", Qt::CaseInsensitive))
        path += ".jpp";
    try
    {
        session_.save(path);
        materialUndo_.setClean();
        refreshProjectIdentity();
        rememberProject(session_.path());
    }
    catch (const std::exception &error)
    {
        showError(QString::fromUtf8(error.what()));
    }
}

void MainWindow::recoverNumberedDraft()
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || recognition_.audio().isRunning())
        return;
    try
    {
        session_.recoverNumberedDraft([this] { return confirmDiscard(); },
                                      [this](Project project)
                                      {
                                          setProject(std::move(project));
                                          setCorrectionMode(true);
                                      });
    }
    catch (const std::exception &error)
    {
        showError(QString::fromUtf8(error.what()));
    }
}

void MainWindow::recoverStaffEdits()
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || !confirmDiscard())
        return;
    try
    {
        if (!session_.flushStaffRecovery())
            throw std::runtime_error(status_->text().toStdString());
        session_.recoverStaffEdits(
            [this](Project project)
            {
                setProject(std::move(project));
                setCorrectionMode(true);
            });
    }
    catch (const std::exception &error)
    {
        showError(QString::fromUtf8(error.what()));
    }
}
} // namespace singlilt
