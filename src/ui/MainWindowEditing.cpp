// Score edits, draft handling, and undo/redo state.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "AccompanimentPanel.h"
#include "MainWindow.h"
#include "MenuIcons.h"
#include "ScoreView.h"
#include "StaffNoteEditor.h"
#include "WorkspaceHeader.h"
#include "application/NumberedCompositionEditing.h"
#include "domain/NumberedPerformance.h"
#include "i18n/LanguageManager.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTextBoundaryFinder>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace singlilt
{
MaterialSelection MainWindow::materialSelection() const
{
    return {selected_,  selectedStaffNote_, activeNumberedVoice_, numberedInputTick_,
            loopStart_, loopEnd_,           loopEditRevision_};
}

MaterialState MainWindow::materialState() const
{
    return session_.history().snapshot(materialSelection());
}

void MainWindow::commitMaterialEdit(const MaterialState &before, const char *key, bool anchorOnly)
{
    session_.history().commit(before, materialSelection(), trText(key), anchorOnly);
}

void MainWindow::restoreMaterialView(const MaterialState &state, bool anchorOnly)
{
    if (anchorOnly)
    {
        selectedStaffNote_ = state.selectedStaffNote;
        refreshStaffAnchorView();
        refreshProjectIdentity();
        return;
    }
    numberedInputTick_ = state.inputTick;
    activeNumberedVoice_ = state.activeVoice;
    selected_ = state.selected;
    selectedStaffNote_ = state.selectedStaffNote;
    // Automatic clamping belongs to the material edit; later explicit loop edits do not.
    if (state.loopRevision == loopEditRevision_)
    {
        loopStart_ = state.loopStart;
        loopEnd_ = state.loopEnd;
    }
    loadingNote_ = true;
    rebuild(true);
    selectNote(selected_, false);
    loadingNote_ = false;
    refreshProjectIdentity();
}
void MainWindow::undoMaterialEdit()
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || !resolveNoteDraft())
        return;
    session_.history().undo();
}
void MainWindow::redoMaterialEdit()
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || !resolveNoteDraft())
        return;
    session_.history().redo();
}
bool MainWindow::hasNoteDraft() const
{
    if (session_.project().staffImagePlayback && session_.project().staffPerformance)
        return !loadingNote_ && staffNoteEditor_ && staffNoteEditor_->hasDraft();
    if (loadingNote_ || selected_ < 0 || selected_ >= int(session_.project().score.notes.size()))
        return false;
    const auto &note = session_.project().score.notes[size_t(selected_)];
    const auto verses = lyricVerses(note);
    const QString a = verses.empty() ? QString() : QString::fromStdString(verses[0]);
    const QString b = verses.size() > 1 ? QString::fromStdString(verses[1]) : QString();
    return degree_->currentData().toInt() != note.degree || octave_->value() != note.octave ||
           accidental_->value() != note.accidental ||
           int(std::lround(duration_->value() * 480)) != note.durationTicks ||
           noteKey_->currentData().toInt() != note.keyOverride || lyricEdit_->text() != a ||
           (!sharedLyric_->isChecked() && lyricBEdit_->text() != b) ||
           sharedLyric_->isChecked() != (verses.size() <= 1) || tie_->isChecked() != note.tieToNext;
}
bool MainWindow::resolveNoteDraft()
{
    if (!hasNoteDraft())
        return true;
    QMessageBox dialog(QMessageBox::Question, trText("ui.product.draft_title"), trText("ui.product.draft_message"),
                       QMessageBox::Apply | QMessageBox::Discard | QMessageBox::Cancel, this);
    dialog.setObjectName("noteDraftConfirmation");
    dialog.setDefaultButton(QMessageBox::Apply);
    bindText(dialog.button(QMessageBox::Apply), "ui.inspector.apply");
    bindText(dialog.button(QMessageBox::Discard), "ui.button.discard");
    bindText(dialog.button(QMessageBox::Cancel), "ui.button.cancel");
    const int choice = dialog.exec();
    if (choice == QMessageBox::Cancel)
        return false;
    if (choice == QMessageBox::Apply)
    {
        if (session_.project().staffImagePlayback && session_.project().staffPerformance)
            return applyStaffInspectorNote();
        updateNote();
        return !hasNoteDraft();
    }
    else
    {
        if (session_.project().staffImagePlayback && session_.project().staffPerformance)
        {
            cancelStaffInspectorNote();
            return true;
        }
        loadingNote_ = true;
        selectNote(selected_, false);
        loadingNote_ = false;
    }
    return true;
}
void MainWindow::removeNote()
{
    if (busy_ || audioLoading_ || notePreviewLoading_)
        return;
    if (session_.project().staffPerformance)
    {
        setStatus(!session_.project().staffImagePlayback &&
                          session_.project().notationStyle == NotationStyle::Numbered
                      ? "ui.staff.numbered_remove_tip"
                      : "ui.staff.guide_only");
        return;
    }
    if (selected_ < 0 || !resolveNoteDraft())
        return;
    if (session_.project().numberedComposition)
    {
        auto score = session_.project().score;
        score.notes.erase(score.notes.begin() + selected_);
        const int next = std::min(selected_, int(score.notes.size()) - 1);
        commitNumberedScore(std::move(score), "ui.product.remove_note", next, false);
        return;
    }
    if (session_.project().score.notes.size() == 1 && (!numberedEditorActive() || numberedImageReflow_))
    {
        showError(QStringLiteral("ui.error.last_note"));
        return;
    }
    // Erasing a note alone would invalidate written measure coverage and timed key anchors.
    if (!session_.project().score.writtenMeasures.empty() || !session_.project().score.keyChanges.empty())
    {
        setStatus("ui.editor.structure_unavailable");
        return;
    }
    const auto before = materialState();
    const size_t removed = size_t(selected_);
    int affected = 0;
    auto &repeats = session_.project().score.repeats;
    for (auto it = repeats.begin(); it != repeats.end();)
    {
        const bool contains = removed >= it->firstNote && removed < it->endNote;
        affected += contains;
        if (removed < it->firstNote)
            --it->firstNote;
        if (removed < it->endNote)
            --it->endNote;
        if (it->firstEndingNote >= 0 && removed < size_t(it->firstEndingNote))
            --it->firstEndingNote;
        if (it->firstEndingNote >= 0 &&
            (size_t(it->firstEndingNote) <= it->firstNote || size_t(it->firstEndingNote) >= it->endNote))
            it->firstEndingNote = -1;
        if (it->firstNote >= it->endNote)
            it = repeats.erase(it);
        else
            ++it;
    }
    session_.project().score.notes.erase(session_.project().score.notes.begin() + selected_);
    selected_ = std::min(selected_, int(session_.project().score.notes.size()) - 1);
    commitMaterialEdit(before, "ui.product.remove_note");
    loadingNote_ = true;
    rebuild(true);
    selectNote(selected_, false);
    loadingNote_ = false;
    if (affected)
        setStatus("ui.product.repeat_adjusted", {QString::number(affected)});
}
void MainWindow::insertNumberedNoteAdjacent(bool before)
{
    if (!numberedEditorActive() || busy_ || audioLoading_ || notePreviewLoading_ || !resolveNoteDraft())
        return;
    if (selected_ < 0)
    {
        setStatus("ui.editor.select_note");
        return;
    }
    auto score = session_.project().score;
    if (score.notes.size() >= MaximumScoreNotes || !score.writtenMeasures.empty() || !score.keyChanges.empty())
    {
        setStatus("ui.editor.structure_unavailable");
        return;
    }
    const int index = selected_ + (before ? 0 : 1);
    Note note;
    note.id = int(score.notes.size());
    note.degree = 0;
    note.durationTicks = inputDuration_;
    note.line = score.notes[std::size_t(selected_)].line;
    note.measure = score.notes[std::size_t(selected_)].measure;
    note.hasImageAnchor = false;
    score.notes.insert(score.notes.begin() + index, note);
    if (index > 0)
        score.notes[std::size_t(index) - 1].tieToNext = false;
    for (auto &repeat : score.repeats)
    {
        if (repeat.firstNote >= std::size_t(index))
            ++repeat.firstNote;
        if (repeat.endNote > std::size_t(index))
            ++repeat.endNote;
        if (repeat.firstEndingNote >= index)
            ++repeat.firstEndingNote;
    }
    if (commitNumberedScore(std::move(score), "ui.product.add_note", index, false))
    {
        setStatus("ui.editor.insert_pitch");
        view_->setFocus(Qt::OtherFocusReason);
    }
}

