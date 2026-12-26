// Numbered-score authoring actions and workspace coordination.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "MainWindow.h"
#include "PianoInputPanel.h"
#include "NumberedEditorToolbar.h"
#include "NumberedVoicePanel.h"
#include "PianoKeyboard.h"
#include "PianoPerformanceDialog.h"
#include "ScorePropertiesPanel.h"
#include "ScoreView.h"
#include "WorkspaceHeader.h"
#include "application/NumberedCompositionEditing.h"
#include "application/PianoTranscription.h"
#include "domain/NumberedEditing.h"
#include "i18n/LanguageManager.h"
#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTextBoundaryFinder>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace singlilt
{
namespace
{
bool appendImageEditorNote(Score &score, std::int64_t tick, Note note)
{
    const auto end = numberedDuration(score);
    const int barTicks = ticksPerBar(score);
    if (!score.writtenMeasures.empty() || barTicks <= 0 || tick < end || note.durationTicks <= 0 ||
        note.durationTicks > MaximumNoteDurationTicks || tick > numberedTickLimit(score) - note.durationTicks)
        return false;

    auto gap = tick - end;
    if (score.notes.size() + (gap + barTicks - 1) / barTicks + 1 > MaximumScoreNotes)
        return false;
    while (gap > 0)
    {
        Note rest;
        rest.id = int(score.notes.size());
        rest.degree = 0;
        rest.durationTicks = int(std::min<std::int64_t>(gap, barTicks));
        rest.hasImageAnchor = false;
        score.notes.push_back(rest);
        gap -= rest.durationTicks;
    }
    note.id = int(score.notes.size());
    note.hasImageAnchor = false;
    score.notes.push_back(std::move(note));
    return true;
}
} // namespace

bool MainWindow::numberedEditorActive() const
{
    return correctionMode_ &&
           ((numberedImageReflow_ && canReflowNumberedImage()) ||
            (session_.project().generatedNotation && session_.project().score.editorMinimumBars > 0 &&
             !session_.project().staffPerformance && !session_.project().audioSource &&
             session_.project().notationStyle == NotationStyle::Numbered));
}

bool MainWindow::canReflowNumberedImage() const
{
    return !session_.project().generatedNotation && !session_.project().staffImagePlayback &&
           !session_.project().staffPerformance && !session_.project().numberedComposition &&
           session_.project().notationStyle == NotationStyle::Numbered && !session_.project().image.isNull() &&
           (!session_.project().score.notes.empty() || session_.project().score.editorMinimumBars > 0);
}

void MainWindow::setNumberedImageReflow(bool enabled)
{
    if (numberedImageReflow_ == enabled)
        return;
    if (enabled && !canReflowNumberedImage())
        return;
    if (!resolveNoteDraft())
    {
        refreshNotationControls();
        return;
    }
    numberedImageReflow_ = enabled;
    if (!enabled)
        numberedLayout_ = {};
    refreshNumberedImageCanvas();
    refreshNotationControls();
    refreshNumberedEditor();
    refreshStaffAnchorEditing();
    view_->refitIfAutomatic();
    view_->setCurrent(playbackActive_ ? playingNote_ : selected_, true);
    view_->setFocus(Qt::OtherFocusReason);
}

void MainWindow::refreshNumberedImageCanvas()
{
    if (numberedImageReflow_ && canReflowNumberedImage())
    {
        try
        {
            // Engraving updates note coordinates. Keep those out of the document and the original image.
            auto displayScore = session_.project().score;
            const auto measures = displayScore.writtenMeasures.empty() ? std::vector<NumberedMeasureSpan>{}
                                                                       : numberedEditorMeasures(displayScore);
            NumberedScoreLayout layout;
            const auto image =
                renderNumberedScore(displayScore, &layout, nullptr, measures.empty() ? nullptr : &measures);
            numberedLayout_ = std::move(layout);
            view_->setScore(image, displayScore);
            return;
        }
        catch (const std::exception &error)
        {
            setStatusMessage(QString::fromUtf8(error.what()));
        }
    }
    if (numberedImageReflow_)
        numberedLayout_ = {};
    numberedImageReflow_ = false;
    view_->setScore(session_.project().image, session_.project().score, 0, session_.project().staffImagePlayback);
}

std::vector<NumberedMeasureSpan> MainWindow::numberedEditorMeasures(const Score &score) const
{
    if (session_.project().numberedComposition)
        return numberedMeasures(score, *session_.project().numberedComposition);
    if (!numberedImageReflow_ || score.writtenMeasures.empty())
        return numberedMeasures(score, {}, numberedDuration(score));
    std::vector<NumberedMeasureSpan> measures;
    for (const auto &measure : score.writtenMeasures)
        measures.push_back({measure.number, measure.startTick, measure.startTick + measure.durationTicks,
                            measure.beatsPerBar, measure.beatUnit, score.tonic, score.bpm});
    return measures;
}

int MainWindow::numberedEditorBar(const Score &score, const std::vector<NumberedMeasureSpan> &measures) const
{
    if (selected_ < 0 || selected_ >= int(score.notes.size()))
        return int(numberedMeasureAt(measures, numberedInputTick_));
    if (!numberedImageReflow_)
        return score.notes[std::size_t(selected_)].measure;
    const auto tick =
        std::accumulate(score.notes.begin(), score.notes.begin() + selected_, std::int64_t{0},
                        [](std::int64_t start, const Note &note) { return start + note.durationTicks; });
    return int(numberedMeasureAt(measures, tick));
}

void MainWindow::applyNumberedMetadata(Score score)
{
    if (!resolveNoteDraft())
    {
        refreshNumberedEditor();
        return;
    }
    if (score.pickupTicks > 0 && score.pickupTicks >= ticksPerBar(score))
    {
        setStatus("ui.editor.invalid_structure");
        refreshNumberedEditor();
        return;
    }
    // Applying a pending inspector edit may have changed the selected note.
    score.notes = session_.project().score.notes;
    if (!commitNumberedScore(std::move(score), "ui.editor.properties", selected_, false))
        refreshNumberedEditor();
}

void MainWindow::createNumberedEditor(QVBoxLayout *layout)
{
    editorToolbar_ = new NumberedEditorToolbar;
    layout->addWidget(editorToolbar_);
    editorToolbar_->hide();
    editorToolbar_->voicePanel()->selected = [this](int id) { selectNumberedVoice(id); };
    editorToolbar_->voicePanel()->requested = [this](VoiceAction action) { numberedVoiceAction(action); };
    editorToolbar_->dynamicRequested = [this](int level) { setNumberedDynamic(level); };
    view_->numberedVoiceNoteSelected = [this](int voice, int note)
    {
        if (selectNumberedVoice(voice))
            selectNote(note, false);
    };
    view_->numberedVoiceInputSelected = [this](int voice, std::int64_t tick)
    {
        if (selectNumberedVoice(voice))
            selectNumberedInput(tick);
    };
    editorToolbar_->actionRequested = [this](NumberedEditAction action) { numberedAction(action); };
    editorToolbar_->keyboardToggled = [this](bool checked) { keyboardHost_->setVisible(checked); };
    editorToolbar_->propertiesToggled = [this](bool checked) { inspectorScroll_->setVisible(checked); };
    editorToolbar_->durationRequested = [this](int duration)
    {
        if (!numberedEditorActive() || !resolveNoteDraft())
        {
            refreshNumberedEditor();
            return;
        }
        inputDuration_ = duration;
        if (selected_ >= 0)
        {
            auto score = session_.project().score;
            score.notes[std::size_t(selected_)].durationTicks = duration;
            commitNumberedScore(std::move(score), "ui.editor.notes", selected_, false);
        }
        refreshNumberedEditor();
    };
    view_->numberedInputSelected = [this](std::int64_t tick) { selectNumberedInput(tick); };
    view_->numberedBarsRequested = [this] { numberedAction(NumberedEditAction::AddBars); };
    view_->numberedKeyPressed = [this](const QKeyEvent &event)
    {
        const bool authored = numberedEditorActive();
        const bool image = correctionMode_ && canReflowNumberedImage();
        if (!authored && !image)
            return false;
        const int key = event.key();
        const auto mods = event.modifiers();
        if (mods == Qt::NoModifier && (key == Qt::Key_Delete || key == Qt::Key_Backspace))
        {
            if (!event.isAutoRepeat())
                removeNote();
            return true;
        }
        const bool vertical = key == Qt::Key_Up || key == Qt::Key_Down;
        if (mods == Qt::NoModifier && (vertical || key == Qt::Key_Left || key == Qt::Key_Right))
        {
            moveNumberedSelection(key);
            return true;
        }
        const bool digit =
            (mods == Qt::NoModifier || mods == Qt::KeypadModifier) && key >= Qt::Key_0 && key <= Qt::Key_7;
        if ((mods == Qt::ShiftModifier && vertical) || (digit && selected_ >= 0))
        {
            if (!event.isAutoRepeat())
                editSelectedNumberedPitch(key);
            return true;
        }
        if (key == Qt::Key_Insert && (mods == Qt::NoModifier || mods == Qt::ShiftModifier))
        {
            if (!event.isAutoRepeat() && authored)
                insertNumberedNoteAdjacent(mods == Qt::ShiftModifier);
            return true;
        }
        if (mods == Qt::NoModifier && (key == Qt::Key_Escape || key == Qt::Key_End))
        {
            if (authored)
                selectNumberedInput(numberedDuration(session_.project().score));
            else if (resolveNoteDraft())
                selectNote(-1, false);
            return true;
        }
        if (!mods.testAnyFlags(Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier) &&
            (key == Qt::Key_ParenLeft || key == Qt::Key_ParenRight || event.text() == QStringLiteral("（") ||
             event.text() == QStringLiteral("）") ||
             (mods == Qt::ShiftModifier && (key == Qt::Key_9 || key == Qt::Key_0))))
        {
            const bool opening =
                key == Qt::Key_ParenLeft || key == Qt::Key_9 || event.text() == QStringLiteral("（");
            if (!event.isAutoRepeat() && authored)
                setNumberedParenthesis(opening);
            return true;
        }
        if (auto *entry = findChild<QAction *>("menuPianoStepEntry"); entry && entry->isChecked())
        {
            if (const auto midi = PianoPerformanceDialog::typingKeyMidi(event))
            {
                if (!event.isAutoRepeat())
                {
                    const Note pitch = spellPianoPitch(*midi, numberedInputTonic());
                    inputNumberedPitch(pitch.degree, pitch.octave, pitch.accidental);
                }
                return true;
            }
        }
        if (!digit)
            return false;
        if (!event.isAutoRepeat())
            inputNumberedPitch(key - Qt::Key_0, inputOctave_, inputAccidental_);
        return true;
    };
}

void MainWindow::moveNumberedSelection(int key)
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || !resolveNoteDraft())
        return;
    const int count = int(session_.project().score.notes.size());
    const bool canAppend = key == Qt::Key_Right && numberedEditorActive();
    if (count == 0 || (canAppend && selected_ < 0))
        return;
    int index = selected_;
    if (index < 0 || key == Qt::Key_Left || key == Qt::Key_Right)
    {
        const int step = key == Qt::Key_Left || key == Qt::Key_Up ? -1 : 1;
        if (index < 0)
            index = step < 0 ? count : -1;
        // Rests used only to time a chord tone have no visible position on the page.
        do
        {
            index += step;
            if (index < 0 || index >= count)
            {
                if (canAppend)
                    selectNumberedInput(numberedDuration(session_.project().score));
                return;
            }
        } while (session_.project().numberedComposition &&
                 !session_.project().score.notes[std::size_t(index)].hasImageAnchor);
    }
    else
    {
        const auto target = view_->adjacentNumberedRow(index, key == Qt::Key_Up);
        if (!target)
            return;
        if (target->voiceId != activeNumberedVoice_ && !selectNumberedVoice(target->voiceId))
            return;
        index = target->noteIndex;
    }
    view_->setCurrent(index, true);
    selectNote(index, false);
}

