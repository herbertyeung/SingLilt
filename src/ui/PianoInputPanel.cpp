// Live playing and recording into the numbered-score editor.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT

#include "PianoInputPanel.h"
#include "MainWindow.h"
#include "NotationRenderer.h"
#include "NumberedEditorToolbar.h"
#include "PianoKeyboard.h"
#include "PianoPerformanceDialog.h"
#include "PianoTakeView.h"
#include "ScoreView.h"
#include "WorkspaceHeader.h"
#include "domain/NumberedEditing.h"
#include "i18n/LanguageManager.h"
#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <stdexcept>

namespace singlilt
{
PianoInputPanel::PianoInputPanel(MainWindow &window, QWidget *workspace)
    : QWidget(window.centralWidget()), window_(window), workspace_(workspace)
{
    setObjectName("editorKeyboardHost");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 5, 8, 6);
    layout->setSpacing(5);
    preview_ = new PianoTakeView(this);
    preview_->setFixedHeight(preview_->sizeHint().height());
    preview_->hide();
    layout->addWidget(preview_, 1);

    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    layout->addLayout(row);
    modes_ = new QButtonGroup(this);
    auto modeButton = [&](Mode mode, const char *name, const char *key)
    {
        auto *button = window_.button(key, row);
        button->setObjectName(name);
        button->setCheckable(true);
        button->setProperty("modeSwitch", true);
        modes_->addButton(button, int(mode));
    };
    modeButton(Step, "pianoModeStep", "ui.piano.step");
    modeButton(Free, "pianoModeFree", "ui.piano.free");
    modeButton(Live, "pianoModeLive", "ui.piano.live");
    modes_->button(Step)->setChecked(true);
    connect(modes_, &QButtonGroup::idClicked, this, [this](int id) { switchMode(Mode(id)); });

    hint_ = new QLabel;
    hint_->setObjectName("pianoInputHint");
    hint_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(hint_, 1);
    tempo_ = new QDoubleSpinBox;
    tempo_->setObjectName("pianoLiveTempo");
    tempo_->setDecimals(1);
    tempo_->setRange(MinimumScoreBpm, MaximumScoreBpm);
    tempo_->setKeyboardTracking(false);
    tempo_->setSuffix(" BPM");
    window_.bindText(tempo_, "ui.workspace.score_tempo", "accessibleName");
    window_.bindText(tempo_, "ui.workspace.score_tempo_tip", "toolTip");
    row->addWidget(tempo_);
    connect(tempo_, &QDoubleSpinBox::valueChanged, this,
            [this](double bpm)
            {
                if (capturing() || !window_.numberedEditorActive())
                    return;
                auto score = window_.project().score;
                score.bpm = bpm;
                window_.applyNumberedMetadata(std::move(score));
            });
    grid_ = new QComboBox;
    grid_->setObjectName("pianoLiveGrid");
    window_.bindText(grid_, "ui.piano.grid", "accessibleName");
    window_.bindText(grid_, "ui.piano.grid", "toolTip");
    for (const int denominator : {4, 8, 16, 32})
        grid_->addItem(QString("1/%1").arg(denominator), 4 * TicksPerQuarter / denominator);
    grid_->setCurrentIndex(2);
    row->addWidget(grid_);
    countIn_ = window_.checkBox("ui.piano.count_in");
    countIn_->setObjectName("pianoLiveCountIn");
    metronome_ = window_.checkBox("ui.piano.metronome");
    metronome_->setObjectName("pianoLiveMetronome");
    for (auto *check : {countIn_, metronome_})
    {
        row->addWidget(check);
        connect(check, &QCheckBox::clicked, this, [this] { keyboard_->setFocus(); });
    }
    requantize_ = window_.button("ui.piano.requantize", row);
    requantize_->setObjectName("pianoLiveRequantize");
    discard_ = window_.button("ui.piano.discard_take", row);
    discard_->setObjectName("pianoLiveDiscard");
    record_ = new QPushButton;
    record_->setObjectName("pianoLiveRecord");
    row->addWidget(record_);
    keyboard_ = new PianoKeyboard;
    layout->addWidget(keyboard_);
    keyboard_->noteRequested = [this](int degree, int octave, int accidental)
    { window_.inputNumberedPitch(degree, octave, accidental); };
    keyboard_->played = [this](int midi, bool down)
    {
        keyboard_->setFocus();
        playKey(-1 - midi, midi, down);
    };
    connect(record_, &QPushButton::clicked, this,
            [this]
            {
                if (state_ == State::Idle)
                    startRecording();
                else if (state_ == State::Pending)
                    insertRecording();
                else
                    stopRecording();
            });
    connect(grid_, &QComboBox::currentIndexChanged, this,
            [this]
            {
                if (capturing())
                    refreshPreview();
                updateControls();
            });
    connect(grid_, &QComboBox::activated, this, [this] { keyboard_->setFocus(); });
    connect(discard_, &QPushButton::clicked, this, &PianoInputPanel::discardRecording);
    connect(requantize_, &QPushButton::clicked, this, &PianoInputPanel::insertRecording);
    connect(&window_.session().history().stack(), &QUndoStack::indexChanged, this,
            [this]
            {
                // A take can be re-quantized only until another edit changes its insertion point.
                if (!inserting_ && !capturing())
                {
                    take_.clear();
                    before_ = {};
                    updateControls();
                }
            });
    connect(&monitor_, &QTimer::timeout, this,
            [this]
            {
                if (session_.audioInterrupted())
                    audioFailed();
                else if (state_ == State::Recording && !held_.empty())
                    refreshPreview();
            });
    draftTimer_.setSingleShot(true);
    draftTimer_.setInterval(3000);
    connect(&draftTimer_, &QTimer::timeout, this, &PianoInputPanel::saveRecordingDraft);
    qApp->installEventFilter(this);
    retranslate();
}