void MainWindow::insertNote(QPointF position)
{
    if (numberedEditorActive())
        return;
    if (session_.project().staffPerformance)
    {
        setStatus("ui.staff.guide_only");
        return;
    }
    const bool numberedImage = canReflowNumberedImage();
    if (!correctionMode_ || !resolveNoteDraft() ||
        (!numberedImageReflow_ &&
         (position.x() < 0 || position.y() < 0 || position.x() + 18 > session_.project().image.width() ||
          position.y() + 24 > session_.project().image.height())))
        return;
    auto &score = session_.project().score;
    if (score.notes.size() == MaximumScoreNotes ||
        (numberedImage && (!score.writtenMeasures.empty() || !score.keyChanges.empty())))
    {
        setStatus("ui.editor.structure_unavailable");
        return;
    }
    const auto before = materialState();
    Note note;
    note.hasImageAnchor = !numberedImageReflow_;
    if (note.hasImageAnchor)
        note.source = {position.x(), position.y(), 18, 24};
    note.confidence = .5;
    int index = selected_ < 0 ? int(score.notes.size()) : selected_ + 1;
    int reference = selected_;
    if (numberedImage && !numberedImageReflow_)
    {
        // Insert by the printed row and column, not by the previously selected note.
        double nearest = std::numeric_limits<double>::max();
        for (int i = 0; i < int(score.notes.size()); ++i)
        {
            const auto &candidate = score.notes[std::size_t(i)];
            if (!candidate.hasImageAnchor)
                continue;
            const double distance = std::abs(position.y() - candidate.source.y - candidate.source.height / 2);
            if (distance < nearest)
            {
                reference = i;
                nearest = distance;
            }
        }
        if (reference >= 0 && nearest < std::numeric_limits<double>::max())
        {
            const int line = score.notes[std::size_t(reference)].line;
            for (int i = 0; i < int(score.notes.size()); ++i)
            {
                const auto &candidate = score.notes[std::size_t(i)];
                if (!candidate.hasImageAnchor || candidate.line != line)
                    continue;
                reference = i;
                if (position.x() < candidate.source.x + candidate.source.width / 2)
                {
                    index = i;
                    break;
                }
                index = i + 1;
            }
        }
    }
    note.id = int(score.notes.size());
    if (reference >= 0)
    {
        note.line = score.notes[size_t(reference)].line;
        note.measure = score.notes[size_t(reference)].measure;
    }
    score.notes.insert(score.notes.begin() + index, note);
    if (numberedImage && index > 0)
        score.notes[std::size_t(index) - 1].tieToNext = false;
    for (auto &repeat : score.repeats)
    {
        if (repeat.firstNote >= size_t(index))
            ++repeat.firstNote;
        if (repeat.endNote > size_t(index))
            ++repeat.endNote;
        if (repeat.firstEndingNote >= index)
            ++repeat.firstEndingNote;
    }
    selected_ = index;
    commitMaterialEdit(before, "ui.product.add_note");
    loadingNote_ = true;
    rebuild(true);
    selectNote(index, false);
    loadingNote_ = false;
}
void MainWindow::setCorrectionMode(bool correction)
{
    if (correctionMode_ && !correction && !resolveNoteDraft())
    {
        correctionModeButton_->setChecked(true);
        return;
    }
    correctionMode_ = correction;
    if (correction && session_.project().staffImagePlayback)
    {
        playIntent_ = false;
        player_.pause();
        originalAudio_.pause();
    }
    refreshStaffAnchorEditing();
    if (correction && session_.project().staffImagePlayback)
        setStatus("ui.original_playback.drag_help");
    inspectorScroll_->setVisible(correction || (session_.project().staffImagePlayback && selectedStaffNote_ >= 0));
    refreshNumberedEditor();
    if (correction)
        correctionModeButton_->setChecked(true);
    else
        practiceModeButton_->setChecked(true);
    displayedScoreView()->setFocus(Qt::OtherFocusReason);
    QTimer::singleShot(0, view_, [this] { displayedScoreView()->refitIfAutomatic(); });
}
void MainWindow::refreshReviewStatus()
{
    const auto &project = session_.project();
    const auto pending = [](const auto &note) { return needsReview(note.confidence); };
    const auto count = project.staffImagePlayback && project.staffPerformance
                           ? std::ranges::count_if(project.staffPerformance->notes, pending)
                           : std::ranges::count_if(project.score.notes, pending);
    if (reviewStatus_)
    {
        reviewStatus_->setText(trText("ui.product.review_count").arg(count));
        reviewStatus_->setVisible(count > 0);
    }
    if (auto *sidebar = findChild<QPushButton *>("inspectorNextUncertain"))
        sidebar->setVisible(count > 0);
    if (auto *next = findChild<QPushButton *>("nextUncertainNote"))
    {
        next->setEnabled(count > 0);
        next->setVisible(count > 0);
    }
}
void MainWindow::nextUncertainNote()
{
    if (!resolveNoteDraft())
        return;
    setCorrectionMode(true);
    const auto &project = session_.project();
    const auto next = [](const auto &notes, int selected)
    {
        const int count = int(notes.size());
        for (int offset = 1; offset <= count; ++offset)
        {
            const int index = (std::max(-1, selected) + offset) % count;
            if (needsReview(notes[std::size_t(index)].confidence))
                return index;
        }
        return -1;
    };
    if (project.staffImagePlayback && project.staffPerformance)
    {
        const int index = next(project.staffPerformance->notes, selectedStaffNote_);
        if (index >= 0)
        {
            selectStaffNote(index);
            view_->setSelectedStaffNote(index, true);
        }
        return;
    }
    const int index = next(project.score.notes, selected_);
    if (index >= 0)
    {
        selectNote(index, false);
        editorInspectorTabs_->setCurrentIndex(1);
        view_->setCurrent(index, true);
    }
}
void MainWindow::batchEditNotes()
{
    if (!correctionMode_ || busy_ || audioLoading_ || notePreviewLoading_ || !resolveNoteDraft())
        return;
    auto &project = session_.project();
    const bool staff = project.staffImagePlayback && project.staffPerformance;
    const int count = int(staff ? project.staffPerformance->notes.size() : project.score.notes.size());
    const int selected = staff ? selectedStaffNote_ : selected_;
    if (!count || (staff && !canEditOriginalStaff()))
        return;

    QDialog dialog(this);
    dialog.setWindowTitle(trText("ui.batch.title"));
    QFormLayout form(&dialog);
    QSpinBox first, last, semitones;
    first.setObjectName("batchFirst");
    last.setObjectName("batchLast");
    for (auto *field : {&first, &last})
    {
        field->setRange(1, count);
        field->setValue(selected + 1);
    }
    QCheckBox voice(trText("ui.batch.voice"));
    voice.setObjectName("batchVoice");
    voice.setEnabled(!staff || selected >= 0);
    connect(&voice, &QCheckBox::toggled, &first, &QWidget::setDisabled);
    connect(&voice, &QCheckBox::toggled, &last, &QWidget::setDisabled);
    form.addRow(&voice);
    form.addRow(trText("ui.batch.first"), &first);
    form.addRow(trText("ui.batch.last"), &last);
    semitones.setObjectName("batchSemitones");
    semitones.setRange(-24, 24);
    form.addRow(trText("ui.batch.pitch"), &semitones);
    QComboBox duration;
    duration.setObjectName("batchDuration");
    duration.addItem(trText("ui.batch.same"), 0);
    duration.addItem(trText("ui.batch.half"), -1);
    duration.addItem(trText("ui.batch.double"), 1);
    form.addRow(trText("ui.inspector.duration"), &duration);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bindText(buttons.button(QDialogButtonBox::Ok), "ui.inspector.apply");
    bindText(buttons.button(QDialogButtonBox::Cancel), "ui.button.cancel");
    form.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const int shift = semitones.value();
    const int scale = duration.currentData().toInt();
    if (!shift && !scale)
        return;
    const int begin = voice.isChecked() ? 0 : std::min(first.value(), last.value()) - 1;
    const int end = voice.isChecked() ? count : std::max(first.value(), last.value());
    try
    {
        if (staff)
        {
            batchEditStaff(begin, end, voice.isChecked(), shift, scale);
            return;
        }
        auto score = editedNumberedRange(project.score, begin, end, shift, scale);
        if (score == project.score)
            return;
        if (!project.staffPerformance)
        {
            if (!buildTimeline(score, player_.transpose()).valid())
                throw std::invalid_argument("ui.batch.invalid");
            if (numberedEditorActive() || canReflowNumberedImage() || project.numberedComposition)
            {
                commitNumberedScore(std::move(score), "ui.batch.title", begin, false);
                return;
            }
        }
        const auto before = materialState();
        if (project.staffPerformance)
        {
            const auto range = std::span(score.notes).subspan(begin, end - begin);
            auto corrected = correctedNumberedRange(project.score, *project.staffPerformance, begin, range, shift);
            project.score = std::move(corrected.score);
            project.staffPerformance = std::move(corrected.performance);
            selected_ = int(corrected.selectedNote);
        }
        else
        {
            project.score = std::move(score);
            selected_ = begin;
        }
        commitMaterialEdit(before, "ui.batch.title");
        rebuild(true);
        selectNote(selected_, false);
    }
    catch (const std::invalid_argument &)
    {
        showError(trText("ui.batch.invalid"));
    }
    catch (const std::exception &error)
    {
        showError(localizeMessage(QString::fromUtf8(error.what())));
    }
}