void MainWindow::editSelectedNumberedPitch(int key)
{
    if (selected_ < 0 || busy_ || audioLoading_ || notePreviewLoading_ || !resolveNoteDraft())
        return;
    auto score = session_.project().score;
    auto &note = score.notes[std::size_t(selected_)];
    if (key == Qt::Key_Up || key == Qt::Key_Down)
    {
        if (note.degree == 0)
            return;
        note.octave += key == Qt::Key_Up ? 1 : -1;
        if (note.octave < -4 || note.octave > 4)
            return;
    }
    else
    {
        note.degree = key - Qt::Key_0;
        if (note.degree == 0)
        {
            note.octave = note.accidental = 0;
            clearNumberedRestTextAndTies(score, std::size_t(selected_));
        }
    }
    if (note.degree && midiPitch(note, numberedInputTonic(), player_.transpose()) < 0)
    {
        setStatus("messages.domain.pitch_range");
        return;
    }
    note.confidence = 1;
    commitNumberedScore(std::move(score), "ui.editor.notes", selected_, false);
}

void MainWindow::refreshNumberedEditor()
{
    if (!editorToolbar_ || !scoreProperties_ || !keyboardHost_)
        return;
    const bool authored = session_.project().generatedNotation && session_.project().score.editorMinimumBars > 0 &&
                          !session_.project().staffPerformance && !session_.project().audioSource &&
                          session_.project().notationStyle == NotationStyle::Numbered;
    workspaceHeader_->setAuthoring(authored || numberedImageReflow_);
    scoreContextToolbar_->setVisible(!authored && correctionMode_);
    tempo_->parentWidget()->setVisible(session_.project().notationStyle == NotationStyle::Numbered &&
                                       !session_.project().score.notes.empty() &&
                                       !session_.project().staffImagePlayback &&
                                       !session_.project().processing.value("tempoNeedsConfirmation").toBool());
    const QSignalBlocker tempoBlock(tempo_);
    tempo_->setValue(session_.project().score.bpm);
    staffEditToolbar_->setVisible(correctionMode_ && session_.project().staffImagePlayback &&
                                  session_.project().staffPerformance);
    const bool active = numberedEditorActive();
    if (auto *batch = findChild<QPushButton *>("batchEditNotes"))
    {
        const auto &project = session_.project();
        batch->setVisible(correctionMode_ &&
                          (project.staffImagePlayback || project.notationStyle == NotationStyle::Numbered));
        batch->setEnabled(project.staffImagePlayback ? project.staffPerformance.has_value()
                                                     : !project.score.notes.empty());
    }
    if (auto *entry = findChild<QAction *>("menuPianoStepEntry"))
        entry->setEnabled(active || (correctionMode_ && canReflowNumberedImage()));
    for (const auto *name : {"menuInsertNoteBefore", "menuInsertNoteAfter"})
        if (auto *action = findChild<QAction *>(name))
            action->setEnabled(active && selected_ >= 0 && session_.project().score.writtenMeasures.empty() &&
                               session_.project().score.keyChanges.empty());
    if (auto *pickup = findChild<QAction *>("menuNumberedPickup"))
        pickup->setEnabled(active && !session_.project().numberedComposition &&
                           session_.project().score.writtenMeasures.empty());
    const NumberedComposition single{{{1, trText("ui.editor.voice_name").arg(1).toStdString(), {}}}, 2};
    editorToolbar_->voicePanel()->setComposition(
        session_.project().numberedComposition ? *session_.project().numberedComposition : single,
        activeNumberedVoice_);
    const bool entering = active && editorToolbar_->isHidden();
    editorToolbar_->setVisible(active);
    editorToolbar_->setImageEditing(numberedImageReflow_);
    refreshPlaybackWorkspace();
    keyboardHost_->setVisible(active && findChild<QPushButton *>("editorKeyboardToggle")->isChecked());
    keyboardHost_->refreshScore();
    editorInspectorTabs_->setTabVisible(0, active);
    if (entering)
        editorInspectorTabs_->setCurrentIndex(0);
    if (authored || canReflowNumberedImage())
    {
        QSignalBlocker keyBlock(key_), topBlock(meterTop_), bottomBlock(meterBottom_);
        key_->setCurrentIndex(key_->findData(session_.project().score.tonic));
        meterTop_->setValue(session_.project().score.beatsPerBar);
        meterBottom_->setCurrentIndex(meterBottom_->findData(session_.project().score.beatUnit));
    }
    if (active)
    {
        inspectorScroll_->setVisible(findChild<QPushButton *>("editorPropertiesToggle")->isChecked());
        scoreProperties_->setScore(session_.project().score);
        editorToolbar_->retranslate();
        const auto end = numberedDuration(session_.project().score);
        const auto measures = numberedEditorMeasures(session_.project().score);
        const auto requested = std::max(end, numberedInputTick_);
        numberedInputTick_ = end;
        for (const auto &slot : numberedLayout_.slots)
            if ((slot.voiceId == 0 || slot.voiceId == activeNumberedVoice_) && slot.tick >= end &&
                slot.tick <= requested)
                numberedInputTick_ = std::max(numberedInputTick_, slot.tick);
        const int bar = numberedEditorBar(session_.project().score, measures);
        const auto &measure = measures[std::size_t(bar)];
        const auto barTicks = measure.end - measure.start;
        const auto used = std::clamp<std::int64_t>(end - measure.start, 0, barTicks);
        editorToolbar_->setPosition(bar, double(used) / TicksPerQuarter, double(barTicks) / TicksPerQuarter,
                                    selected_ < 0 && end >= measures.back().end);
        const Note *selected = selected_ >= 0 && selected_ < int(session_.project().score.notes.size())
                                   ? &session_.project().score.notes[std::size_t(selected_)]
                                   : nullptr;
        const int duration = selected ? selected->durationTicks : inputDuration_;
        const bool dotted = duration == 1440 || duration == 720 || duration == 360 || duration == 180 ||
                            duration == 90 || duration == 45;
        const int baseDuration = dotted ? duration * 2 / 3 : duration;
        auto *durations = findChild<QPushButton *>("editorDuration480")->group();
        durations->setExclusive(false);
        for (int ticks : {960, 480, 240, 120, 60, 30})
            if (auto *button = findChild<QPushButton *>(qPrintable(QString("editorDuration%1").arg(ticks))))
                button->setChecked(ticks == baseDuration);
        durations->setExclusive(true);
        auto *dot = findChild<QPushButton *>("editorDotted");
        dot->setCheckable(true);
        dot->setChecked(dotted);
        findChild<QPushButton *>("editorLyrics")->setEnabled(selected != nullptr);
        findChild<QPushButton *>("editorDeleteNote")->setEnabled(selected != nullptr);
        auto *tie = findChild<QPushButton *>("editorTie");
        tie->setCheckable(true);
        tie->setChecked(selected && selected->tieToNext);
        tie->setEnabled(selected != nullptr);
        for (const auto *name : {"editorAccent", "editorStaccato"})
        {
            auto *button = findChild<QPushButton *>(name);
            button->setCheckable(true);
            const bool accent = QByteArray(name) == "editorAccent";
            button->setChecked(selected ? (accent ? selected->accent : selected->staccato)
                                        : (accent ? inputAccent_ : inputStaccato_));
        }
        auto *dynamic = findChild<QComboBox *>("numberedDynamics");
        const QSignalBlocker dynamicBlock(dynamic);
        dynamic->setCurrentIndex(selected ? selected->dynamicLevel : inputDynamic_);
    }
    view_->setNumberedEditor(
        numberedLayout_, selected_ < 0 ? numberedInputTick_ : -1, active, activeNumberedVoice_,
        selected_ < 0 && numberedDuration(session_.project().score) > 0 &&
            std::none_of(numberedLayout_.slots.begin(), numberedLayout_.slots.end(),
                         [this](const auto &slot) {
                             return (slot.voiceId == 0 || slot.voiceId == activeNumberedVoice_) &&
                                    slot.tick == numberedInputTick_;
                         }));
}

