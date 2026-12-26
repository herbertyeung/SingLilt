// Score workspace, playback controls, and import coordination.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "MainWindow.h"
#include "AccompanimentPanel.h"
#include "ClassroomDialog.h"
#include "NewScoreDialog.h"
#include "NotationRenderer.h"
#include "NumberedEditorToolbar.h"
#include "PianoInputPanel.h"
#include "RecognitionPreviewDialog.h"
#include "ScoreView.h"
#include "StaffPageImportDialog.h"
#include "StaffRenderer.h"
#include "WorkspaceHeader.h"
#include "domain/NumberedEditing.h"
#include "domain/NumberedPerformance.h"
#include "i18n/LanguageManager.h"
#include "recognition/LocalStaffRecognizer.h"
#include "recognition/StaffPageSplitter.h"
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QEvent>
#include <QException>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QLockFile>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QUuid>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <stdexcept>

namespace singlilt
{
namespace
{
QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}
QString clockText(double seconds)
{
    int s = std::max(0, int(seconds));
    return QString(trText("ui.format.clock")).arg(s / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
}

} // namespace

void MainWindow::bindText(QObject *object, const char *key, const char *property)
{
    const QByteArray binding = QByteArray("_ui_") + property;
    object->setProperty(binding.constData(), QByteArray(key));
    object->setProperty(property, trText(key));
}
QLabel *MainWindow::label(const char *key)
{
    auto *result = new QLabel;
    bindText(result, key);
    return result;
}
QPushButton *MainWindow::button(const char *key, QBoxLayout *layout)
{
    auto *result = new QPushButton;
    bindText(result, key);
    result->setCursor(Qt::PointingHandCursor);
    layout->addWidget(result);
    return result;
}
QCheckBox *MainWindow::checkBox(const char *key)
{
    auto *result = new QCheckBox;
    bindText(result, key);
    return result;
}
void MainWindow::addTranslatedItem(QComboBox *combo, const char *key, const QVariant &value,
                                   const QStringList &arguments)
{
    QString text = trText(key);
    for (const auto &argument : arguments)
        text = text.arg(argument);
    combo->addItem(text, value);
    combo->setItemData(combo->count() - 1, QByteArray(key), Qt::UserRole + 1);
    combo->setItemData(combo->count() - 1, arguments, Qt::UserRole + 2);
}
void MainWindow::setStatus(const char *key, const QStringList &arguments)
{
    statusSource_ = QString::fromUtf8(key);
    statusArguments_ = arguments;
    statusIsKey_ = true;
    QString text = trText(key);
    for (const auto &argument : arguments)
        text = text.arg(argument);
    status_->setText(text);
    status_->setToolTip(text.toHtmlEscaped());
}
void MainWindow::setStatusMessage(const QString &message)
{
    statusSource_ = message;
    statusArguments_.clear();
    statusIsKey_ = false;
    const auto text = localizeMessage(message);
    status_->setText(text);
    status_->setToolTip(text.toHtmlEscaped());
}
void MainWindow::refreshIssues()
{
    QStringList messages;
    for (const auto &warning : session_.project().warnings)
        messages.append(localizeMessage(warning));
    for (const auto &diagnostic : timeline().diagnostics)
        messages.append(localizeMessage(qs(diagnostic.message)));
    if (session_.project().accompaniment)
    {
        for (const auto &diagnostic : session_.project().accompaniment->diagnostics)
            messages.append(localizeMessage(qs(diagnostic.message)));
        for (const auto &diagnostic :
             validateAccompaniment(session_.project().score, *session_.project().accompaniment))
            messages.append(localizeMessage(qs(diagnostic.message)));
    }
    messages.removeDuplicates();
    issues_->setPlainText(messages.isEmpty() ? trText("ui.validation.ok") : messages.join("\n\n"));
}
void MainWindow::refreshPlaybackText()
{
    play_->setText(trText(playbackActive_ ? "ui.transport.pause" : "ui.transport.play"));
    if (playingNote_ < 0 || playingNote_ >= int(session_.project().score.notes.size()))
    {
        lyric_->setText(trText("ui.transport.ready"));
        verseStatus_->clear();
        return;
    }
    const QString verse = playingVerse_ == 0   ? trText("ui.transport.part_a")
                          : playingVerse_ == 1 ? trText("ui.transport.part_b")
                                               : trText("ui.transport.pass").arg(playingVerse_ + 1);
    const int item = programA_->findData(playingProgram_);
    const QString instrument =
        item >= 0 ? programA_->itemText(item) : trText("ui.instrument.gm").arg(playingProgram_ + 1);
    verseStatus_->setText(trText("ui.format.verse_instrument").arg(verse, instrument));
    const auto &note = session_.project().score.notes[std::size_t(playingNote_)];
    QString text = playingLyric_; // Imported lyrics never pass through translation.
    if (text.isEmpty())
        text = note.degree == 0 ? trText("ui.transport.rest")
                                : trText("ui.format.syllable")
                                      .arg(note.degree)
                                      .arg(trText(qPrintable(QString("ui.note.syllable.%1").arg(note.degree))));
    lyric_->setText(text);
}
void MainWindow::retranslateUi()
{
    if (!languageSelector_ || !status_)
        return;
    // Updating labels must never emit score-edit or seek signals. In particular,
    // do not query PlaybackEngine here: its load worker may hold the audio lock.
    std::vector<std::unique_ptr<QSignalBlocker>> blockers;
    auto objects = findChildren<QObject *>();
    objects.prepend(this);
    for (auto *object : objects)
        if (qobject_cast<QComboBox *>(object))
            blockers.push_back(std::make_unique<QSignalBlocker>(object));
    for (auto *object : objects)
    {
        for (const auto &property : object->dynamicPropertyNames())
            if (property.startsWith("_ui_"))
                object->setProperty(property.mid(4).constData(),
                                    trText(object->property(property.constData()).toByteArray().constData()));
        if (auto *combo = qobject_cast<QComboBox *>(object))
            for (int i = 0; i < combo->count(); ++i)
            {
                const auto key = combo->itemData(i, Qt::UserRole + 1).toByteArray();
                if (key.isEmpty())
                    continue;
                QString text = trText(key.constData());
                for (const auto &argument : combo->itemData(i, Qt::UserRole + 2).toStringList())
                    text = text.arg(argument);
                combo->setItemText(i, text);
            }
        if (auto *table = qobject_cast<QTableWidget *>(object))
        {
            QStringList translated;
            for (const auto &key : table->property("translationHeaders").toStringList())
                translated.append(trText(qPrintable(key)));
            if (!translated.isEmpty())
                table->setHorizontalHeaderLabels(translated);
        }
        if (auto *dialog = qobject_cast<QFileDialog *>(object))
        {
            const bool saving = dialog->property("fileDialogSaving").toBool();
            const int filterIndex = dialog->nameFilters().indexOf(dialog->selectedNameFilter());
            const auto filters = trText(saving ? "ui.dialog.project_filter" : "ui.dialog.open_filter").split(";;");
            dialog->setNameFilters(filters);
            if (filterIndex >= 0 && filterIndex < filters.size())
                dialog->selectNameFilter(filters[filterIndex]);
            dialog->setLabelText(QFileDialog::Accept, trText(saving ? "ui.button.save" : "ui.button.open"));
            dialog->setLabelText(QFileDialog::Reject, trText("ui.button.cancel"));
            dialog->setLabelText(QFileDialog::LookIn, trText("ui.file.look_in"));
            dialog->setLabelText(QFileDialog::FileName, trText("ui.file.name"));
            dialog->setLabelText(QFileDialog::FileType, trText("ui.file.type"));
        }
        if (auto *message = qobject_cast<QMessageBox *>(object))
            if (message->property("messageSource").isValid())
                message->setText(localizeMessage(message->property("messageSource").toString()));
    }
    // Toolbar combos must not retain widths cached for the previous language.
    for (auto *combo : {verseView_, programA_, programB_, audioSource_, languageSelector_})
        combo->updateGeometry();
    if (accompanimentPattern_)
    {
        int width = 0;
        for (int i = 0; i < accompanimentPattern_->count(); ++i)
            width = std::max(
                width, accompanimentPattern_->fontMetrics().horizontalAdvance(accompanimentPattern_->itemText(i)));
        accompanimentPattern_->setMinimumWidth(width + 40);
    }
    languageSelector_->setCurrentIndex(languageSelector_->findData(languageManager_.language()));
    setWindowTitle(trText("ui.window.title").arg(QApplication::applicationVersion()));
    subtitle_->setText(trText("ui.subtitle.score").arg(session_.project().score.notes.size()));
    noteTitle_->setText(
        selected_ >= 0 ? trText("ui.inspector.note").arg(selected_ + 1).arg(session_.project().score.notes.size())
                       : trText("ui.inspector.title"));
    refreshStaffNoteInspector();
    refreshIssues();
    refreshPlaybackText();
    refreshNotationControls();
    QString status = statusIsKey_ ? trText(qPrintable(statusSource_)) : localizeMessage(statusSource_);
    for (const auto &argument : statusArguments_)
        status = status.arg(argument);
    status_->setText(status);
    status_->setToolTip(status.toHtmlEscaped());
    refreshCloudTaskUi();
    refreshPracticeControls();
    refreshAudioTaskUi();
    refreshProjectIdentity();
    refreshReviewStatus();
    refreshRecentProjects();
    if (accompanimentPanel_)
        accompanimentPanel_->retranslateUi();
    if (editorToolbar_)
        editorToolbar_->retranslate();
    if (workspaceHeader_)
        workspaceHeader_->retranslate();
    if (keyboardHost_)
        keyboardHost_->retranslate();
    if (editorInspectorTabs_)
    {
        editorInspectorTabs_->setTabText(0, trText("ui.editor.properties"));
        editorInspectorTabs_->setTabText(1, trText("ui.editor.notes"));
    }
    refreshStaffPageControls();
}
void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
}
QString MainWindow::chooseFile(bool saving)
{
#ifdef Q_OS_WIN
    if (!saving && !QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs))
        return QFileDialog::getOpenFileName(this, trText("ui.dialog.open_title"), {},
                                            trText("ui.dialog.open_filter"));