void PianoInputPanel::retranslate()
{
    keyboard_->retranslate();
    preview_->setAccessibleName(trText("ui.piano.preview"));
    updateControls();
}

void PianoInputPanel::refreshScore()
{
    const QSignalBlocker blocker(tempo_);
    tempo_->setValue(window_.project().score.bpm);
    updateControls();
}

void PianoInputPanel::updateControls()
{
    const bool live = mode_ == Live;
    const bool active = capturing();
    const bool pending = state_ == State::Pending;
    for (auto *button : modes_->buttons())
        button->setEnabled(!active);
    tempo_->setVisible(live);
    tempo_->setEnabled(!active);
    grid_->setVisible(live);
    countIn_->setVisible(live && !active);
    metronome_->setVisible(live && !active);
    record_->setVisible(live);
    const char *recordText = pending                     ? "ui.piano.insert"
                             : state_ == State::Counting ? "ui.button.cancel"
                             : active                    ? "ui.piano.stop_insert"
                                                         : "ui.piano.record";
    record_->setText(trText(recordText));
    discard_->setVisible(pending);
    keyboard_->setEnabled(!pending);
    requantize_->setVisible(live && !active && !take_.empty());
    requantize_->setEnabled(!active && !take_.empty() && grid_->currentData().toInt() != appliedGrid_);
    const auto *hint = mode_ == Step   ? "ui.editor.keyboard_hint"
                       : mode_ == Free ? "ui.piano.free_hint"
                       : pending       ? "ui.piano.pending"
                       : active        ? "ui.piano.play_hint"
                                       : "ui.piano.live_hint";
    hint_->setText(trText(hint));
    hint_->setToolTip(hint_->text());
}

bool PianoInputPanel::capturing() const
{
    return state_ != State::Idle;
}

bool PianoInputPanel::performing() const
{
    return isVisible() && mode_ != Step;
}

void PianoInputPanel::useStepMode()
{
    switchMode(Step);
}

void PianoInputPanel::switchMode(Mode mode)
{
    if (capturing())
        return;
    if (mode == Step)
        releaseAudio();
    else
    {
        releaseKeys();
        window_.findChild<QAction *>("menuPianoStepEntry")->setChecked(false);
    }
    mode_ = mode;
    modes_->button(mode_)->setChecked(true);
    keyboard_->setPerformanceMode(mode_ != Step);
    refreshScore();
    if (mode_ == Step)
        window_.view_->setFocus();
    else
    {
        keyboard_->setFocus();
        prepareAudio();
    }
}

bool PianoInputPanel::prepareAudio()
{
    if (ready_)
        return true;
    if (window_.busy_ || window_.audioLoading_ || window_.notePreviewLoading_ || !window_.classroom_.isNull())
        return false;
    window_.playIntent_ = false;
    window_.player_.releaseAudioDevice();
    window_.originalAudio_.pause();
    window_.updatePlayback();
    ready_ = silentForCheck_ ? session_.openSilentForCheck() : session_.open();
    if (ready_)
        monitor_.start(66);
    else
        window_.setStatusMessage(session_.errorString());
    return ready_;
}