bool MainWindow::commitNumberedScore(Score score, const char *key, int selection, bool resolveDraft)
{
    const bool imageScore = canReflowNumberedImage();
    if ((!numberedEditorActive() && !session_.project().numberedComposition && !imageScore) || busy_ ||
        audioLoading_ || notePreviewLoading_ || (resolveDraft && !resolveNoteDraft()))
        return false;
    if (imageScore)
    {
        if (score == session_.project().score)
            return true;
        if (score.notes.empty())
            score.editorMinimumBars = std::max(1, score.editorMinimumBars);
        if (!score.notes.empty() && !buildTimeline(score).valid())
        {
            setStatus("ui.editor.structure_unavailable");
            refreshNumberedEditor();
            return false;
        }
        auto before = materialState();
        before.numberedScore = session_.project().score;
        session_.project().score = std::move(score);
        selected_ = selection >= 0 && selection < int(session_.project().score.notes.size()) ? selection : -1;
        commitMaterialEdit(before, key);
        rebuild(true);
        loadingNote_ = true;
        selectNote(selected_, false);
        loadingNote_ = false;
        return true;
    }
    const bool marked = std::any_of(score.notes.begin(), score.notes.end(), [](const Note &note)
                                    { return note.dynamicLevel || note.accent || note.staccato; });
    if (session_.project().numberedComposition || marked)
    {
        auto composition = currentNumberedComposition();
        numberedVoice(composition, activeNumberedVoice_).notes = score.notes;
        return commitNumberedComposition(std::move(score), std::move(composition), activeNumberedVoice_, selection,
                                         key);
    }
    if (score == session_.project().score)
        return true;
    NumberedScoreLayout layout;
    QImage image;
    // Validate and lay out a candidate before changing the live project or undo stack.
    try
    {
        if (numberedBarCount(score) > MaximumEditorBars)
            throw std::runtime_error(trText("ui.editor.bar_limit").toStdString());
        image = renderNumberedScore(score, &layout);
    }
    catch (const std::exception &error)
    {
        setStatusMessage(QString::fromUtf8(error.what()));
        scoreProperties_->setScore(session_.project().score);
        refreshNumberedEditor();
        return false;
    }
    auto before = materialState();
    before.numberedScore = session_.project().score;
    session_.project().score = std::move(score);
    session_.project().image = std::move(image);
    numberedLayout_ = std::move(layout);
    selected_ = selection >= 0 && selection < int(session_.project().score.notes.size()) ? selection : -1;
    commitMaterialEdit(before, key);
    rebuild(true, false);
    loadingNote_ = true;
    selectNote(selected_, false);
    loadingNote_ = false;
    return true;
}