#endif
    QFileDialog dialog(this);
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    dialog.setProperty("fileDialogSaving", saving);
    bindText(&dialog, saving ? "ui.dialog.save_title" : "ui.dialog.open_title", "windowTitle");
    dialog.setAcceptMode(saving ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
    dialog.setFileMode(saving ? QFileDialog::AnyFile : QFileDialog::ExistingFile);
    dialog.setNameFilters(trText(saving ? "ui.dialog.project_filter" : "ui.dialog.open_filter").split(";;"));
    dialog.setLabelText(QFileDialog::Accept, trText(saving ? "ui.button.save" : "ui.button.open"));
    dialog.setLabelText(QFileDialog::Reject, trText("ui.button.cancel"));
    dialog.setLabelText(QFileDialog::LookIn, trText("ui.file.look_in"));
    dialog.setLabelText(QFileDialog::FileName, trText("ui.file.name"));
    dialog.setLabelText(QFileDialog::FileType, trText("ui.file.type"));
    if (saving)
    {
        dialog.setDefaultSuffix("jpp");
        dialog.selectFile(qs(session_.project().score.title) + ".jpp");
    }
    return dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty() ? dialog.selectedFiles().front()
                                                                                   : QString();
}
void MainWindow::showMessage(const QString &text, const char *titleKey, bool warning)
{
    QMessageBox message(warning ? QMessageBox::Warning : QMessageBox::Information, {}, {}, QMessageBox::Ok, this);
    bindText(&message, titleKey, "windowTitle");
    message.setProperty("messageSource", text);
    message.setText(localizeMessage(text));
    bindText(message.button(QMessageBox::Ok), "ui.button.ok");
    message.exec();
}

