// Workspace menus, actions, and shortcuts.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "ClassroomDialog.h"
#include "MainWindow.h"
#include "PianoInputPanel.h"
#include "MenuIcons.h"
#include "OptionsDialog.h"
#include "ScoreView.h"
#include "ThemeManager.h"
#include "audio/WaveRenderer.h"
#include "i18n/LanguageManager.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDate>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QJsonObject>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace singlilt
{
void MainWindow::createMenus()
{
    const auto menu = [this](const char *key, const char *name)
    {
        auto *result = menuBar()->addMenu(trText(key));
        result->setObjectName(name);
        bindText(result, key, "title");
        return result;
    };
    const auto action = [this](QMenu *menu, const char *key, const char *name, MenuIcon icon, const auto &callback)
    {
        auto *result = menu->addAction(trText(key));
        result->setObjectName(name);
        result->setIcon(menuIcon(icon));
        result->setIconVisibleInMenu(true);
        bindText(result, key);
        connect(result, &QAction::triggered, this, callback);
        return result;
    };
    const auto submenu = [this](QMenu *parent, const char *key, const char *name, MenuIcon icon)
    {
        auto *result = parent->addMenu(menuIcon(icon), trText(key));
        result->setObjectName(name);
        result->menuAction()->setIconVisibleInMenu(true);
        bindText(result, key, "title");
        return result;
    };
    const auto click = [this](const char *name)
    {
        if (busy_ || audioLoading_ || notePreviewLoading_)
            return;
        if (auto *button = findChild<QPushButton *>(name))
            button->click();
    };
    auto *file = menu("ui.menu.file", "fileMenu");
    action(file, "ui.menu.new_project", "menuNew", MenuIcon::NewProject, [this] { newProject(); })
        ->setShortcut(QKeySequence::New);
    action(file, "ui.workspace.open", "menuOpenProject", MenuIcon::OpenProject,
           [this]
           {
               if (busy_ || audioLoading_ || notePreviewLoading_ || recognition_.audio().isRunning())
                   return;
               const auto path = chooseFile(false);
               if (!path.isEmpty())
                   openFile(path);
           })
        ->setShortcut(QKeySequence::Open);
    recentProjects_ = submenu(file, "ui.product.recent_projects", "recentProjectsMenu", MenuIcon::Recent);
    refreshRecentProjects();
    connect(recentProjects_, &QMenu::aboutToShow, this, &MainWindow::refreshRecentProjects);
    file->addSeparator();
    action(file, "ui.button.save", "menuSave", MenuIcon::Save, [this] { save(); })
        ->setShortcut(QKeySequence::Save);
    action(file, "ui.menu.save_as", "menuSaveAs", MenuIcon::SaveAs, [this] { save(true); })
        ->setShortcut(QKeySequence::SaveAs);
    file->addSeparator();
    auto *import = submenu(file, "ui.workspace.import", "importMenu", MenuIcon::Import);
    action(import, "ui.audio_import.import", "menuImportAudio", MenuIcon::ImportAudio,
           [click] { click("importAudio"); });
    action(import, "ui.staff.import_xml", "menuImportMusicXml", MenuIcon::Score,
           [this]
           {
               const QString path = QFileDialog::getOpenFileName(this, trText("ui.staff.import_xml"), {},
                                                                 trText("ui.staff.xml_filter"));
               if (!path.isEmpty())
                   importMusicXml(path);
           });
    action(import, "ui.staff.import_image", "menuImportStaffImage", MenuIcon::ImportImage,
           [this]
           {
               const QStringList paths = QFileDialog::getOpenFileNames(this, trText("ui.staff.import_image"), {},
                                                                       trText("ui.staff.image_filter"));
               if (!paths.isEmpty())
                   importStaffImages(paths);
           });
    action(file, "ui.editor.recover_draft", "menuRecoverNumberedDraft", MenuIcon::Restore,
           [this] { recoverNumberedDraft(); });
    auto *exportMenu = submenu(file, "ui.score_output.export", "exportMenu", MenuIcon::SaveAs);
    action(exportMenu, "ui.score_output.png", "menuExportScorePng", MenuIcon::ImportImage,
           [this] { exportScoreFile(ScoreExportFormat::Png); });
    action(exportMenu, "ui.score_output.pdf", "menuExportScorePdf", MenuIcon::Score,
           [this] { exportScoreFile(ScoreExportFormat::Pdf); });
    exportMenu->addSeparator();
    action(exportMenu, "ui.menu.export_wave", "menuExportWave", MenuIcon::ExportAudio,
           [this] { exportWaveFile(); });
    action(file, "ui.score_output.print", "menuPrintScore", MenuIcon::Print, [this] { printScore(); })
        ->setShortcut(QKeySequence::Print);
    file->addSeparator();
    action(file, "ui.menu.exit", "menuExit", MenuIcon::Exit, [this] { close(); });
    auto *edit = menu("ui.menu.edit", "editMenu");
    undoAction_ = action(edit, "ui.product.undo", "menuUndo", MenuIcon::Undo, [this] { undoMaterialEdit(); });
    undoAction_->setShortcut(QKeySequence::Undo);
    redoAction_ = action(edit, "ui.product.redo", "menuRedo", MenuIcon::Redo, [this] { redoMaterialEdit(); });
    redoAction_->setShortcut(QKeySequence::Redo);
    edit->addSeparator();
    action(edit, "ui.header.paste", "menuPaste", MenuIcon::Paste, [click] { click("pasteScore"); });
    action(edit, "ui.piano.open", "menuPianoPerformance", MenuIcon::Keyboard, [this] { openPianoPerformance(); });
    action(edit, "ui.editor.insert_previous", "menuInsertNoteBefore", MenuIcon::NewProject,
           [this] { insertNumberedNoteAdjacent(true); });
    action(edit, "ui.editor.insert_next", "menuInsertNoteAfter", MenuIcon::NewProject,
           [this] { insertNumberedNoteAdjacent(false); });
    action(edit, "ui.editor.pickup", "menuNumberedPickup", MenuIcon::Calibration,
           [this] { editNumberedPickup(); });
    auto *pianoEntry = action(edit, "ui.editor.piano_entry", "menuPianoStepEntry", MenuIcon::Keyboard,
                              [this](bool enabled)
                              {
                                  keyboardHost_->useStepMode();
                                  setStatus(enabled ? "ui.editor.piano_entry_on" : "ui.editor.piano_entry_off");
                                  displayedScoreView()->setFocus(Qt::OtherFocusReason);
                              });
    pianoEntry->setCheckable(true);
    pianoEntry->setShortcut(QKeySequence(Qt::Key_F4));
    action(edit, "ui.audio_import.edit_lyrics", "menuLyrics", MenuIcon::Lyrics, [this] { editLyrics(); });
    action(edit, "ui.menu.repeats", "menuRepeats", MenuIcon::Repeat, [this] { editRepeats(); });
    edit->addSeparator();
    action(edit, "ui.staff_correction.open", "menuStaffCorrection", MenuIcon::Correction,
           [this] { openStaffCorrection(); });
    action(edit, "ui.original_playback.recover_edits", "menuRecoverStaffEdits", MenuIcon::Restore,
           [this] { recoverStaffEdits(); });
    action(edit, "ui.fidelity.confirm_tempo", "menuConfirmStaffTempo", MenuIcon::Calibration,
           [this] { confirmStaffTempo(); });
    auto *practice = menu("ui.menu.practice", "practiceMenuBar");
    action(practice, "ui.workspace.enter_practice", "menuPracticeMode", MenuIcon::Practice,
           [this] { setCorrectionMode(false); });
    action(practice, "ui.workspace.return_editor", "menuCorrectionMode", MenuIcon::Correction,
           [this] { setCorrectionMode(true); });
    practice->addSeparator();
    action(practice, "ui.classroom.open", "menuClassroom", MenuIcon::Classroom, [this] { openClassroom(); });
    action(practice, "ui.menu.ear", "menuEarTraining", MenuIcon::EarTraining,
           [this]
           {
               openClassroom();
               if (classroom_)
                   classroom_->showEarTraining();
           });
    action(practice, "ui.accompaniment.generate", "menuGenerateAccompaniment", MenuIcon::Accompaniment,
           [this] { generatePracticeAccompaniment(); });
    auto *samples = submenu(practice, "ui.header.samples", "sampleScoresMenu", MenuIcon::Samples);
    action(samples, "ui.sample.scale", "menuScale", MenuIcon::Scale,
           [this]
           {
               if (!confirmDiscard())
                   return;
               try
               {
                   setProject(makePracticeScore());
               }
               catch (const std::exception &error)
               {
                   showError(QString::fromUtf8(error.what()));
               }
           });
    action(samples, "ui.sample.intro", "menuIntro", MenuIcon::Score, [this] { openPracticeExample(false); });
    action(samples, "ui.sample.original", "menuOriginal", MenuIcon::ImportImage,
           [this] { openPracticeExample(true); });
    auto *view = menu("ui.workspace.view", "viewMenu");
    action(view, "ui.staff.numbered_view", "menuNumberedView", MenuIcon::NumberedNotation,
           [this] { setNotationStyle(NotationStyle::Numbered); });
    action(view, "ui.staff.staff_view", "menuStaffView", MenuIcon::StaffNotation,
           [this] { setNotationStyle(NotationStyle::Staff); });
    view->addSeparator();
    action(view, "ui.option.fit", "menuFit", MenuIcon::FitWidth, [this] { displayedScoreView()->fitWidth(); });
    auto *ai = menu("ui.workspace.recognition", "aiMenu");
    action(ai, "ui.menu.recognize", "menuRecognize", MenuIcon::Recognize, [this] { startCloudRecognition(); });
    action(ai, "ui.menu.ai_settings", "menuAiSettings", MenuIcon::Settings, [this] { openOptions(3); });
    auto *options = menu("ui.menu.options", "optionsMenu");
    action(options, "ui.options.title", "menuOptions", MenuIcon::Settings, [this] { openOptions(); });
    auto *help = menu("ui.menu.help", "helpMenu");
    action(help, "ui.menu.about", "menuAbout", MenuIcon::About,
           [this]
           {
               QMessageBox dialog(this);
               dialog.setObjectName("applicationAbout");
               dialog.setWindowTitle(trText("ui.menu.about"));
               dialog.setTextFormat(Qt::PlainText);
               dialog.setText(
                   trText("ui.options.about")
                       .arg(QApplication::applicationVersion(), QString::number(QDate::currentDate().year())));
               dialog.exec();
           });
}

OptionsContext MainWindow::optionsContext() const
{
    OptionsContext context;
    context.fullStaffPerformance = session_.project().staffPerformance.has_value();
    if (session_.project().staffPerformance)
    {
        context.primaryStaffProgram = session_.project().staffPerformance->primaryProgram;
        context.otherStaffProgram = session_.project().staffPerformance->otherProgram;
    }
    context.score = session_.project().score;
    context.mix = session_.project().practiceMix;
    context.transpose = transpose_->value();
    context.speed = player_.speed();
    context.playbackSource = playbackSource_->currentIndex();
    context.accompanimentPattern = accompanimentPattern_->currentIndex();
    context.originalSpeed = findChild<QDoubleSpinBox *>("originalSpeed")->value();
    context.originalVolume = findChild<QSlider *>("originalVolume")->value() / 100.0;
    return context;
}

void MainWindow::openOptions(int page)
{
    if (busy_ || audioLoading_ || notePreviewLoading_)
        return;
    settings_ = loadAppSettings();
    settings_.vision.apiKey = vision_.apiKey;
    settings_.language = languageManager_.language();
    settings_.audioBackend = player_.audioBackend() == AudioBackend::WindowsMidi ? 1 : 0;
    settings_.gmSoundFontPath = player_.gmSoundFontPath();
    settings_.metronome = metronome_->isChecked();
    OptionsDialog dialog(settings_, optionsContext(), this);
    dialog.selectPage(page);
    dialog.applyChanges = [this](const AppSettings &s, const OptionsContext &c) { return applyOptions(s, c); };
    dialog.exec();
}

bool MainWindow::applyOptions(const AppSettings &s, const OptionsContext &c)
{
    if (!c.classroom && c.score.pickupTicks > 0 && c.score.pickupTicks >= ticksPerBar(c.score))
        throw SettingsValidationError("optionsCurrentMeterTop", trText("ui.editor.invalid_structure"));
    if (!c.classroom && session_.project().staffPerformance &&
        (c.score.tonic != session_.project().score.tonic ||
         c.score.beatsPerBar != session_.project().score.beatsPerBar ||
         c.score.beatUnit != session_.project().score.beatUnit))
        throw SettingsValidationError("optionsCurrentKey", trText("ui.staff.guide_only"));
    if (!c.classroom && session_.project().staffPerformance)
    {
        if (c.primaryStaffProgram < 0 || c.primaryStaffProgram > 127)
            throw SettingsValidationError("optionsCurrentProgramA", trText("messages.domain.program_range"));
        if (c.otherStaffProgram < 0 || c.otherStaffProgram > 127)
            throw SettingsValidationError("optionsCurrentProgramB", trText("messages.domain.program_range"));
        const char *changedField = nullptr;
        if (c.score.versePrograms != session_.project().score.versePrograms)
            changedField = "optionsCurrentProgramA";
        else if (c.score.baseVelocity != session_.project().score.baseVelocity)
            changedField = "optionsCurrentVelocity";
        else if (c.score.accentBeats != session_.project().score.accentBeats)
            changedField = "optionsCurrentAccent";
        if (changedField)
            throw SettingsValidationError(changedField, trText("ui.staff.preserved_performance"));
    }
    validateAppSettings(s, &settings_);
    if (busy_ || audioLoading_ || notePreviewLoading_)
        throw std::runtime_error(trText("messages.options.busy").toStdString());
    if (!c.classroom && !session_.project().numberedComposition && !c.score.notes.empty() &&
        !buildTimeline(c.score, c.transpose).valid())
        throw std::runtime_error(trText("messages.options.score_invalid").toStdString());
    if (!c.classroom && c.playbackSource > 0)
    {
        if (!session_.project().audioSource ||
            (c.playbackSource == 2 && session_.project().audioSource->vocalsPath.empty()) ||
            (c.playbackSource == 3 && session_.project().audioSource->instrumentalPath.empty()))
            throw std::runtime_error(trText("messages.options.source_missing").toStdString());
    }
    const bool scoreChanged = !c.classroom && session_.project().score != c.score;
    std::optional<NumberedComposition> preparedComposition;
    NumberedScoreLayout preparedLayout;
    QImage preparedImage;
    if (!c.classroom && session_.project().numberedComposition &&
        (scoreChanged || c.transpose != player_.transpose()))
    {
        try
        {
            validateNumberedComposition(c.score, *session_.project().numberedComposition, c.transpose);
            if (scoreChanged)
            {
                auto candidate = c.score;
                preparedComposition = *session_.project().numberedComposition;
                compositionTimeline(candidate, *preparedComposition);
                compositionPlaybackPlan(candidate, *preparedComposition);
                preparedImage = renderNumberedComposition(candidate, *preparedComposition, activeNumberedVoice_,
                                                          preparedLayout);
            }
        }
        catch (const std::exception &error)
        {
            throw std::runtime_error(localizeMessage(QString::fromUtf8(error.what())).toStdString());
        }
    }
    const auto old = settings_;
    const bool staffProgramsChanged =
        !c.classroom && session_.project().staffPerformance &&
        (c.primaryStaffProgram != session_.project().staffPerformance->primaryProgram ||
         c.otherStaffProgram != session_.project().staffPerformance->otherProgram);
    AccompanimentSettings oldStaffSettings;
    AccompanimentSettings newStaffSettings;
    if (staffProgramsChanged)
    {
        oldStaffSettings.originalStaff = newStaffSettings.originalStaff = true;
        oldStaffSettings.chordProgram = session_.project().staffPerformance->primaryProgram;
        oldStaffSettings.bassProgram = session_.project().staffPerformance->otherProgram;
        newStaffSettings.chordProgram = c.primaryStaffProgram;
        newStaffSettings.bassProgram = c.otherStaffProgram;
    }
    const auto backend = s.audioBackend == 1 ? AudioBackend::WindowsMidi : AudioBackend::SampledPiano;
    try
    {
        if (s.gmSoundFontPath != old.gmSoundFontPath && !player_.setGmSoundFontPath(s.gmSoundFontPath))
            throw SettingsValidationError("optionsGmPath", player_.errorString());
        if (!player_.setAudioBackend(backend))
            throw SettingsValidationError("optionsAudioBackend", player_.errorString());
        player_.setOutputBoost(s.outputBoost);
        if (staffProgramsChanged && !player_.setAccompanimentSettings(newStaffSettings))
            throw SettingsValidationError("optionsCurrentProgramA", player_.errorString());
        saveAppSettings(s, &old);
    }
    catch (...)
    {
        if (staffProgramsChanged)
            player_.setAccompanimentSettings(oldStaffSettings);
        if (s.gmSoundFontPath != old.gmSoundFontPath)
            player_.setGmSoundFontPath(old.gmSoundFontPath);
        player_.setAudioBackend(old.audioBackend == 1 ? AudioBackend::WindowsMidi : AudioBackend::SampledPiano);
        player_.setOutputBoost(old.outputBoost);
        throw;
    }
    settings_ = s;
    themes_.setMode(s.themeMode);
    vision_ = s.vision;
    view_->showUncertain(s.showMarkers);
    {
        const QSignalBlocker backendBlock(audioSource_);
        audioSource_->setCurrentIndex(s.audioBackend);
    }
    metronome_->setChecked(s.metronome);
    if (!c.classroom)
    {
        const bool mixChanged =
            session_.project().practiceMix.melodyEnabled != c.mix.melodyEnabled ||
            session_.project().practiceMix.accompanimentEnabled != c.mix.accompanimentEnabled ||
            session_.project().practiceMix.melodyVolume != c.mix.melodyVolume ||
            session_.project().practiceMix.accompanimentVolume != c.mix.accompanimentVolume;
        const auto &score = session_.project().score;
        const bool performanceChanged = score.versePrograms != c.score.versePrograms ||
                                        score.baseVelocity != c.score.baseVelocity ||
                                        score.accentBeats != c.score.accentBeats;
        std::optional<MaterialState> before;
        if ((session_.project().numberedComposition || canReflowNumberedImage() ||
             (session_.project().generatedNotation && score.editorMinimumBars > 0 &&
              !session_.project().staffPerformance)) &&
            (score.bpm != c.score.bpm || score.tonic != c.score.tonic ||
             score.beatsPerBar != c.score.beatsPerBar || score.beatUnit != c.score.beatUnit))
        {
            before = materialState();
            before->numberedScore = score;
        }
        session_.setLoading(true);
        if (session_.project().staffPerformance && c.score.bpm != session_.project().score.bpm &&
            session_.project().processing.value("tempoNeedsConfirmation").toBool())
        {
            session_.project().processing.insert("tempoNeedsConfirmation", false);
            session_.project().processing.insert("tempoSource", "options-user-confirmed");
            session_.project().processing.insert("confirmedQuarterBpm", c.score.bpm);
        }
        session_.project().score = c.score;
        if (preparedComposition)
        {
            session_.project().numberedComposition = std::move(preparedComposition);
            session_.project().score.notes =
                numberedVoice(*session_.project().numberedComposition, activeNumberedVoice_).notes;
            session_.project().image = std::move(preparedImage);
            numberedLayout_ = std::move(preparedLayout);
        }
        if (session_.project().staffPerformance)
        {
            session_.project().staffPerformance->primaryProgram = c.primaryStaffProgram;
            session_.project().staffPerformance->otherProgram = c.otherStaffProgram;
        }
        session_.project().practiceMix = c.mix;
        key_->setCurrentIndex(key_->findData(c.score.tonic));
        tempo_->setValue(c.score.bpm);
        meterTop_->setValue(c.score.beatsPerBar);
        meterBottom_->setCurrentIndex(meterBottom_->findData(c.score.beatUnit));
        velocity_->setValue(c.score.baseVelocity);
        accentBeats_->setChecked(c.score.accentBeats);
        for (auto *combo : {programA_, programB_})
        {
            const int program =
                session_.project().staffPerformance
                    ? (combo == programA_ ? c.primaryStaffProgram : c.otherStaffProgram)
                    : (combo == programA_ ? programForVerse(c.score, 0) : programForVerse(c.score, 1));
            if (combo->findData(program) < 0)
                addTranslatedItem(combo, "ui.instrument.gm", program, {QString::number(program + 1)});
            combo->setCurrentIndex(combo->findData(program));
        }
        session_.setLoading(false);
        if (before)
            commitMaterialEdit(*before, "ui.editor.properties");
        if ((scoreChanged && !before) || performanceChanged || mixChanged || staffProgramsChanged ||
            c.transpose != player_.transpose() || c.speed != player_.speed() || s.metronome != old.metronome ||
            c.playbackSource != playbackSource_->currentIndex() ||
            c.originalSpeed != findChild<QDoubleSpinBox *>("originalSpeed")->value() ||
            c.originalVolume != findChild<QSlider *>("originalVolume")->value() / 100.0)
            session_.markModified();
        if (scoreChanged)
            rebuild(true, !session_.project().numberedComposition);
        else
        {
            player_.setPracticeMix(c.mix);
            refreshPracticeControls();
        }
        transpose_->setValue(c.transpose);
        player_.setSpeed(c.speed);
        {
            const QSignalBlocker speedBlock(practiceSpeed_);
            practiceSpeed_->setValue(c.speed);
        }
        accompanimentPattern_->setCurrentIndex(c.accompanimentPattern);
        findChild<QDoubleSpinBox *>("originalSpeed")->setValue(c.originalSpeed);
        findChild<QSlider *>("originalVolume")->setValue(static_cast<int>(std::lround(c.originalVolume * 100)));
        playbackSource_->setCurrentIndex(c.playbackSource);
    }
    refreshSourceControls();
    languageManager_.setLanguage(s.language);
    return true;
}

} // namespace singlilt