void MainWindow::selectNumberedInput(std::int64_t tick)
{
    if (!numberedEditorActive() || !resolveNoteDraft())
        return;
    numberedInputTick_ = tick;
    selected_ = -1;
    view_->setCurrent(-1, false);
    refreshNumberedEditor();
    view_->setFocus();
}

void MainWindow::inputNumberedPitch(int degree, int octave, int accidental)
{
    if (correctionMode_ && !numberedImageReflow_ && canReflowNumberedImage())
    {
        inputImageNumberedPitch(degree, octave, accidental);
        return;
    }
    if (!numberedEditorActive() || !resolveNoteDraft())
        return;
    auto score = session_.project().score;
    const bool inserting = selected_ < 0;
    if (inserting)
    {
        Note note;
        note.degree = degree;
        note.octave = octave;
        note.accidental = accidental;
        note.durationTicks = inputDuration_;
        note.dynamicLevel = inputDynamic_;
        note.accent = inputAccent_;
        note.staccato = inputStaccato_;
        const auto limit = session_.project().numberedComposition &&
                                   !session_.project().numberedComposition->structure.measures.empty()
                               ? std::int64_t(MaximumEditorBars) * MaximumNoteDurationTicks
                               : 0;
        const bool appended = numberedImageReflow_ ? appendImageEditorNote(score, numberedInputTick_, note)
                                                   : appendNumberedNote(score, numberedInputTick_, note, limit);
        if (!appended)
        {
            setStatus("ui.editor.structure_unavailable");
            return;
        }
    }
    else
    {
        auto &note = score.notes[std::size_t(selected_)];
        note.degree = degree;
        note.octave = octave;
        note.accidental = accidental;
        note.confidence = 1;
        clearNumberedRestTextAndTies(score, std::size_t(selected_));
    }
    if (commitNumberedScore(std::move(score), "ui.editor.notes", selected_) && inserting)
        selectNumberedInput(numberedDuration(session_.project().score));
    view_->setFocus();
}