MainWindow::MainWindow(LanguageManager &languageManager, ThemeManager &themes, QWidget *parent)
    : QMainWindow(parent), languageManager_(languageManager), themes_(themes),
      session_([this] { return currentProjectPractice(); })
{
    setWindowTitle(trText("ui.window.title").arg(QApplication::applicationVersion()));
    resize(1320, 940);
    setMinimumSize(980, 700);
    setAcceptDrops(true);
    QSettings settings;
    settings_ = loadAppSettings();
    vision_ = settings_.vision;
    connect(&session_, &ProjectSession::statusChanged, this, &MainWindow::setStatus);
    connect(&session_, &ProjectSession::modified, this, &MainWindow::refreshProjectIdentity);
    createUi();
    connect(&session_.history(), &MaterialHistory::aboutToRestore, this,
            [this]
            {
                if (accompanimentPanel_)
                    accompanimentPanel_->reject();
            });
    connect(&session_.history(), &MaterialHistory::restored, this, &MainWindow::restoreMaterialView);
    connect(&session_.history().stack(), &QUndoStack::indexChanged, this,
            [this]
            {
                refreshProjectIdentity();
                // A shorter undo state may have clipped a loop set after the original edit.
                if (!session_.loading() && !session_.dirty() && session_.project().practiceSettings)
                {
                    loopStart_ = session_.project().practiceSettings->loopStart;
                    loopEnd_ = session_.project().practiceSettings->loopEnd;
                }
                session_.scheduleStaffEditRecovery();
                session_.scheduleNumberedDraft();
            });
    metronome_->setChecked(settings_.metronome);
    player_.setOutputBoost(settings_.outputBoost);
    view_->showUncertain(settings_.showMarkers);
    const QString gmPath = settings_.gmSoundFontPath;
    if (!gmPath.isEmpty() && !player_.setGmSoundFontPath(gmPath))
        setStatusMessage(player_.errorString());
    connect(&recognition_, &RecognitionCoordinator::stateChanged, this, &MainWindow::refreshCloudTaskUi);
    connect(&recognition_, &RecognitionCoordinator::attentionRequested, this,
            [this] { QApplication::alert(this, 3000); });
    connect(&recognition_, &RecognitionCoordinator::staffReady, this,
            [this]
            {
                if (localStaffPreview_ && localStaffPreview_->property("rawLocalStaffPreview").toBool())
                {
                    localStaffPreview_->close();
                    previewLocalStaffResult();
                }
            });
    refreshCloudTaskUi();
    audioSource_->setCurrentIndex(settings_.audioBackend == 1 ? 1 : 0);
    QObject::connect(&audioWatcher_, &QFutureWatcher<bool>::finished, this,
                     [this]
                     {
                         audioLoading_ = false;
                         centralWidget()->setEnabled(!busy_);
                         refreshCloudTaskUi();
                         try
                         {
                             playIntent_ = audioWatcher_.result();
                             if (originalAudioMode())
                             {
                                 player_.pause();
                                 playIntent_ = originalAudio_.isPlaying();
                             }
                         }
                         catch (...)
                         {
                             playIntent_ = false;
                         }
                         if (!playIntent_)
                             showError(player_.errorString().isEmpty() ? QStringLiteral("ui.error.audio_load")
                                                                       : player_.errorString());
                         else
                             setStatusMessage(player_.deviceName());
                         updatePlayback();
                     });
    QObject::connect(&watcher_, &QFutureWatcher<RecognitionResult>::finished, this,
                     [this]
                     {
                         setLocalRecognitionBusy(false);
                         auto image = std::move(pendingImage_);
                         try
                         {
                             auto result = watcher_.result();
                             if (result.score.notes.empty())
                             {
                                 const auto path = qs(result.score.imagePath);
                                 setStatus("ui.error.no_notes");
                                 confirmCloudRecognition(std::move(image), path, QFileInfo(path).fileName(),
                                                         RecognitionNotation::Numbered, true);
                                 return;
                             }
                             auto candidate = recognitionProject(result, std::move(image));
                             if (!confirmDiscard())
                                 return;
                             setProject(std::move(candidate), true);
                             setCorrectionMode(true);
                             debugText_ = result.debugText;
                             setStatus("ui.status.recognized",
                                       {QString::number(session_.project().score.notes.size())});
                         }
                         catch (const QUnhandledException &e)
                         {
                             if (const auto original = e.exception())
                             {
                                 try
                                 {
                                     std::rethrow_exception(original);
                                 }
                                 catch (const std::exception &cause)
                                 {
                                     showError(QString::fromUtf8(cause.what()));
                                 }
                                 catch (...)
                                 {
                                     showError(QStringLiteral("ui.error.recognition"));
                                 }
                             }
                             else
                             {
                                 showError(QStringLiteral("ui.error.recognition"));
                             }
                         }
                         catch (const std::exception &e)
                         {
                             showError(QString::fromUtf8(e.what()));
                         }
                         catch (...)
                         {
                             showError(QStringLiteral("ui.error.recognition"));
                         }
                     });
    auto *timer = new QTimer(this);
    QObject::connect(timer, &QTimer::timeout, this, [this] { updatePlayback(); });
    timer->start(25);
    auto *space = new QShortcut(QKeySequence(Qt::Key_Space), this);
    QObject::connect(space, &QShortcut::activated, this,
                     [this]
                     {
                         if (!keyboardHost_ || !keyboardHost_->performing())
                             play_->click();
                     });
    try
    {
        createNumberedProject(NewScoreDialog::initialScore());
    }
    catch (const std::exception &error)
    {
        setStatusMessage(QString::fromUtf8(error.what()));
    }
}
MainWindow::~MainWindow()
{
    keyboardHost_->shutdown();
    if (session_.numberedDraftPending())
        session_.saveNumberedDraft();
    session_.flushStaffRecovery();
    if (classroom_)
        delete classroom_.data();
    recognition_.disconnect(this);
    recognition_.cancelAll();
    restorePendingOriginalSource_ = {};
    originalAudio_.close();
    if (accompanimentPanel_)
        accompanimentPanel_->reject();
    audioWatcher_.waitForFinished();
    player_.stop();
    watcher_.waitForFinished();
}
void MainWindow::setProject(Project project, bool modified, std::optional<NumberedScoreLayout> preparedLayout)
{
    if (keyboardHost_->capturing())
        throw std::runtime_error("ui.piano.finish_first");
    keyboardHost_->resetForProject();
    if (!session_.flushStaffRecovery())
        throw std::runtime_error(status_->text().toStdString());
    if (session_.numberedDraftPending())
        session_.saveNumberedDraft();
    localStaffOriginalImage_ = {};
    staffPageIndex_ = 0;
    if (accompanimentPanel_)
    {
        accompanimentPanel_->reject();
        accompanimentPanel_.clear();
    }
    auditionArrangement_.reset();
    preAuditionMix_.reset();
    preAuditionPlaybackSource_.reset();
    stopPlayback();
    restorePendingOriginalSource_ = {};
    originalAudio_.close();
    if (playbackSource_)
    {
        QSignalBlocker blocker(playbackSource_);
        playbackSource_->setCurrentIndex(0);
        previousOriginalSource_ = 0;
    }
    session_.setLoading(true);
    session_.replace(std::move(project), modified, settings_);
    if (session_.project().score.pickupTicks < 0 && canReflowNumberedImage())
    {
        // Keep a full first bar explicit so later rhythm edits cannot turn it into a pickup on reopen.
        session_.project().score.pickupTicks = inferredNumberedPickupTicks(session_.project().score);
    }
    numberedImageReflow_ = false;
    activeNumberedVoice_ =
        session_.project().numberedComposition ? session_.project().numberedComposition->voices.front().id : 1;
    if (session_.project().numberedComposition)
        session_.project().score.notes = session_.project().numberedComposition->voices.front().notes;
    inputDynamic_ = 0;
    inputAccent_ = inputStaccato_ = false;
    debugText_.clear();
    selected_ = -1;
    selectedStaffNote_ = -1;
    numberedInputTick_ = 0;
    inputDuration_ = TicksPerQuarter;
    inputOctave_ = inputAccidental_ = 0;
    playingNote_ = -1;
    playingVerse_ = -1;
    loopStart_ = loopEnd_ = 0;
    loopEditRevision_ = 0;
    loop_->setChecked(false);
    title_->setText(qs(session_.project().score.title));
    title_->setToolTip(qs(session_.project().score.title));
    key_->setCurrentIndex(session_.project().score.tonic);
    tempo_->setValue(session_.project().score.bpm);
    meterTop_->setValue(session_.project().score.beatsPerBar);
    meterBottom_->setCurrentIndex(meterBottom_->findData(session_.project().score.beatUnit));
    velocity_->setValue(session_.project().score.baseVelocity);
    accentBeats_->setChecked(session_.project().score.accentBeats);
    auto setInstrument = [this](QComboBox *combo, int program)
    {
        int index = combo->findData(program);
        if (index < 0)
        {
            addTranslatedItem(combo, "ui.instrument.gm", program, {QString::number(program + 1)});
            index = combo->count() - 1;
        }
        combo->setCurrentIndex(index);
    };
    setInstrument(programA_, session_.project().staffPerformance
                                 ? session_.project().staffPerformance->primaryProgram
                                 : programForVerse(session_.project().score, 0));
    setInstrument(programB_, session_.project().staffPerformance
                                 ? session_.project().staffPerformance->otherProgram
                                 : programForVerse(session_.project().score, 1));
    verseView_->setCurrentIndex(verseView_->findData(0));
    refreshPracticeControls();
    session_.setLoading(false);
    if (preparedLayout)
        numberedLayout_ = std::move(*preparedLayout);
    const int transpose = session_.project().practiceSettings ? session_.project().practiceSettings->transpose : 0;
    rebuild(false, !preparedLayout.has_value(), transpose);
    if (session_.project().staffImagePlayback)
        staffScoreTabs_->setCurrentIndex(0);
    else if (!session_.project().staffPages.empty() && !session_.project().staffPages.front().sourceImage.isNull())
        staffScoreTabs_->setCurrentIndex(1);
    restoreProjectPractice();
    view_->fitWidth();
    staffSourceView_->fitWidth();
    if (!session_.project().score.notes.empty())
        selectNote(0, false);
    QTimer::singleShot(0, view_,
                       [this]
                       {
                           displayedScoreView()->refitIfAutomatic();
                           if (session_.project().score.editorMinimumBars > 0 && view_->isFittingWidth())
                               view_->verticalScrollBar()->setValue(view_->verticalScrollBar()->minimum());
                       });
    refreshNotationControls();
    refreshProjectIdentity();
    refreshReviewStatus();
    refreshStaffPageControls();
    updatePlayback();
    session_.scheduleNumberedDraft();
}
void MainWindow::rebuild(bool preserve, bool renderNotation, std::optional<int> transpose)
{
    auto pos = preserve ? practicePositionTick() : 0;
    bool wasPlaying = preserve && player_.isPlaying();
    player_.pause();
    try
    {

        if (renderNotation)
            numberedLayout_ = {};
        if (renderNotation && session_.project().generatedNotation && !session_.project().staffImagePlayback &&
            (!session_.project().score.notes.empty() ||
             (!session_.project().staffPerformance &&
              session_.project().notationStyle == NotationStyle::Numbered)))
        {
            if (session_.project().numberedComposition)
                session_.project().image =
                    renderNumberedComposition(session_.project().score, *session_.project().numberedComposition,
                                              activeNumberedVoice_, numberedLayout_);
            else if (session_.project().staffPerformance)
            {
                if (!session_.project().staffPages.empty())
                {
                    auto rendered =
                        renderGrandStaffPages(session_.project().score, *session_.project().staffPerformance,
                                              {session_.project().staffBassClef, session_.project().staffKeyFifths,
                                               session_.project().staffMinor});
                    if (rendered.size() != session_.project().staffPages.size())
                        throw std::runtime_error(trText("messages.pages.invalid_project").toStdString());
                    for (std::size_t index = 0; index < rendered.size(); ++index)
                        session_.project().staffPages[index].renderedImage = std::move(rendered[index]);
                    session_.project().image = session_.project().staffPages.front().renderedImage;
                }
                else
                    session_.project().image =
                        renderGrandStaffScore(session_.project().score, *session_.project().staffPerformance,
                                              {session_.project().staffBassClef, session_.project().staffKeyFifths,
                                               session_.project().staffMinor});
            }
            else if (session_.project().notationStyle == NotationStyle::Staff)
                session_.project().image = renderStaffScore(
                    session_.project().score, {session_.project().staffBassClef, session_.project().staffKeyFifths,
                                               session_.project().staffMinor});
            else
                session_.project().image = renderNumberedScore(
                    session_.project().score,
                    session_.project().score.editorMinimumBars > 0 ? &numberedLayout_ : nullptr);
    }
    const auto playbackScore =
        session_.project().numberedComposition
            ? compositionPlaybackScore(session_.project().score, *session_.project().numberedComposition)
            : session_.project().score;
    session_.rebuildTimeline(playbackScore);
    loopEnd_ = std::min(loopEnd_, timeline().durationTicks);
    loopStart_ = std::min(loopStart_, timeline().durationTicks);
    if (loopStart_ >= loopEnd_)
    {
        loopStart_ = 0;
        loopEnd_ = timeline().durationTicks;
    }
    refreshIssues();
    refreshReviewStatus();
    refreshNumberedImageCanvas();
    refreshNotationControls();
    refreshProjectIdentity();
    view_->setStaffPerformance(session_.project().staffPerformance ? &*session_.project().staffPerformance
                                                                   : nullptr);
    refreshNumberedEditor();
    refreshStaffAnchorEditing();
    refreshStaffPageControls();
    if (!session_.project().staffPages.empty())
        setStaffPage(staffPageIndex_, false);
    position_->setRange(0, int(std::min<int64_t>(timeline().durationTicks, INT_MAX)));
    playingNote_ = -1;
    playingVerse_ = -1;
    if (accompanimentPanel_)
        accompanimentPanel_->setSourceFingerprint(accompanimentFingerprint(session_.project().score));
    const auto &arrangement = auditionArrangement_ ? auditionArrangement_ : session_.project().accompaniment;
    auto settings = arrangement ? arrangement->settings : AccompanimentSettings{};
    if (session_.project().staffPerformance)
    {
        settings = {};
        settings.originalStaff = true;
        settings.chordProgram = session_.project().staffPerformance->primaryProgram;
        settings.bassProgram = session_.project().staffPerformance->otherProgram;
    }
    if (session_.project().numberedComposition)
    {
        settings = {};
        settings.originalStaff = true;
        settings.chordProgram = settings.bassProgram = programForVerse(session_.project().score, 0);
    }
    bool ok = player_.load(playbackScore, timeline(), activeAccompanimentPlan(), settings, transpose);
    auto mix = auditionArrangement_ ? auditionMix_ : session_.project().practiceMix;
    if (!session_.project().staffPerformance &&
        (!arrangement || arrangement->melodyFingerprint != accompanimentFingerprint(session_.project().score)))
        mix.accompanimentEnabled = false;
    if (ok)
        ok = player_.setPracticeMix(mix);
    refreshPracticeControls();
    const bool tempoPending = session_.project().staffPerformance &&
                              session_.project().processing.value("tempoNeedsConfirmation").toBool();
    play_->setEnabled(ok && !playbackScore.notes.empty() && !tempoPending);
    if (!ok && !playbackScore.notes.empty())
        setStatusMessage(player_.errorString());
    player_.seek(pos);
    if (!originalAudioMode())
        refreshSynthPosition(player_.positionTicks());
    playIntent_ = wasPlaying && ok && !tempoPending;
    if (playIntent_ && !player_.play())
    {
        playIntent_ = false;
        setStatusMessage(player_.errorString());
    }
    }
    catch (const std::exception &error)
    {
        playIntent_ = playbackActive_ = false;
        play_->setEnabled(false);
        view_->setCurrent(-1, false);
        setStatusMessage(QString::fromUtf8(error.what()));
    }
}
void MainWindow::selectNote(int index, bool seek)
{
    if (index < 0 || index >= int(session_.project().score.notes.size()))
    {
        selected_ = -1;
        noteTitle_->setStyleSheet({});
        view_->setCurrent(-1, false);
        refreshNumberedEditor();
        if (session_.project().staffPerformance && !session_.project().staffImagePlayback &&
            session_.project().notationStyle == NotationStyle::Numbered)
        {
            for (QWidget *field :
                 std::initializer_list<QWidget *>{degree_, octave_, accidental_, duration_, noteKey_, lyricEdit_,
                                                  lyricBEdit_, sharedLyric_, tie_})
                field->setEnabled(false);
            if (auto *apply = findChild<QPushButton *>("applyNoteChanges"))
                apply->setEnabled(false);
            if (auto *remove = findChild<QPushButton *>("removeNote"))
                remove->setEnabled(false);
            noteTitle_->setText(trText("ui.staff.numbered_unlinked_tip"));
            view_->setCurrent(-1, false);
        }
        return;
    }
    if (seek && !session_.project().staffPages.empty() &&
        session_.project().score.notes[std::size_t(index)].pageIndex != staffPageIndex_)
        setStaffPage(session_.project().score.notes[std::size_t(index)].pageIndex);
    if ((selected_ != index || seek) && !loadingNote_ && !resolveNoteDraft())
    {
        view_->setCurrent(selected_, false);
        return;
    }
    selected_ = index;
    const auto &n = session_.project().score.notes[size_t(index)];
    noteTitle_->setStyleSheet(needsReview(n.confidence) ? "color: palette(bright-text);" : "");
    noteTitle_->setText(
        QString(trText("ui.inspector.note")).arg(index + 1).arg(session_.project().score.notes.size()));
    degree_->setCurrentIndex(degree_->findData(n.degree));
    octave_->setValue(n.octave);
    accidental_->setValue(n.accidental);
    duration_->setValue(n.durationTicks / 480.0);
    noteKey_->setCurrentIndex(noteKey_->findData(n.keyOverride));
    const auto verses = lyricVerses(n);
    lyricEdit_->setText(verses.empty() ? QString() : qs(verses[0]));
    lyricBEdit_->setText(verses.size() > 1 ? qs(verses[1]) : QString());
    sharedLyric_->setChecked(verses.size() <= 1);
    lyricBEdit_->setDisabled(sharedLyric_->isChecked());
    tie_->setChecked(n.tieToNext);
    view_->setCurrent(index, false);
    refreshNumberedEditor();
    const bool editable =
        !session_.project().staffPerformance ||
        (!session_.project().staffImagePlayback && session_.project().notationStyle == NotationStyle::Numbered);
    for (QWidget *field : std::initializer_list<QWidget *>{degree_, octave_, accidental_, duration_, noteKey_,
                                                           lyricEdit_, lyricBEdit_, sharedLyric_, tie_})
        field->setEnabled(editable);
    if (auto *apply = findChild<QPushButton *>("applyNoteChanges"))
        apply->setEnabled(editable);
    if (auto *remove = findChild<QPushButton *>("removeNote"))
    {
        remove->setEnabled(!session_.project().staffPerformance);
        remove->setToolTip(session_.project().staffPerformance && editable ? trText("ui.staff.numbered_remove_tip")
                                                                           : QString());
    }
    if (session_.project().numberedComposition)
        noteKey_->setEnabled(false);
    if (seek)
    {
        const int verse = verseView_->currentData().toInt();
        auto it = std::find_if(timeline().events.begin(), timeline().events.end(),
                               [index, verse](const auto &e)
                               { return e.sourceNoteIndex == size_t(index) && e.verseIndex == verse; });
        if (it == timeline().events.end())
            it = std::find_if(timeline().events.begin(), timeline().events.end(),
                              [index](const auto &e) { return e.sourceNoteIndex == size_t(index); });
        if (it != timeline().events.end())
        {
            seekPracticeTick(it->startTick);
            if (!keyboardHost_->performing() && (!player_.isPlaying() || !player_.practiceMix().melodyEnabled) &&
                !originalAudio_.isPlaying())
            {
                const int pitch = it->midiPitch < 0 ? -1 : it->midiPitch + transpose_->value();
                if (player_.previewNote(pitch, it->program, session_.project().score.baseVelocity))
                {
                    notePreviewLoading_ = true;
                    refreshCloudTaskUi();
                    centralWidget()->setEnabled(false);
                    setStatus("ui.classroom.loading_audio");
                }
            }
        }
    }
}
void MainWindow::updateNote()
{
    const bool numberedPerformance = session_.project().staffPerformance &&
                                     !session_.project().staffImagePlayback &&
                                     session_.project().notationStyle == NotationStyle::Numbered;
    if (session_.project().staffPerformance && !numberedPerformance)
    {
        setStatus("ui.staff.guide_only");
        return;
    }
    if (selected_ < 0 ||
        (!hasNoteDraft() && session_.project().score.notes[size_t(selected_)].confidence.value_or(1.0) >= 1))
        return;
    const auto before = materialState();
    auto n = session_.project().score.notes[size_t(selected_)];
    n.degree = degree_->currentData().toInt();
    n.octave = octave_->value();
    n.accidental = accidental_->value();
    n.durationTicks = int(std::lround(duration_->value() * 480));
    n.keyOverride = noteKey_->currentData().toInt();
    auto verses = lyricVerses(n);
    if (sharedLyric_->isChecked())
        verses = {lyricEdit_->text().toStdString()};
    else
    {
        verses.resize(std::max<std::size_t>(2, verses.size()));
        verses[0] = lyricEdit_->text().toStdString();
        verses[1] = lyricBEdit_->text().toStdString();
    }
    n.verseLyrics = std::move(verses);
    QStringList legacyLines;
    for (const auto &verse : n.verseLyrics)
        legacyLines.append(qs(verse));
    n.lyric = legacyLines.join('\n').toStdString();
    n.tieToNext = tie_->isChecked();
    n.confidence = 1;
    if (session_.project().numberedComposition)
    {
        auto score = session_.project().score;
        score.notes[std::size_t(selected_)] = std::move(n);
        clearNumberedRestTextAndTies(score, std::size_t(selected_));
        commitNumberedScore(std::move(score), "ui.product.update_note", selected_, false);
        return;
    }
    if (numberedPerformance)
    {
        try
        {
            auto corrected = correctedNumberedGuide(session_.project().score, *session_.project().staffPerformance,
                                                    std::size_t(selected_), std::move(n));
            session_.project().score = std::move(corrected.score);
            session_.project().staffPerformance = std::move(corrected.performance);
            selected_ = int(corrected.selectedNote);
        }
        catch (const std::exception &error)
        {
            showError(QString::fromUtf8(error.what()));
            return;
        }
    }
    else
    {
        session_.project().score.notes[std::size_t(selected_)] = std::move(n);
        if (session_.project().notationStyle == NotationStyle::Numbered)
            clearNumberedRestTextAndTies(session_.project().score, std::size_t(selected_));
    }
    commitMaterialEdit(before, "ui.product.update_note");
    rebuild(true);
    selectNote(selected_, false);
}
void MainWindow::refreshSynthPosition(std::int64_t tick)
{
    if (!position_->isSliderDown())
        position_->setValue(int(tick));
    time_->setText(trText("ui.format.range")
                       .arg(clockText(timeline().secondsAtTick(tick)), clockText(timeline().durationSeconds())));
}
void MainWindow::updatePlayback()
{
    if (originalAudio_.isLoading())
        return;
    if (player_.isPreviewLoading())
        return;
    if (notePreviewLoading_)
    {
        notePreviewLoading_ = false;
        refreshCloudTaskUi();
        centralWidget()->setEnabled(!busy_ && !audioLoading_);
        setStatusMessage(player_.errorString().isEmpty() ? player_.deviceName() : player_.errorString());
    }
    if (audioLoading_)
        return;
    if (originalAudioMode())
    {
        updateOriginalPlayback();
        return;
    }
    auto tick = player_.positionTicks();
    bool active = player_.isPlaying();
    if (session_.project().staffPerformance)
    {
        const auto event = timeline().eventIndexAtTick(tick);
        std::int64_t sourceTick = 0;
        if (event)
        {
            const auto &current = timeline().events[*event];
            for (std::size_t index = 0; index < current.sourceNoteIndex; ++index)
                sourceTick += session_.project().score.notes[index].durationTicks;
            sourceTick += tick - current.startTick;
        }
        if (active && staffAutoPage_ && staffAutoPage_->isChecked() && !session_.project().staffPages.empty())
            for (std::size_t page = 0; page < session_.project().staffPages.size(); ++page)
                if (sourceTick >= session_.project().staffPages[page].startTick &&
                    sourceTick < session_.project().staffPages[page].endTick && int(page) != staffPageIndex_)
                {
                    setStaffPage(int(page));
                    break;
                }
        view_->setStaffCurrent(sourceTick, active, session_.project().practiceMix.melodyEnabled,
                               session_.project().practiceMix.accompanimentEnabled,
                               session_.project().staffImagePlayback && active);
    }
    const auto audioError = player_.errorString();
    if (!audioError.isEmpty() && audioError != lastAudioError_)
    {
        setStatusMessage(audioError);
        playIntent_ = false;
    }
    lastAudioError_ = audioError;
    if (playIntent_ && loop_->isChecked() && loopEnd_ > loopStart_ && tick >= loopEnd_)
    {
        player_.seek(loopStart_);
        if (!active)
            playIntent_ = player_.play();
        tick = player_.positionTicks();
        active = player_.isPlaying();
    }
    if (!active && tick >= timeline().durationTicks)
        playIntent_ = false;
    if (active != playbackActive_ && session_.project().staffImagePlayback)
        refreshStaffAnchorEditing();
    playbackActive_ = active;
    play_->setText(trText(active ? "ui.transport.pause" : "ui.transport.play"));
    refreshSynthPosition(tick);
    const bool editing = !active && correctionMode_ &&
                         session_.project().notationStyle == NotationStyle::Numbered &&
                         (selected_ >= 0 || numberedEditorActive() || canReflowNumberedImage());
    auto event = timeline().eventIndexAtTick(tick);
    if (event)
    {
        const auto &occurrence = timeline().events[*event];
        int index = int(occurrence.sourceNoteIndex);
        if (index != playingNote_ || occurrence.verseIndex != playingVerse_)
        {
            playingNote_ = index;
            playingVerse_ = occurrence.verseIndex;
            {
                QSignalBlocker blocker(verseView_);
                while (verseView_->count() <= playingVerse_)
                    addTranslatedItem(verseView_, "ui.transport.pass", verseView_->count(),
                                      {QString::number(verseView_->count() + 1)});
                verseView_->setCurrentIndex(verseView_->findData(playingVerse_));
            }
            playingProgram_ = occurrence.program;
            playingLyric_ = qs(occurrence.lyric);
            refreshPlaybackText();
        }
    }
    // A paused transport must not move the editor selection back to the playback position.
    if (editing)
        view_->setCurrent(selected_, false);
    else if (event)
        view_->setCurrent(playingNote_, active);
}
void MainWindow::togglePlayback()
{
    if (keyboardHost_->capturing())
        return;
    keyboardHost_->releaseAudio();
    if (originalAudio_.isLoading())
    {
        setStatus("ui.status.loading_audio");
        return;
    }
    if (busy_ || audioLoading_)
        return;
    if (correctionMode_ && session_.project().staffImagePlayback && !resolveNoteDraft())
        return;
    if (playbackSource_ && playbackSource_->currentData().toInt() > 0)
    {
        player_.pause();
        if (!originalAudio_.isOpen())
        {
            setStatus("ui.audio_import.no_original");
            return;
        }
        playIntent_ = originalAudio_.isPlaying() ? false : true;
        const bool ok = playIntent_ ? originalAudio_.play() : originalAudio_.pause();
        if (!ok)
        {
            playIntent_ = false;
            setStatusMessage(originalAudio_.errorString());
        }
        return;
    }
    originalAudio_.pause();
    if (player_.isPlaying())
    {
        playIntent_ = false;
        player_.pause();
        return;
    }
    playIntent_ = false;
    audioLoading_ = true;
    centralWidget()->setEnabled(false);
    refreshCloudTaskUi();
    playbackActive_ = false;
    setStatus(player_.audioBackend() == AudioBackend::SampledPiano ? "ui.status.loading_piano"
                                                                   : "ui.status.loading_midi");
    audioWatcher_.setFuture(QtConcurrent::run([this] { return player_.play(); }));
}
void MainWindow::seekVerse(int verse)
{
    if (session_.loading() || timeline().events.empty())
        return;
    auto it = std::find_if(timeline().events.begin(), timeline().events.end(),
                           [this, verse](const auto &event) {
                               return event.verseIndex == verse && selected_ >= 0 &&
                                      event.sourceNoteIndex == size_t(selected_);
                           });
    if (it == timeline().events.end())
        it = std::find_if(timeline().events.begin(), timeline().events.end(),
                          [verse](const auto &event) { return event.verseIndex == verse; });
    if (it == timeline().events.end())
    {
        QSignalBlocker blocker(verseView_);
        verseView_->setCurrentIndex(std::max(0, playingVerse_));
        setStatus("ui.status.no_pass");
        return;
    }
    player_.seek(it->startTick);
    selectNote(int(it->sourceNoteIndex), false);
    updatePlayback();
    view_->setCurrent(int(it->sourceNoteIndex), true);
}
void MainWindow::updateVersePrograms()
{
    if (session_.loading())
        return;
    if (session_.project().staffPerformance)
    {
        AccompanimentSettings settings;
        settings.originalStaff = true;
        settings.chordProgram = programA_->currentData().toInt();
        settings.bassProgram = programB_->currentData().toInt();
        if (!player_.setAccompanimentSettings(settings))
        {
            setStatusMessage(player_.errorString());
            refreshNotationControls();
            return;
        }
        session_.project().staffPerformance->primaryProgram = settings.chordProgram;
        session_.project().staffPerformance->otherProgram = settings.bassProgram;
        session_.markModified();
        return;
    }
    if (session_.project().score.versePrograms.size() < 2)
        session_.project().score.versePrograms.resize(2, programForVerse(session_.project().score, 0));
    session_.project().score.versePrograms[0] = programA_->currentData().toInt();
    session_.project().score.versePrograms[1] = programB_->currentData().toInt();
    session_.markModified();
    rebuild(true);
}
bool MainWindow::confirmDiscard()
{
    if (!resolveNoteDraft())
        return false;
    if (!session_.dirty())
        return true;
    QMessageBox message(QMessageBox::Question, {}, {},
                        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    bindText(&message, "ui.dialog.unsaved_title", "windowTitle");
    bindText(&message, "ui.dialog.unsaved_message");
    bindText(message.button(QMessageBox::Save), "ui.button.save");
    bindText(message.button(QMessageBox::Discard), "ui.button.discard");
    bindText(message.button(QMessageBox::Cancel), "ui.button.cancel");
    message.setDefaultButton(QMessageBox::Save);
    const auto answer = message.exec();
    if (answer == QMessageBox::Cancel)
        return false;
    if (answer == QMessageBox::Save)
    {
        save();
        return !session_.dirty();
    }
    return session_.clearNumberedDraft();
}
void MainWindow::openFile(const QString &path)
{
    if (path.endsWith(".musicxml", Qt::CaseInsensitive) || path.endsWith(".xml", Qt::CaseInsensitive))
    {
        importMusicXml(path);
        return;
    }
    if (path.endsWith(".mp3", Qt::CaseInsensitive) || path.endsWith(".wav", Qt::CaseInsensitive))
    {
        openAudioImport(path);
        return;
    }
    if (busy_ || audioLoading_ || notePreviewLoading_ || recognition_.audio().isRunning())
        return;
    try
    {
        if (path.endsWith(".jpp", Qt::CaseInsensitive))
        {
            if (!session_.open(
                    path, hasNoteDraft(), [this] { return confirmDiscard(); },
                    [this](Project project) { setProject(std::move(project)); }))
                return;
            setCorrectionMode(true);
            rememberProject(session_.path());
            refreshProjectIdentity();
            return;
        }
        QImageReader reader(path);
        reader.setAutoTransform(true);
        auto size = reader.size();
        if (size.width() > 12000 || size.height() > 20000 || qint64(size.width()) * size.height() > 50000000)
            throw std::runtime_error("ui.error.image_large");
        auto image = reader.read();
        if (image.isNull())
            throw std::runtime_error(reader.errorString().toStdString());
        recognize(image, path);
    }
    catch (const std::exception &e)
    {
        showError(QString::fromUtf8(e.what()));
    }
}
void MainWindow::setLocalRecognitionBusy(bool busy)
{
    busy_ = busy;
    centralWidget()->setEnabled(!busy);
    import_->setEnabled(!busy);
    refreshCloudTaskUi();
}

void MainWindow::stopPlayback()
{
    playIntent_ = false;
    player_.stop();
}

bool MainWindow::preparePianoAudio()
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || classroom_)
        return false;
    playIntent_ = false;
    player_.releaseAudioDevice();
    originalAudio_.pause();
    updatePlayback();
    return true;
}