void PianoInputPanel::releaseKeys()
{
    if (ready_ && (!held_.empty() || pedal_) && !session_.allOff())
        window_.setStatusMessage(session_.errorString());
    for (const auto &[source, key] : held_)
        keyboard_->highlight(key.midi, false);
    held_.clear();
    pedal_ = false;
    if (state_ == State::Recording)
        refreshPreview();
}

void PianoInputPanel::releaseAudio()
{
    if (capturing())
        return;
    monitor_.stop();
    releaseKeys();
    session_.close();
    ready_ = false;
}

void PianoInputPanel::hideEvent(QHideEvent *event)
{
    if (state_ == State::Counting || state_ == State::Recording)
        stopRecording(true);
    else
        releaseAudio();
    QWidget::hideEvent(event);
}

void PianoInputPanel::resetForProject()
{
    releaseAudio();
    take_.clear();
    before_ = {};
    mode_ = Step;
    modes_->button(Step)->setChecked(true);
    keyboard_->setPerformanceMode(false);
    updateControls();
}

void PianoInputPanel::shutdown()
{
    qApp->removeEventFilter(this);
    beats_.stop();
    draftTimer_.stop();
    monitor_.stop();
    if (state_ == State::Recording)
        saveRecordingDraft();
    session_.close();
    ready_ = false;
    state_ = State::Idle;
}

void PianoInputPanel::audioFailed()
{
    const auto message = session_.errorString();
    if (state_ == State::Recording || state_ == State::Counting)
        stopRecording();
    else
        releaseKeys();
    if (state_ != State::Pending)
        window_.setStatusMessage(message);
    monitor_.stop();
    session_.close();
    ready_ = false;
}

void PianoInputPanel::playKey(int source, int midi, bool down)
{
    if (state_ == State::Pending)
        return;
    const auto found = held_.find(source);
    if (down)
    {
        if (found != held_.end() || !prepareAudio())
            return;
        const auto id = session_.noteOn(midi, PianoPerformanceDialog::sourceHand(source));
        if (!id)
        {
            window_.setStatusMessage(session_.errorString());
            return;
        }
        held_.emplace(source, HeldKey{midi, *id});
        keyboard_->highlight(midi, true);
    }
    else
    {
        if (found == held_.end())
            return;
        const auto key = found->second;
        held_.erase(found);
        if (!session_.noteOff(key.id))
        {
            audioFailed();
            return;
        }
        const bool held = std::any_of(held_.begin(), held_.end(),
                                      [&](const auto &item) { return item.second.midi == key.midi; });
        keyboard_->highlight(key.midi, held);
    }
    if (state_ == State::Recording)
        refreshPreview();
}