void MainWindow::refreshProjectIdentity()
{
    const auto &history = session_.history().stack();
    const QString name =
        session_.path().isEmpty() ? trText("ui.product.unsaved_project") : QFileInfo(session_.path()).fileName();
    if (workspaceHeader_)
        workspaceHeader_->setDocument(QString::fromStdString(session_.project().score.title), session_.path(),
                                      session_.dirty(), history.cleanIndex() < 0);
    setWindowTitle(trText("ui.window.title").arg(QApplication::applicationVersion()) + " — " + name + "[*]");
    setWindowModified(session_.dirty());
    if (undoAction_)
        undoAction_->setEnabled(history.canUndo());
    if (redoAction_)
        redoAction_->setEnabled(history.canRedo());
}
void MainWindow::rememberProject(const QString &path)
{
    QSettings settings;
    auto paths = settings.value("projects/recent").toStringList();
    const QString absolute = QFileInfo(path).absoluteFilePath();
    paths.erase(std::remove_if(paths.begin(), paths.end(), [&absolute](const QString &item)
                               { return item.compare(absolute, Qt::CaseInsensitive) == 0; }),
                paths.end());
    paths.prepend(absolute);
    while (paths.size() > 8)
        paths.removeLast();
    settings.setValue("projects/recent", paths);
    refreshRecentProjects();
}
void MainWindow::refreshRecentProjects()
{
    if (!recentProjects_)
        return;
    recentProjects_->clear();
    const auto paths = QSettings().value("projects/recent").toStringList();
    for (const auto &path : paths)
    {
        auto *action = recentProjects_->addAction(menuIcon(MenuIcon::Score), QFileInfo(path).fileName());
        action->setIconVisibleInMenu(true);
        action->setData(path);
        action->setToolTip(path);
        connect(action, &QAction::triggered, this,
                [this, path]
                {
                    if (QFileInfo::exists(path))
                        openFile(path);
                    else
                    {
                        auto settings = QSettings();
                        auto paths = settings.value("projects/recent").toStringList();
                        paths.removeAll(path);
                        settings.setValue("projects/recent", paths);
                        refreshRecentProjects();
                        setStatus("ui.product.recent_missing", {path});
                    }
                });
    }
    if (paths.isEmpty())
    {
        auto *empty = recentProjects_->addAction(menuIcon(MenuIcon::Recent), trText("ui.product.recent_empty"));
        empty->setIconVisibleInMenu(true);
        empty->setEnabled(false);
    }
}