int MainWindow::numberedInputTonic() const
{
    const auto &score = session_.project().score;
    const std::size_t index = selected_ < 0 ? score.notes.size() : std::size_t(selected_);
    std::size_t change = 0;
    int tonic = score.tonic;
    std::int64_t tick = 0;
    for (std::size_t note = 0; note <= index; ++note)
    {
        while (change < score.keyChanges.size() && score.keyChanges[change].startTick <= tick)
            tonic = score.keyChanges[change++].tonic;
        if (note == score.notes.size())
            break;
        if (score.notes[note].keyOverride >= 0)
            tonic = score.notes[note].keyOverride;
        if (note < index)
            tick += score.notes[note].durationTicks;
    }
    if (const auto &composition = session_.project().numberedComposition;
        composition && !composition->structure.measures.empty())
    {
        const auto measures = numberedMeasures(score, *composition);
        return measures[numberedMeasureAt(measures, selected_ < 0 ? numberedInputTick_ : tick)].tonic;
    }
    return tonic;
}

void MainWindow::inputImageNumberedPitch(int degree, int octave, int accidental)
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || !resolveNoteDraft())
        return;
    auto &score = session_.project().score;
    const auto before = materialState();
    const bool append = selected_ < 0;
    if (append)
    {
        if (score.notes.size() == MaximumScoreNotes || !score.writtenMeasures.empty())
        {
            setStatus("ui.editor.structure_unavailable");
            return;
        }
        Note note;
        note.durationTicks = inputDuration_;
        note.id = int(score.notes.size());
        note.hasImageAnchor = false;
        score.notes.push_back(note);
        numberedImageReflow_ = true;
    }
    const std::size_t index = append ? score.notes.size() - 1 : std::size_t(selected_);
    auto &note = score.notes[index];
    note.degree = degree;
    note.octave = degree == 0 ? 0 : octave;
    note.accidental = degree == 0 ? 0 : accidental;
    note.confidence = 1;
    clearNumberedRestTextAndTies(score, index);
    commitMaterialEdit(before, append ? "ui.product.add_note" : "ui.product.update_note");
    rebuild(true);
    loadingNote_ = true;
    selectNote(selected_, false);
    loadingNote_ = false;
    view_->setCurrent(int(index), append);
    view_->setFocus(Qt::OtherFocusReason);
}