bool MainWindow::canRecordPiano() const
{
    return numberedEditorActive() && !isRecognizing() && !audioLoading_ && !notePreviewLoading_;
}

void MainWindow::setPianoCaptureActive(bool active)
{
    menuBar()->setEnabled(!active);
    workspaceHeader_->setEnabled(!active);
    setAcceptDrops(!active);
    if (active)
    {
        editorToolbar_->hide();
        inspectorScroll_->hide();
    }
    else
        refreshNumberedEditor();
}

void MainWindow::recognize(QImage image, QString path)
{
    if (busy_ || audioLoading_)
        return;
    auto pages = splitStaffPageInputs(image, QFileInfo(path).fileName(), 0);
    if (pages.size() > 1)
    {
        StaffPageImportDialog order(std::move(pages), this);
        if (order.exec() == QDialog::Accepted)
            startLocalStaffRecognitionPages(order.orderedPages(), QFileInfo(path).fileName());
        return;
    }
    if (hasStaffLines(image))
    {
        startLocalStaffRecognition(std::move(image), std::move(path));
        return;
    }
    stopPlayback();
    pendingImage_ = image;
    setLocalRecognitionBusy(true);
    setStatus("ui.status.recognizing_local");
    watcher_.setFuture(QtConcurrent::run([image, path] { return LocalRecognizer::recognize(image, path); }));
}
void MainWindow::configureCloud()
{
    openOptions(3);
}
void MainWindow::startCloudRecognition()
{
    if (busy_ || audioLoading_ || recognition_.cloudPending() || recognition_.staffPending())
        return;
    if (session_.project().staffPages.size() > 1)
    {
        showError("ui.pages.ai_single_page");
        return;
    }
    auto source = localStaffOriginalImage_;
    if (session_.project().staffPages.size() == 1 && !session_.project().staffPages.front().sourceImage.isNull())
        source = session_.project().staffPages.front().sourceImage;
    if (session_.project().processing.value("local").toBool() && source.isNull())
    {
        showError("ui.local_staff.ai_source_missing");
        return;
    }
    const auto sourceLabel = session_.project().score.title.empty() ? qs(session_.project().score.imagePath)
                                                                    : qs(session_.project().score.title);
    confirmCloudRecognition(
        source.isNull() ? session_.project().image : source, qs(session_.project().score.imagePath), sourceLabel,
        session_.project().notationStyle == NotationStyle::Staff ? RecognitionNotation::Staff
                                                                 : RecognitionNotation::Numbered,
        false);
}
void MainWindow::editRepeats()
{
    if (session_.project().numberedComposition)
    {
        setStatus("ui.editor.structure_unavailable");
        return;
    }
    if (session_.project().staffPerformance)
    {
        setStatus("ui.staff.guide_only");
        return;
    }
    if (busy_ || audioLoading_ || notePreviewLoading_ || recognition_.audio().isRunning() || !resolveNoteDraft())
        return;
    QDialog d(this);
    bindText(&d, "ui.dialog.repeat_title", "windowTitle");
    d.resize(650, 350);
    QVBoxLayout l(&d);
    QLabel hint;
    bindText(&hint, "ui.dialog.repeat_hint");
    hint.setWordWrap(true);
    l.addWidget(&hint);
    QTableWidget table(0, 4);
    table.setProperty("translationHeaders", QStringList{"ui.dialog.repeat_start", "ui.dialog.repeat_end",
                                                        "ui.dialog.repeat_count", "ui.dialog.repeat_first"});
    table.setHorizontalHeaderLabels({trText("ui.dialog.repeat_start"), trText("ui.dialog.repeat_end"),
                                     trText("ui.dialog.repeat_count"), trText("ui.dialog.repeat_first")});
    table.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    for (const auto &r : session_.project().score.repeats)
    {
        int row = table.rowCount();
        table.insertRow(row);
        int values[] = {int(r.firstNote) + 1, int(r.endNote), r.count,
                        r.firstEndingNote < 0 ? 0 : r.firstEndingNote + 1};
        for (int c = 0; c < 4; ++c)
            table.setItem(row, c, new QTableWidgetItem(QString::number(values[c])));
    }
    l.addWidget(&table);
    QHBoxLayout actions;
    auto *add = button("ui.dialog.repeat_add", &actions);
    auto *remove = button("ui.dialog.repeat_remove", &actions);
    l.addLayout(&actions);
    QObject::connect(add, &QPushButton::clicked, &d,
                     [&]
                     {
                         int row = table.rowCount();
                         table.insertRow(row);
                         int values[] = {std::max(1, selected_ + 1), int(session_.project().score.notes.size()), 2,
                                         0};
                         for (int c = 0; c < 4; ++c)
                             table.setItem(row, c, new QTableWidgetItem(QString::number(values[c])));
                     });
    QObject::connect(remove, &QPushButton::clicked, &d,
                     [&]
                     {
                         if (table.currentRow() >= 0)
                             table.removeRow(table.currentRow());
                     });
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bindText(buttons.button(QDialogButtonBox::Ok), "ui.button.ok");
    bindText(buttons.button(QDialogButtonBox::Cancel), "ui.button.cancel");
    l.addWidget(&buttons);
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    if (d.exec() != QDialog::Accepted)
        return;
    auto copy = session_.project().score;
    copy.repeats.clear();
    for (int row = 0; row < table.rowCount(); ++row)
    {
        int v[4];
        for (int c = 0; c < 4; ++c)
            v[c] = table.item(row, c) ? table.item(row, c)->text().toInt() : 0;
        if (v[0] < 1 || v[1] < v[0] || v[1] > int(copy.notes.size()) || v[2] < 2 || v[2] > 8 || v[3] < 0)
        {
            showError(QStringLiteral("ui.error.repeat_range"));
            return;
        }
        copy.repeats.push_back({size_t(v[0] - 1), size_t(v[1]), v[2], v[3] - 1});
    }
    if (!buildTimeline(copy).valid())
    {
        showError(QStringLiteral("ui.error.repeat_structure"));
        return;
    }
    if (scoreToJson(copy) == scoreToJson(session_.project().score))
        return;
    const auto before = materialState();
    session_.project().score = std::move(copy);
    commitMaterialEdit(before, "ui.product.edit_repeats");
    rebuild(true);
}
void MainWindow::showError(const QString &text)
{
    setStatusMessage(text);
    showMessage(text, "ui.app.name", true);
}
void MainWindow::closeEvent(QCloseEvent *e)
{
    if (!keyboardHost_->finishForClose())
    {
        e->ignore();
        return;
    }
    if (busy_ || audioLoading_)
    {
        showMessage("ui.dialog.wait", "ui.dialog.processing", false);
        e->ignore();
        return;
    }
    if (recognition_.audio().isRunning())
    {
        QMessageBox confirmation(QMessageBox::Question, trText("ui.audio_import.exit_title"),
                                 trText("ui.audio_import.exit_running"), QMessageBox::Yes | QMessageBox::No, this);
        confirmation.setObjectName("audioExitConfirmation");
        confirmation.setDefaultButton(QMessageBox::No);
        if (confirmation.exec() != QMessageBox::Yes)
        {
            e->ignore();
            return;
        }
    }
    if (recognition_.cloud().isRunning())
    {
        QMessageBox confirmation(QMessageBox::Question, trText("ui.cloud.exit_title"),
                                 trText("ui.cloud.exit_running").arg(recognition_.cloud().sourceLabel()),
                                 QMessageBox::Yes | QMessageBox::No, this);
        confirmation.setObjectName("cloudExitConfirmation");
        confirmation.setTextFormat(Qt::PlainText);
        bindText(confirmation.button(QMessageBox::Yes), "ui.cloud.abort_exit");
        bindText(confirmation.button(QMessageBox::No), "ui.cloud.keep_waiting");
        confirmation.setDefaultButton(QMessageBox::No);
        if (confirmation.exec() != QMessageBox::Yes)
        {
            e->ignore();
            return;
        }
    }
    if (recognition_.staff().isRunning())
    {
        QMessageBox confirmation(QMessageBox::Question, trText("ui.local_staff.exit_title"),
                                 trText("ui.local_staff.exit_running").arg(recognition_.staff().sourceLabel()),
                                 QMessageBox::Yes | QMessageBox::No, this);
        confirmation.setObjectName("localStaffExitConfirmation");
        confirmation.setDefaultButton(QMessageBox::No);
        if (confirmation.exec() != QMessageBox::Yes)
        {
            e->ignore();
            return;
        }
    }
    if (confirmDiscard())
    {
        if (!session_.flushStaffRecovery())
        {
            showError(status_->text());
            e->ignore();
            return;
        }
        if (classroom_ && !classroom_->close())
        {
            e->ignore();
            return;
        }
        if (session_.numberedDraftPending())
            session_.saveNumberedDraft();
        recognition_.cancelAll();
        restorePendingOriginalSource_ = {};
        originalAudio_.close();
        player_.stop();
        e->accept();
    }
    else
        e->ignore();
}
void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}
void MainWindow::dropEvent(QDropEvent *e)
{
    if (!e->mimeData()->urls().isEmpty())
        openFile(e->mimeData()->urls().first().toLocalFile());
}
} // namespace singlilt