bool PianoInputPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (!performing())
        return false;
    if (watched == &window_ && event->type() == QEvent::WindowDeactivate)
        releaseKeys();
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease &&
        event->type() != QEvent::ShortcutOverride)
        return false;
    auto *target = qobject_cast<QWidget *>(watched);
    if (!target || target->window() != &window_)
        return false;
    auto &key = *static_cast<QKeyEvent *>(event);
    if (event->type() == QEvent::ShortcutOverride && capturing() &&
        key.modifiers().testAnyFlags(Qt::ControlModifier | Qt::MetaModifier))
    {
        event->accept();
        return true;
    }
    if (event->type() == QEvent::KeyPress && (key.key() == Qt::Key_Return || key.key() == Qt::Key_Enter) &&
        (target == tempo_ || tempo_->isAncestorOf(target)))
    {
        tempo_->interpretText();
        keyboard_->setFocus();
        return true;
    }
    const bool sustain = key.key() == Qt::Key_Space;
    const int source = PianoPerformanceDialog::typingKeySource(key);
    if (event->type() == QEvent::KeyRelease && !key.isAutoRepeat())
    {
        if (held_.contains(source))
        {
            playKey(source, 0, false);
            return true;
        }
        if (sustain && pedal_)
        {
            pedal_ = false;
            if (!session_.setPedal(false))
                audioFailed();
            return true;
        }
    }
    if (state_ == State::Pending)
        return false;
    const bool scoreFocused = target == window_.view_ || target == window_.view_->viewport();
    if (scoreFocused && !capturing())
    {
        // The same physical keys still play notes when the piano has focus.
        const int code = key.key();
        if (!key.modifiers().testFlag(Qt::KeypadModifier) &&
            (code == Qt::Key_Left || code == Qt::Key_Right || code == Qt::Key_Up || code == Qt::Key_Down ||
             code == Qt::Key_Delete))
            return false;
        if (code >= Qt::Key_0 && code <= Qt::Key_7 &&
            (key.modifiers() == Qt::NoModifier || key.modifiers() == Qt::KeypadModifier))
            return false;
    }
    const bool focused = target == keyboard_ || keyboard_->isAncestorOf(target) || scoreFocused;
    if (!focused || key.modifiers().testAnyFlags(Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return false;
    const auto midi = PianoPerformanceDialog::typingKeyMidi(key);
    if (!midi && !sustain)
        return false;
    if (event->type() == QEvent::ShortcutOverride)
        event->accept();
    else if (event->type() == QEvent::KeyPress && !key.isAutoRepeat())
    {
        if (!sustain)
            playKey(source, *midi, true);
        else if (!pedal_ && prepareAudio())
        {
            pedal_ = session_.setPedal(true);
            if (!pedal_)
                window_.setStatusMessage(session_.errorString());
        }
    }
    return true;
}

void PianoInputPanel::startRecording()
{
    if (!window_.numberedEditorActive() || window_.isRecognizing() || window_.audioLoading_ ||
        window_.notePreviewLoading_ || !window_.resolveNoteDraft())
        return;
    const auto &project = window_.project();
    if (!project.generatedNotation || !canInsertPianoTake(project.score, window_.currentNumberedComposition()))
    {
        window_.setStatus("ui.piano.insert_unsupported");
        return;
    }
    if (!prepareAudio())
        return;
    releaseKeys();
    if (window_.session().numberedDraftPending())
        window_.session().saveNumberedDraft();

    recordingTick_ = window_.numberedInputTick_;
    if (window_.selected_ >= 0)
    {
        recordingTick_ = 0;
        for (int i = 0; i < window_.selected_; ++i)
            recordingTick_ += project.score.notes[std::size_t(i)].durationTicks;
    }
    hasLiveDraft_ = false;
    state_ = State::Counting;
    window_.menuBar()->setEnabled(false);
    window_.workspaceHeader_->setEnabled(false);
    window_.setAcceptDrops(false);
    // Keep the insertion point in view while the take is still provisional.
    workspace_->setEnabled(false);
    window_.editorToolbar_->hide();
    window_.inspectorScroll_->hide();
    preview_->clear();
    preview_->show();
    updateControls();
    keyboard_->setFocus();
    beats_.start(project.score, countIn_->isChecked(), metronome_->isChecked(),
                 [this](int remaining, bool accent) { onBeat(remaining, accent); });
}

void PianoInputPanel::onBeat(int remaining, bool accent)
{
    if (remaining > 0)
        window_.setStatus("ui.piano.countdown", {QString::number(remaining)});
    else if (state_ == State::Counting)
    {
        releaseKeys();
        if (!session_.beginTake())
        {
            audioFailed();
            return;
        }
        state_ = State::Recording;
        updateControls();
        window_.setStatus("ui.piano.recording");
    }
    if ((remaining > 0 || metronome_->isChecked()) && !session_.click(accent))
        audioFailed();
}

void PianoInputPanel::refreshPreview()
{
    if (state_ == State::Recording)
    {
        preview_->setTake(session_.liveNotes(), window_.project().score, grid_->currentData().toInt(),
                          recordingTick_);
        // Keep a checkpoint during long passages, but don't repeatedly write an idle take.
        if (!draftTimer_.isActive())
            draftTimer_.start();
    }
    else if (state_ == State::Pending)
        preview_->setTake(take_, window_.project().score, grid_->currentData().toInt(), startTick_);
}

void PianoInputPanel::saveRecordingDraft()
{
    const auto notes = session_.liveNotes();
    if (notes.empty())
        return;
    try
    {
        auto snapshot = window_.project();
        const auto take = transcribePianoTake(notes, snapshot.score, grid_->currentData().toInt());
        const int voice = window_.activeNumberedVoice_;
        const auto original = window_.currentNumberedComposition();
        auto composition = insertPianoTake(snapshot.score, original, voice, recordingTick_, take);
        window_.namePianoVoices(composition, original.nextId);
        snapshot.score.notes = numberedVoice(composition, voice).notes;
        validateNumberedComposition(snapshot.score, composition, window_.player_.transpose());
        validateNumberedCompositionLayout(snapshot.score, composition);
        snapshot.numberedComposition = std::move(composition);
        // Generated projects rebuild the image on open. Never re-engrave the editor for an autosave.
        if (window_.session().writeNumberedDraft(std::move(snapshot)))
            hasLiveDraft_ = true;
    }
    catch (const std::exception &error)
    {
        window_.setStatusMessage(QString::fromUtf8(error.what()));
    }
}

void PianoInputPanel::stopRecording(bool review)
{
    beats_.stop();
    draftTimer_.stop();
    if (state_ == State::Counting)
    {
        releaseKeys();
        showEditor();
        window_.setStatus("ui.piano.ready");
        return;
    }
    if (state_ != State::Recording)
        return;
    auto captured = session_.endTake();
    const bool interrupted = session_.audioInterrupted();
    const auto error = session_.errorString();
    state_ = State::Pending;
    releaseKeys();
    if (!captured || captured->empty())
    {
        showEditor();
        if (captured)
            window_.setStatus("ui.piano.empty");
        else
            window_.setStatusMessage(error);
        return;
    }
    // Do not retire the last successful take for a cancelled count-in or an empty recording.
    before_ = window_.currentNumberedComposition();
    voice_ = window_.activeNumberedVoice_;
    startTick_ = recordingTick_;
    take_ = std::move(*captured);
    refreshPreview();
    updateControls();
    if (interrupted)
        window_.setStatus("ui.piano.recovered_live", {QString::number(take_.size())});
    else if (review)
        window_.setStatus("ui.piano.review_before_insert");
    else
        insertRecording();
}

bool PianoInputPanel::insertRecording()
{
    // Applying a text draft can invalidate the take through the undo stack.
    if (!window_.resolveNoteDraft() || take_.empty())
        return false;
    const int grid = grid_->currentData().toInt();
    try
    {
        auto score = window_.project().score;
        const auto take = transcribePianoTake(take_, score, grid);
        auto composition = insertPianoTake(score, before_, voice_, startTick_, take);
        window_.namePianoVoices(composition, before_.nextId);
        score.notes = numberedVoice(composition, voice_).notes;
        validateNumberedComposition(score, composition, window_.player_.transpose());
        const auto end = startTick_ + compositionDuration(take);
        std::int64_t tick = 0;
        int selection = -1;
        for (std::size_t i = 0; i < score.notes.size(); ++i)
        {
            if (tick == end)
            {
                selection = int(i);
                break;
            }
            tick += score.notes[i].durationTicks;
        }
        const QScopedValueRollback<bool> inserting(inserting_, true);
        // Retain hand identity even if a right-hand solo is later moved below a new voice.
        if (!window_.commitNumberedComposition(std::move(score), std::move(composition), voice_, selection,
                                               "ui.piano.insert"))
            return false;
        appliedGrid_ = grid;
        showEditor();
        if (selection < 0)
            window_.selectNumberedInput(end);
        else
            window_.view_->setCurrent(selection, true);
        window_.setStatus("ui.piano.inserted", {QString::number(take_.size())});
        window_.session().saveNumberedDraft();
        return true;
    }
    catch (const std::exception &error)
    {
        window_.setStatusMessage(QString::fromUtf8(error.what()));
        return false;
    }
}

void PianoInputPanel::discardRecording()
{
    if (state_ != State::Pending)
        return;
    QMessageBox confirm(QMessageBox::Question, trText("ui.piano.discard_take"), trText("ui.piano.discard_message"),
                        QMessageBox::Discard | QMessageBox::Cancel, this);
    confirm.button(QMessageBox::Discard)->setText(trText("ui.button.discard"));
    confirm.button(QMessageBox::Cancel)->setText(trText("ui.button.cancel"));
    confirm.setDefaultButton(QMessageBox::Cancel);
    if (confirm.exec() != QMessageBox::Discard)
        return;
    take_.clear();
    before_ = {};
    showEditor();
    if (hasLiveDraft_)
    {
        if (window_.session().dirty())
            window_.session().saveNumberedDraft();
        else
            window_.session().clearNumberedDraft();
    }
}

void PianoInputPanel::showEditor()
{
    state_ = State::Idle;
    preview_->hide();
    preview_->clear();
    workspace_->setEnabled(true);
    window_.refreshNumberedEditor();
    window_.setAcceptDrops(true);
    window_.workspaceHeader_->setEnabled(true);
    window_.menuBar()->setEnabled(true);
    updateControls();
    window_.view_->setFocus();
}

bool PianoInputPanel::finishForClose()
{
    if (state_ == State::Recording || state_ == State::Counting)
        stopRecording();
    if (state_ == State::Pending)
        discardRecording();
    return !capturing();
}
} // namespace singlilt