void MainWindow::setNumberedParenthesis(bool opening)
{
    if (!numberedEditorActive() || selected_ < 0 || busy_ || audioLoading_ || notePreviewLoading_ ||
        !resolveNoteDraft())
        return;
    auto score = session_.project().score;
    auto &note = score.notes[std::size_t(selected_)];
    auto &mark = opening ? note.openingParenthesis : note.closingParenthesis;
    mark = !mark;
    if (commitNumberedScore(std::move(score), "ui.editor.parenthesis_changed", selected_, false))
        setStatus("ui.editor.parenthesis_changed");
}

void MainWindow::editNumberedPickup()
{
    if (!numberedEditorActive() || session_.project().numberedComposition ||
        !session_.project().score.writtenMeasures.empty() || busy_ || audioLoading_ || notePreviewLoading_ ||
        !resolveNoteDraft())
        return;
    auto score = session_.project().score;
    const double beatTicks = TicksPerQuarter * 4.0 / score.beatUnit;
    bool accepted = false;
    const double beats = QInputDialog::getDouble(
        this, trText("ui.editor.pickup"), trText("ui.editor.pickup_prompt").arg(score.beatUnit),
        numberedPickupTicks(score) / beatTicks, 0, score.beatsPerBar, 2, &accepted);
    if (!accepted)
        return;
    const int ticks = int(std::lround(beats * beatTicks));
    score.pickupTicks = ticks < ticksPerBar(score) ? ticks : 0;
    if (commitNumberedScore(std::move(score), "ui.editor.pickup", selected_, false))
        view_->setFocus(Qt::OtherFocusReason);
}