void MainWindow::editLyrics()
{
    if (session_.project().score.notes.empty() || busy_ || audioLoading_ || notePreviewLoading_ ||
        recognition_.audio().isRunning() || !resolveNoteDraft())
        return;
    if (session_.project().numberedComposition)
    {
        editNumberedLyrics();
        return;
    }
    QDialog dialog(this);
    dialog.setObjectName("songLyricsDialog");
    dialog.setWindowTitle(trText("ui.audio_import.edit_lyrics"));
    dialog.resize(680, 500);
    QVBoxLayout layout(&dialog);
    auto *help = label("ui.audio_import.lyrics_help");
    help->setWordWrap(true);
    layout.addWidget(help);
    QPlainTextEdit text;
    text.setObjectName("songLyricsText");
    layout.addWidget(&text);
    auto *load = new QPushButton(trText("ui.audio_import.load_lyrics"));
    layout.addWidget(load);
    connect(load, &QPushButton::clicked, &dialog,
            [&]
            {
                const auto path = QFileDialog::getOpenFileName(&dialog, trText("ui.audio_import.load_lyrics"), {},
                                                               "Lyrics (*.txt *.lrc)");
                QFile file(path);
                if (file.open(QIODevice::ReadOnly) && file.size() <= 1024 * 1024)
                    text.setPlainText(QString::fromUtf8(file.readAll()));
            });
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString input = text.toPlainText();
    if (input.trimmed().isEmpty())
        return;
    const auto before = materialState();
    QRegularExpression stamps(R"(\[(\d+):(\d+(?:\.\d+)?)\])");
    std::vector<std::pair<double, QString>> lines;
    for (const auto &line : input.split('\n'))
    {
        auto matches = stamps.globalMatch(line);
        while (matches.hasNext())
        {
            const auto match = matches.next();
            QString words = line;
            words.remove(stamps);
            lines.emplace_back(match.captured(1).toDouble() * 60 + match.captured(2).toDouble(), words.trimmed());
        }
    }
    std::sort(lines.begin(), lines.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (auto &note : session_.project().score.notes)
    {
        note.lyric.clear();
        note.verseLyrics = {""};
    }
    auto fill = [this](const QString &words, const std::vector<std::size_t> &notes)
    {
        QStringList syllables;
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, words);
        int previous = 0;
        while (finder.toNextBoundary() != -1)
        {
            const auto word = words.mid(previous, finder.position() - previous);
            previous = finder.position();
            if (word == "_" || word == "~")
                syllables.append(QString());
            else if (!word.trimmed().isEmpty() && !word.front().isPunct())
                syllables.append(word);
        }
        for (int i = 0; i < syllables.size() && i < int(notes.size()); ++i)
        {
            auto &note = session_.project().score.notes[notes[size_t(i)]];
            note.lyric = syllables[i].toStdString();
            note.verseLyrics = {note.lyric};
        }
        if (syllables.size() > int(notes.size()))
            session_.project().warnings.append(trText("ui.audio_import.lyrics_overflow"));
    };
    if (!lines.empty() && session_.project().audioSource)
    {
        for (size_t i = 0; i < lines.size(); ++i)
        {
            std::vector<std::size_t> notes;
            const double end =
                i + 1 < lines.size() ? lines[i + 1].first : session_.project().audioSource->selectedEndSeconds;
            for (const auto &timing : session_.project().audioSource->timings)
                if (timing.startSeconds >= lines[i].first && timing.startSeconds < end &&
                    timing.sourceNoteIndex >= 0 &&
                    timing.sourceNoteIndex < int(session_.project().score.notes.size()) &&
                    session_.project().score.notes[size_t(timing.sourceNoteIndex)].degree != 0)
                    notes.push_back(size_t(timing.sourceNoteIndex));
            fill(lines[i].second, notes);
        }
    }
    else
    {
        std::vector<std::size_t> notes;
        for (size_t i = 0; i < session_.project().score.notes.size(); ++i)
            if (session_.project().score.notes[i].degree != 0 &&
                !(i > 0 && session_.project().score.notes[i - 1].tieToNext))
                notes.push_back(i);
        QString words = input;
        words.remove(stamps);
        fill(words, notes);
        session_.project().warnings.append(trText("ui.audio_import.lyrics_provisional"));
    }
    if (session_.project().audioSource)
        session_.project().audioSource->lyricTimings.clear();
    commitMaterialEdit(before, "ui.product.edit_lyrics");
    rebuild(true);
    selectNote(selected_, false);
}
} // namespace singlilt