void MainWindow::numberedAction(NumberedEditAction action)
{
    using Action = NumberedEditAction;

    if (!numberedEditorActive() || !resolveNoteDraft())
    {
        refreshNumberedEditor();
        return;
    }
    if (action == Action::PianoPerformance)
    {
        openPianoPerformance();
        return;
    }
    if (action == Action::MeasureProperties || action == Action::MeasureRepeat)
    {
        if (!numberedImageReflow_ && numberedPickupTicks(session_.project().score) == 0)
            editNumberedStructure(action == Action::MeasureRepeat);
        else
            setStatus("ui.editor.structure_unavailable");
        return;
    }
    if (action == Action::Append)
    {
        selectNumberedInput(numberedDuration(session_.project().score));
        return;
    }
    if (action == Action::Lyrics)
    {
        editNumberedLyrics();
        return;
    }
    if (action == Action::Rest)
    {
        inputNumberedPitch(0, 0, 0);
        return;
    }
    if (action == Action::DeleteNote)
    {
        removeNote();
        refreshNumberedEditor();
        return;
    }
    auto score = session_.project().score;
    int selection = selected_;
    const auto measures = numberedEditorMeasures(score);
    const int currentBar = numberedEditorBar(score, measures);
    if (action == Action::MeasureRest)
    {
        const int count = int(measures.size());
        QInputDialog target(this);
        target.setObjectName("measureRestDialog");
        target.setWindowTitle(trText("ui.editor.measure_rest"));
        target.setLabelText(trText("ui.editor.measure_rest_target").arg(count));
        target.setInputMode(QInputDialog::IntInput);
        target.setIntRange(1, count);
        target.setIntValue(currentBar + 1);
        target.setOkButtonText(trText("ui.inspector.apply"));
        target.setCancelButtonText(trText("ui.button.cancel"));
        if (target.exec() != QDialog::Accepted)
            return;
        const int bar = target.intValue() - 1;
        const auto &span = measures[std::size_t(bar)];
        if (!replaceNumberedTimeWithRest(score, span.start, int(span.end - span.start)))
        {
            setStatus("ui.editor.structure_unavailable");
            return;
        }
        std::int64_t tick = 0;
        int restIndex = -1;
        for (std::size_t i = 0; i < score.notes.size(); ++i)
        {
            if (tick == span.start)
            {
                restIndex = int(i);
                break;
            }
            tick += score.notes[i].durationTicks;
        }
        if (commitNumberedScore(std::move(score), "ui.editor.measure_rest", restIndex, false))
            selectNote(restIndex, false);
        return;
    }

    if (action == Action::AddBars)
    {
        score.editorMinimumBars = (session_.project().numberedComposition
                                       ? compositionBars(score, *session_.project().numberedComposition)
                                       : numberedBarCount(score)) +
                                  4;
        if (score.editorMinimumBars > MaximumEditorBars)
        {
            setStatus("ui.editor.bar_limit");
            return;
        }
    }
    else if (action == Action::InsertBarBefore || action == Action::InsertBarAfter || action == Action::DeleteBar)
    {
        int bar = currentBar;
        if (action == Action::InsertBarAfter)
            ++bar;
        if (session_.project().numberedComposition)
        {
            try
            {
                auto composition = *session_.project().numberedComposition;
                editCompositionMeasure(score, composition, bar, action == Action::DeleteBar);
                score.notes = numberedVoice(composition, activeNumberedVoice_).notes;
                commitNumberedComposition(std::move(score), std::move(composition), activeNumberedVoice_, -1,
                                          "ui.editor.bars");
            }
            catch (const std::exception &error)
            {
                setStatusMessage(QString::fromUtf8(error.what()));
            }
            return;
        }
        const bool changed =
            action == Action::DeleteBar ? removeNumberedBar(score, bar) : insertNumberedBar(score, bar);
        if (!changed)
        {
            setStatus("ui.editor.structure_unavailable");
            return;
        }
        selection = -1;
    }
    else
    {
        Note input;
        input.durationTicks = inputDuration_;
        input.octave = inputOctave_;
        input.accidental = inputAccidental_;
        input.accent = inputAccent_;
        input.staccato = inputStaccato_;
        auto &note = selected_ >= 0 ? score.notes[std::size_t(selected_)] : input;
        switch (action)
        {
        case Action::Accent:
            note.accent = !note.accent;
            break;
        case Action::Staccato:
            note.staccato = !note.staccato;
            break;
        case Action::Dotted:
            if (note.durationTicks == 1440 || note.durationTicks == 720 || note.durationTicks == 360 ||
                note.durationTicks == 180 || note.durationTicks == 90 || note.durationTicks == 45)
                note.durationTicks = note.durationTicks * 2 / 3;
            else
                note.durationTicks = std::min(MaximumNoteDurationTicks, note.durationTicks * 3 / 2);
            break;
        case Action::Sharp:
            note.accidental = 1;
            break;
        case Action::Flat:
            note.accidental = -1;
            break;
        case Action::Natural:
            note.accidental = 0;
            break;
        case Action::OctaveUp:
            note.octave = std::min(4, note.octave + 1);
            break;
        case Action::OctaveDown:
            note.octave = std::max(-4, note.octave - 1);
            break;
        case Action::Tie:
            note.tieToNext = !note.tieToNext;
            break;
        default:
            return;
        }
        if (selected_ < 0)
        {
            inputDuration_ = std::min(input.durationTicks, MaximumNoteDurationTicks);
            inputOctave_ = input.octave;
            inputAccidental_ = input.accidental;
            inputAccent_ = input.accent;
            inputStaccato_ = input.staccato;
            refreshNumberedEditor();
            return;
        }
    }
    const char *undoKey = "ui.editor.notes";
    if (action == Action::InsertBarBefore || action == Action::InsertBarAfter || action == Action::DeleteBar)
        undoKey = "ui.editor.bars";
    else if (action == Action::Accent || action == Action::Staccato)
        undoKey = "ui.editor.marks";
    commitNumberedScore(std::move(score), undoKey, selection);
}

void MainWindow::editNumberedLyrics()
{
    if (selected_ < 0)
    {
        setStatus("ui.editor.select_note");
        return;
    }
    QDialog dialog(this);
    dialog.setObjectName("numberedLyricsDialog");
    dialog.setWindowTitle(trText("ui.editor.lyrics"));
    dialog.resize(460, 310);
    QVBoxLayout layout(&dialog);
    auto *hint = new QLabel(trText("ui.editor.lyrics_hint").arg(selected_ + 1));
    hint->setWordWrap(true);
    layout.addWidget(hint);
    QPlainTextEdit text;
    text.setObjectName("numberedLyricsText");
    layout.addWidget(&text);
    QLabel count;
    layout.addWidget(&count);
    QDialogButtonBox buttons(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Apply)->setText(trText("ui.inspector.apply"));
    buttons.button(QDialogButtonBox::Cancel)->setText(trText("ui.button.cancel"));
    layout.addWidget(&buttons);
    auto parse = [&text]
    {
        QStringList tokens;
        QString group;
        bool grouping = false;
        const auto input = text.toPlainText();
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, input);
        int previous = 0;
        while (finder.toNextBoundary() != -1)
        {
            const auto token = input.mid(previous, finder.position() - previous);
            previous = finder.position();
            if (token == "(" && !grouping)
            {
                grouping = true;
                continue;
            }
            if (token == ")" && grouping)
            {
                tokens << group;
                group.clear();
                grouping = false;
                continue;
            }
            if (grouping)
            {
                group += token;
                continue;
            }
            if (token.trimmed().isEmpty())
                continue;
            tokens << (token == "%" ? QString() : token == "_" ? QStringLiteral("—") : token);
        }
        if (grouping)
            tokens << group;
        return tokens;
    };
    std::vector<std::size_t> targets;
    for (std::size_t i = std::size_t(selected_); i < session_.project().score.notes.size(); ++i)
        if (session_.project().score.notes[i].degree != 0)
            targets.push_back(i);
    auto update = [&]
    {
        const auto size = parse().size();
        count.setText(trText("ui.editor.lyrics_count").arg(size).arg(targets.size()));
        buttons.button(QDialogButtonBox::Apply)->setEnabled(size > 0 && size <= qsizetype(targets.size()));
    };
    connect(&text, &QPlainTextEdit::textChanged, &dialog, update);
    connect(buttons.button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto tokens = parse();
    auto score = session_.project().score;
    for (qsizetype i = 0; i < tokens.size(); ++i)
    {
        auto &note = score.notes[targets[std::size_t(i)]];
        auto verses = lyricVerses(note);
        if (verses.empty())
            verses.emplace_back();
        verses[0] = tokens[i].toStdString();
        note.lyric = verses[0];
        note.verseLyrics = std::move(verses);
    }
    commitNumberedScore(std::move(score), "ui.editor.lyrics", selected_);
}
} // namespace singlilt
