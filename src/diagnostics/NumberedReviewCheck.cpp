// Regression cases from the numbered-authoring code review.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT
#include "NumberedReviewCheck.h"
#include "NumberedCheckControls.h"
#include "cli/JsonReport.h"
#include "domain/NumberedEditing.h"
#include "i18n/LanguageManager.h"
#include "ui/MainWindow.h"
#include "ui/NotationRenderer.h"
#include "ui/NumberedEditorToolbar.h"
#include "ui/PianoInputPanel.h"
#include "ui/PianoKeyboard.h"
#include "ui/PianoTakeView.h"
#include "ui/ScoreOutput.h"
#include "ui/ScorePropertiesPanel.h"
#include "ui/ScoreView.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsPixmapItem>
#include <QGraphicsSimpleTextItem>
#include <QInputDialog>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPrinter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace singlilt
{
void runNumberedReviewCheck(MainWindow &window, const QCommandLineParser &args, QApplication &app)
{
    QTimer::singleShot(
        100, &window,
        [&]
        {
            QJsonArray checks;
            QJsonObject metrics;
            bool passed = true;
            const auto folder = QFileInfo(args.value("report")).absolutePath();
            QDir().mkpath(folder);
            auto check = [&](const char *name, bool condition)
            {
                checks.append(QJsonObject{{"name", name}, {"passed", condition}});
                passed &= condition;
            };
            auto attempt = [&](const char *name, const auto &operation)
            {
                QTextStream(stderr) << "Checking " << name << Qt::endl;
                try
                {
                    operation();
                }
                catch (const std::exception &error)
                {
                    passed = false;
                    checks.append(QJsonObject{
                        {"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}});
                }
            };
            if (const QString input = args.positionalArguments().value(0); !input.isEmpty())
            {
                attempt("actual numbered image open",
                        [&]
                        {
                            QEventLoop wait;
                            QTimer poll;
                            QObject::connect(
                                &poll, &QTimer::timeout, &wait,
                                [&]
                                {
                                    if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                                        dialog->reject();
                                    if (!window.isRecognizing())
                                        wait.quit();
                                });
                            poll.start(20);
                            QTimer::singleShot(20000, &wait, &QEventLoop::quit);
                            if (window.isRecognizing())
                                wait.exec();
                            auto *views = window.findChild<QComboBox *>("numberedImageView");
                            const QImage inputRaster(input);
                            check("Opening an actual numbered PNG produces notes and retains its original raster",
                                  !window.isRecognizing() && window.canReflowNumberedImage() && views &&
                                      views->isVisible() && views->currentIndex() == 0 &&
                                      window.timeline().valid() && !inputRaster.isNull() &&
                                      window.project().image.convertToFormat(QImage::Format_RGB32) ==
                                          inputRaster.convertToFormat(QImage::Format_RGB32));
                            metrics.insert("recognizedInputNotes", int(window.project().score.notes.size()));
                            if (views && window.canReflowNumberedImage())
                            {
                                views->setCurrentIndex(1);
                                check("An actual recognized PNG opens the existing numbered editor workspace",
                                      window.numberedEditorActive() &&
                                          editorControl<QWidget>(window, "numberedEditorToolbar")->isVisible() &&
                                          window.findChild<QPushButton *>("editorDuration480")->isVisible());
                                const auto measures = window.numberedEditorMeasures(window.project().score);
                                metrics.insert("recognizedFirstBarTicks", double(measures.front().end));
                                if (window.project().score.pickupTicks > 0)
                                {
                                    auto engraving = window.project().score;
                                    layoutNumberedScore(engraving);
                                    int end = 0;
                                    for (const auto &note : engraving.notes)
                                        if (note.measure == 0)
                                            end += note.durationTicks;
                                    check("Recognized pickup is used by the editor and engraving",
                                          measures.front().end == window.project().score.pickupTicks &&
                                              end == measures.front().end);
                                }
                            }
                        });
            }
            auto fixture = [](bool multi = true, int bars = 4)
            {
                Project project;
                project.generatedNotation = true;
                project.score.title = "Review regression";
                project.score.editorMinimumBars = bars;
                Note first, second;
                second.degree = 3;
                project.score.notes = {first, second};
                if (multi)
                    project.numberedComposition =
                        NumberedComposition{{{1, "Upper", project.score.notes}, {2, "Lower", {first}}}, 3};
                return project;
            };
            auto setup = [&](Project project)
            {
                window.setProject(std::move(project));
                window.setCorrectionMode(true);
                window.selectNote(0, false);
                QApplication::processEvents();
            };
            auto click = [&](const char *name) { window.findChild<QAbstractButton *>(name)->click(); };
            auto cancelDialogs = [&](const auto &operation)
            {
                int count = 0;
                QTimer timer;
                QObject::connect(&timer, &QTimer::timeout, &window,
                                 [&]
                                 {
                                     if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                                     {
                                         ++count;
                                         if (auto *message = qobject_cast<QMessageBox *>(dialog))
                                         {
                                             if (auto *cancel = message->button(QMessageBox::Cancel))
                                                 cancel->click();
                                             else
                                                 message->reject();
                                         }
                                         else
                                             dialog->reject();
                                     }
                                 });
                timer.start(1);
                operation();
                return count;
            };
            attempt("capabilities",
                    [&]
                    {
                        setup(fixture());
                        window.refreshNotationControls();
                        check("Repeat menu stays disabled after generic refresh",
                              !window.findChild<QAction *>("menuRepeats")->isEnabled());
                        check("Staff conversion stays disabled after generic refresh",
                              !window.findChild<QAction *>("menuStaffView")->isEnabled());
                        auto *style = window.findChild<QComboBox *>("notationStyle");
                        style->setCurrentIndex(style->findData(int(NotationStyle::Staff)));
                        check("Rejected Staff selection keeps the view selector on Numbered",
                              style->currentData().toInt() == int(NotationStyle::Numbered));
                        auto withArrangement = fixture();
                        withArrangement.accompaniment = generateAccompaniment(withArrangement.score, {});
                        setup(withArrangement);
                        auto *pattern = window.findChild<QComboBox *>("accompanimentPattern");
                        check("An authored composition disables the legacy accompaniment selector",
                              !pattern->isEnabled());
                        const auto originalPattern = window.project().accompaniment->settings.pattern;
                        pattern->setCurrentIndex((pattern->currentIndex() + 1) % pattern->count());
                        check("Legacy accompaniment mix is disabled for composed voices",
                              !editorControl<QCheckBox>(window, "accompanimentEnabled")->isEnabled());
                        check("A retained arrangement cannot replace the composed voice plan",
                              window.project().accompaniment->settings.pattern == originalPattern);
                        check("Shared instrument label survives refresh",
                              window.findChild<QLabel *>("programALabel")->text() ==
                                  trText("ui.editor.shared_sound"));
                        QPushButton *repeat = nullptr;
                        for (auto *button : window.findChildren<QPushButton *>())
                            if (button->property("_ui_text").toByteArray() == "ui.inspector.repeats")
                                repeat = button;
                        check("Inspector repeat control is disabled", repeat && !repeat->isEnabled());
                        const auto before = scoreToJson(window.project().score);
                        const int count = cancelDialogs([&] { window.editRepeats(); });
                        check("Repeat entry rejects composition before opening a dialog",
                              count == 0 && before == scoreToJson(window.project().score));
                    });
            attempt("draft and note edits compose",
                    [&]
                    {
                        setup(fixture());
                        QTimer responder;
                        QObject::connect(
                            &responder, &QTimer::timeout, &window,
                            []
                            {
                                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                                if (auto *message = qobject_cast<QMessageBox *>(dialog))
                                    message->button(QMessageBox::Apply)->click();
                                else if (dialog)
                                {
                                    if (auto *text = dialog->findChild<QPlainTextEdit *>("numberedLyricsText"))
                                        text->setPlainText("L");
                                    dialog->accept();
                                }
                            });
                        responder.start(5);
                        editorControl<QDoubleSpinBox>(window, "noteDuration")->setValue(.5);
                        window.findChild<QAction *>("menuLyrics")->trigger();
                        check("Lyrics command preserves an applied inspector duration",
                              window.project().score.notes.front().durationTicks == 240 &&
                                  window.project().score.notes.front().lyric == "L");
                        editorControl<QDoubleSpinBox>(window, "noteDuration")->setValue(.75);
                        auto *title = window.findChild<QLineEdit *>("editorTitle");
                        title->setText("Requested title");
                        title->editingFinished();
                        check("Changing a property preserves it and the applied inspector draft",
                              window.project().score.title == "Requested title" &&
                                  window.project().score.notes.front().durationTicks == 360);
                        window.setLocalRecognitionBusy(true);
                        const auto before = window.project().score;
                        window.findChild<QAction *>("menuLyrics")->trigger();
                        window.setLocalRecognitionBusy(false);
                        check("Busy lyrics command leaves the score unchanged", window.project().score == before);
                        responder.stop();
                        window.inputNumberedPitch(0, 0, 0);
                        const auto &rest = window.project().score.notes.front();
                        check("Converting a sung note to rest clears both lyric forms",
                              rest.degree == 0 && rest.lyric.empty() && rest.verseLyrics.empty());
                    });
            attempt("rest breaks ties and lyrics in both editors",
                    [&]
                    {
                        for (bool multi : {false, true})
                        {
                            auto project = fixture(multi);
                            auto notes = project.score.notes;
                            notes.front().tieToNext = true;
                            notes.back().degree = notes.front().degree;
                            notes.back().lyric = "held";
                            notes.back().verseLyrics = {"held"};
                            notes.back().tieToNext = true;
                            project.score.notes = notes;
                            if (multi)
                                project.numberedComposition->voices.front().notes = notes;
                            setup(project);
                            window.selectNote(1, false);
                            if (multi)
                                window.inputNumberedPitch(0, 0, 0);
                            else
                            {
                                editorControl<QComboBox>(window, "noteDegree")
                                    ->setCurrentIndex(editorControl<QComboBox>(window, "noteDegree")->findData(0));
                                window.updateNote();
                            }
                            const auto &updated = window.project().score.notes;
                            check(multi ? "Keyboard rest severs an incoming tie"
                                        : "Single-voice inspector rest clears lyrics and ties",
                                  updated.size() == 2 && !updated.front().tieToNext &&
                                      updated.back().degree == 0 && updated.back().lyric.empty() &&
                                      updated.back().verseLyrics.empty() && !updated.back().tieToNext);
                        }
                    });
            attempt("playback exception boundary",
                    [&]
                    {
                        setup(fixture());
                        window.session().project().score.repeats = {{0, 2, 2}};
                        bool escaped = false;
                        try
                        {
                            window.rebuild(true);
                        }
                        catch (const std::exception &)
                        {
                            escaped = true;
                        }
                        check("Invalid composition rebuild contains exceptions", !escaped);
                        check("Invalid composition disables playback",
                              !editorControl<QPushButton>(window, "play")->isEnabled());
                    });
            attempt("legacy meter atomicity",
                    [&]
                    {
                        auto project = fixture(true, 128);
                        Note held;
                        held.durationTicks = ticksPerBar(project.score) * 32;
                        project.numberedComposition->voices[0].notes = {held, held, held, held};
                        project.numberedComposition->voices[1].notes.clear();
                        project.score.notes = project.numberedComposition->voices[0].notes;
                        setup(project);
                        const auto before = projectToJson(window.project());
                        bool escaped = false;
                        try
                        {
                            editorControl<QSpinBox>(window, "meterTop")->setValue(1);
                        }
                        catch (const std::exception &)
                        {
                            escaped = true;
                        }
                        check("Legacy meter change does not throw", !escaped);
                        check("Rejected meter edit preserves document",
                              window.project().score.beatsPerBar == 4 &&
                                  projectToJson(window.project()) == before);
                        check("Rejected meter edit restores its control",
                              editorControl<QSpinBox>(window, "meterTop")->value() == 4);
                    });
            for (int target : {0, 1, 2})
                attempt("draft cancellation",
                        [&]
                        {
                            setup(fixture());
                            editorControl<QLineEdit>(window, "lyricAEditor")->setText("keep this draft");
                            const int count = cancelDialogs(
                                [&]
                                {
                                    if (target < 2)
                                        window.scoreView()->numberedVoiceNoteSelected(1, target);
                                    else
                                        window.scoreView()->numberedVoiceInputSelected(1, 960);
                                });
                            check("Cancelled canvas selection prompts exactly once", count == 1);
                            check("Cancelled canvas selection preserves draft",
                                  editorControl<QLineEdit>(window, "lyricAEditor")->text() == "keep this draft" &&
                                      window.materialSelection().selected == 0);
                            editorControl<QLineEdit>(window, "lyricAEditor")->setText("");
                        });
            attempt("legacy draft protection",
                    [&]
                    {
                        setup(fixture(false));
                        editorControl<QLineEdit>(window, "lyricAEditor")->setText("legacy draft");
                        const int count = cancelDialogs([&] { window.scoreView()->noteClicked(1); });
                        check("Single-voice different-note cancellation still works",
                              count == 1 &&
                                  editorControl<QLineEdit>(window, "lyricAEditor")->text() == "legacy draft");
                        editorControl<QLineEdit>(window, "lyricAEditor")->setText("");
                    });
            attempt("toolbar synchronization",
                    [&]
                    {
                        setup(fixture());
                        window.selectNumberedInput(960);
                        click("editorDotted");
                        click("editorDuration240");
                        check("Duration selection clears dotted entry state",
                              window.inputDuration() == 240 &&
                                  !window.findChild<QPushButton *>("editorDotted")->isChecked());
                        window.selectNote(0, false);
                        editorControl<QLineEdit>(window, "lyricAEditor")->setText("keep toolbar draft");
                        const int oldDuration = window.inputDuration();
                        cancelDialogs([&] { click("editorDuration120"); });
                        check("Cancelled duration restores entry and button state",
                              window.inputDuration() == oldDuration &&
                                  window.findChild<QPushButton *>("editorDuration480")->isChecked());
                        auto *dynamic = window.findChild<QComboBox *>("numberedDynamics");
                        cancelDialogs([&] { dynamic->setCurrentIndex(2); });
                        check("Cancelled dynamic restores combo without clearing draft",
                              dynamic->currentIndex() == 0 &&
                                  editorControl<QLineEdit>(window, "lyricAEditor")->text() ==
                                      "keep toolbar draft");
                        editorControl<QLineEdit>(window, "lyricAEditor")->setText("");
                    });
            attempt("measure cursor",
                    [&]
                    {
                        auto project = fixture(false);
                        project.score.notes.clear();
                        setup(project);
                        window.selectNumberedInput(3 * ticksPerBar(project.score));
                        click("editorBarDelete");
                        check("Deleting last empty measure leaves a visible input slot",
                              std::any_of(window.numberedLayout().slots.begin(),
                                          window.numberedLayout().slots.end(),
                                          [&](const auto &slot)
                                          { return slot.tick == window.materialSelection().inputTick; }));
                        project = fixture(false, 1);
                        project.score.notes.resize(1);
                        project.score.notes[0].durationTicks = ticksPerBar(project.score);
                        setup(project);
                        window.selectNumberedInput(ticksPerBar(project.score));
                        bool visible = false;
                        for (auto *item : window.scoreView()->scene()->items())
                            visible |= item->data(0).toString() == "numberedAppendCursor";
                        check("Full last measure exposes an explicit append cursor", visible);
                    });
            for (int duration : {120, 60})
                attempt("dense shared layout",
                        [&]
                        {
                            auto project = fixture();
                            auto &notes = project.numberedComposition->voices[0].notes;
                            notes.assign(4, Note{});
                            for (auto &note : notes)
                                note.durationTicks = duration;
                            Note held;
                            held.durationTicks = 1920 - duration * 4;
                            notes.push_back(held);
                            project.score.notes = notes;
                            NumberedScoreLayout layout;
                            auto image =
                                renderNumberedComposition(project.score, *project.numberedComposition, 1, layout);
                            bool separated = true;
                            const auto &rendered = project.numberedComposition->voices[0].notes;
                            for (int i = 1; i < 4; ++i)
                                separated &=
                                    rendered[std::size_t(i)].source.x - rendered[std::size_t(i - 1)].source.x >=
                                    28;
                            check("Dense short-note digits and underlines do not overlap", separated);
                            bool contained = true;
                            for (const auto &slot : layout.slots)
                                contained &=
                                    slot.bounds.right() <= layout.measures[std::size_t(slot.tick / 1920)].right();
                            check("Empty slots stay inside their measure", contained);
                            check("Dense-layout PNG was written",
                                  image.save(folder + QString("/dense-%1.png").arg(duration)));
                        });
            attempt("recording draft layout",
                    [&]
                    {
                        const auto firstRaster = numberedRasterizationCount();
                        const auto rejectsLayout = [](const Project &project)
                        {
                            try
                            {
                                validateNumberedCompositionLayout(project.score, *project.numberedComposition);
                                return false;
                            }
                            catch (const std::runtime_error &error)
                            {
                                return std::string(error.what()) == "messages.audio_import.notation_too_large";
                            }
                        };
                        auto dense = fixture();
                        auto &voices = dense.numberedComposition->voices;
                        Note sixteenth;
                        sixteenth.durationTicks = 120;
                        voices[0].notes.assign(16, sixteenth);
                        voices[1].notes.assign(17, sixteenth);
                        voices[1].notes.front().durationTicks = 60;
                        voices[1].notes.back().durationTicks = 60;
                        // The parts fit separately, but the combined bar has 32 distinct onsets.
                        for (const auto &voice : voices)
                        {
                            auto score = dense.score;
                            score.notes = voice.notes;
                            layoutNumberedScore(score);
                        }
                        check("The draft check rejects a bar too wide for the shared grid", rejectsLayout(dense));
                        auto tall = fixture(true, MaximumEditorBars);
                        auto &parts = *tall.numberedComposition;
                        parts.voices.push_back({3, "Third", {}});
                        parts.voices.push_back({4, "Fourth", {}});
                        parts.nextId = 5;
                        check("The draft check rejects excessive stacked height", rejectsLayout(tall));
                        const auto valid = fixture();
                        validateNumberedCompositionLayout(valid.score, *valid.numberedComposition);
                        check("Checking draft layouts creates no score images",
                              numberedRasterizationCount() == firstRaster);
                    });
            attempt("opening measure signature",
                    [&]
                    {
                        auto project = fixture();
                        auto &composition = *project.numberedComposition;
                        composition.structure = {{{1, 3, 4, 67, 2}}, {}, 2};
                        const auto measures = numberedMeasures(project.score, composition);
                        auto inherited = project.score;
                        auto explicitOpening = inherited;
                        explicitOpening.tonic = 2;
                        explicitOpening.beatsPerBar = 3;
                        explicitOpening.bpm = 67;
                        NumberedScoreLayout layout;
                        const auto inferredImage = renderNumberedScore(inherited, &layout, nullptr, &measures);
                        const auto explicitImage =
                            renderNumberedScore(explicitOpening, &layout, nullptr, &measures);
                        const auto header = QRect(0, 0, inferredImage.width(), int(layout.systems.front().top()));
                        check("Header key, meter and tempo reflect the opening written measure",
                              inferredImage.copy(header) == explicitImage.copy(header));
                    });
            attempt("wide empty meter",
                    [&]
                    {
                        Score score;
                        score.editorMinimumBars = 1;
                        score.beatsPerBar = 64;
                        NumberedScoreLayout layout;
                        renderNumberedScore(score, &layout);
                        check("Supported 64-beat empty meter renders", layout.slots.size() == 64);
                    });
            attempt("render reuse and selection purity",
                    [&]
                    {
                        setup(fixture());
                        const auto start = numberedRasterizationCount();
                        window.inputNumberedPitch(4, 0, 0);
                        const auto editCount = numberedRasterizationCount() - start;
                        metrics.insert("editRasterizations", double(editCount));
                        check("Composition edit rasterizes each voice and final page once", editCount == 3);
                        OptionsContext context;
                        context.score = window.project().score;
                        context.mix = window.project().practiceMix;
                        context.speed = 1.25;
                        auto settings = window.appSettings();
                        const auto optionsStart = numberedRasterizationCount();
                        window.applyOptions(settings, context);
                        check("Applying playback speed does not rasterize the score",
                              numberedRasterizationCount() == optionsStart);
                        context.score.title = "Updated in options";
                        const auto changedStart = numberedRasterizationCount();
                        window.applyOptions(settings, context);
                        check("Changing score metadata applies the prepared raster exactly once",
                              window.project().score.title == "Updated in options" &&
                                  numberedRasterizationCount() - changedStart == 3);
                        const auto image = window.project().image;
                        const auto selectionStart = numberedRasterizationCount();
                        window.selectNumberedVoice(2);
                        check("Voice selection leaves persistent score pixels unchanged",
                              image == window.project().image);
                        const auto selectionCount = numberedRasterizationCount() - selectionStart;
                        metrics.insert("selectionRasterizations", double(selectionCount));
                        check("Voice selection does not rasterize", selectionCount == 0);
                    });
            attempt(
                "image score save point and recovery",
                [&]
                {
                    auto original = fixture(false, 0);
                    original.generatedNotation = false;
                    original.score.notes.resize(8);
                    original.image = renderNumberedScore(original.score);
                    original.score.bpm = 90;
                    const auto sourcePath = folder + "/source-score.jpp";
                    saveProject(sourcePath, original);
                    setup(loadProject(sourcePath));
                    window.session().setPath(sourcePath);
                    QTemporaryDir drafts(folder + "/image-drafts-XXXXXX");
                    if (!drafts.isValid())
                        throw std::runtime_error("Cannot create image draft fixture");
                    const auto prior = qgetenv("SINGLILT_NUMBERED_DRAFT_DIRECTORY");
                    qputenv("SINGLILT_NUMBERED_DRAFT_DIRECTORY", drafts.path().toUtf8());
                    const auto restore = qScopeGuard(
                        [&]
                        {
                            if (prior.isNull())
                                qunsetenv("SINGLILT_NUMBERED_DRAFT_DIRECTORY");
                            else
                                qputenv("SINGLILT_NUMBERED_DRAFT_DIRECTORY", prior);
                        });
                    const auto waitForDraft = [&]
                    {
                        if (!window.session().numberedDraftPending())
                            throw std::runtime_error("Image edit did not schedule a draft");
                        QEventLoop wait;
                        QObject::connect(&window.session(), &ProjectSession::numberedDraftFinished, &wait,
                                         &QEventLoop::quit);
                        QTimer::singleShot(5000, &wait, &QEventLoop::quit);
                        wait.exec();
                        if (window.session().numberedDraftPending())
                            throw std::runtime_error("Image draft timer did not fire");
                    };
                    window.setNumberedImageReflow(true);
                    window.selectNote(1, false);
                    click("editorDuration240");
                    editorControl<QDoubleSpinBox>(window, "tempo")->setValue(120);
                    editorControl<QSpinBox>(window, "noteVelocity")->setValue(73);
                    editorControl<QCheckBox>(window, "accentBeats")->setChecked(false);
                    editorControl<QComboBox>(window, "programA")
                        ->setCurrentIndex(editorControl<QComboBox>(window, "programA")->findData(4));
                    waitForDraft();
                    const auto draft = window.session().numberedDraftPath();
                    const auto snapshot = loadProject(draft);
                    check("Timed image draft retains source pixels and edited rhythm",
                          snapshot.image == original.image && snapshot.score.notes[1].durationTicks == 240);
                    const auto savedPath = folder + "/reflow-save.jpp";
                    window.session().setPath(savedPath);
                    editorControl<QAction>(window, "menuSave")->trigger();
                    const auto saved = loadProject(window.session().path());
                    check("Manual save retires only this image draft",
                          !window.hasUnsavedChanges() && !QFile::exists(draft) && saved.score.bpm == 120 &&
                              saved.score.baseVelocity == 73 && !saved.score.accentBeats &&
                              programForVerse(saved.score, 0) == 4);
                    window.undoMaterialEdit();
                    check("The tempo change has its own undo step",
                          window.hasUnsavedChanges() && window.project().score.bpm == 90 &&
                              window.project().score.notes[1].durationTicks == 240);
                    window.undoMaterialEdit();
                    check("Note undo preserves subsequent performance choices",
                          window.project().score.notes[1].durationTicks == TicksPerQuarter &&
                              window.project().score.baseVelocity == 73 && !window.project().score.accentBeats &&
                              programForVerse(window.project().score, 0) == 4);
                    window.redoMaterialEdit();
                    window.redoMaterialEdit();
                    check("A clean redo restores exactly the saved music and performance settings",
                          !window.hasUnsavedChanges() &&
                              scoreToJson(window.project().score) == scoreToJson(saved.score));
                    setup(saved);
                    window.session().setPath(savedPath);
                    check("Shortening a note in a full opening bar does not create a pickup on reopen",
                          saved.score.notes[4].measure == 1 &&
                              saved.score.notes[4].line == saved.score.notes[0].line &&
                              window.numberedEditorMeasures(window.project().score).front().end == 1920);
                    // An existing file cannot serve as the draft directory, even with elevated permissions.
                    qputenv("SINGLILT_NUMBERED_DRAFT_DIRECTORY", savedPath.toUtf8());
                    window.inputImageNumberedPitch(4, 0, 0);
                    waitForDraft();
                    check("Failed draft write reports the error without cleaning or changing the source",
                          window.statusSource() == "ui.editor.draft_save_error" && window.hasUnsavedChanges() &&
                              window.session().numberedDraftPath().isEmpty() &&
                              window.project().score.notes[0].degree == 4 &&
                              scoreToJson(loadProject(savedPath).score) == scoreToJson(saved.score));
                    qputenv("SINGLILT_NUMBERED_DRAFT_DIRECTORY", drafts.path().toUtf8());
                    window.inputImageNumberedPitch(5, 0, 0);
                    waitForDraft();
                    const auto path = window.session().numberedDraftPath();
                    check("The next original-image edit retries the draft", QFile::exists(path));
                    window.setProject(Project{});
                    editorControl<QAction>(window, "menuRecoverNumberedDraft")->trigger();
                    check(
                        "A recovered image score is an unsaved copy with its anchors, sound and pixels",
                        window.hasUnsavedChanges() && window.session().path().isEmpty() &&
                            window.project().image == original.image && window.project().score.notes.size() == 8 &&
                            numberedPickupTicks(window.project().score) == 0 &&
                            window.project().score.notes[1].source == saved.score.notes[1].source &&
                            window.timeline().events.size() == 8 && window.timeline().events[0].midiPitch == 67 &&
                            window.timeline().events[1].durationTicks == 240 &&
                            loadProject(sourcePath).score.notes[1].durationTicks == TicksPerQuarter);
                    if (window.hasUnsavedChanges())
                    {
                        window.session().setPath(folder + "/image-recovered.jpp");
                        editorControl<QAction>(window, "menuSave")->trigger();
                        check("Saving the recovered copy clears its draft", !QFile::exists(path));
                    }
                });
            attempt("image score options and loop undo",
                    [&]
                    {
                        auto image = fixture(false, 0);
                        image.generatedNotation = false;
                        image.image = renderNumberedScore(image.score);
                        setup(image);
                        auto options = window.optionsContext();
                        options.score.bpm = 132;
                        auto settings = window.appSettings();
                        window.applyOptions(settings, options);
                        window.undoMaterialEdit();
                        check("Undoing an options tempo change restores the original save point",
                              !window.hasUnsavedChanges() &&
                                  editorControl<QDoubleSpinBox>(window, "tempo")->value() == image.score.bpm &&
                                  window.timeline().bpm == image.score.bpm);
                        window.redoMaterialEdit();
                        check("Redoing an options tempo change updates both the toolbar and playback",
                              window.hasUnsavedChanges() &&
                                  editorControl<QDoubleSpinBox>(window, "tempo")->value() == 132 &&
                                  window.timeline().bpm == 132);

                        window.setNumberedImageReflow(true);
                        window.selectNote(1, false);
                        click("editorDuration960");
                        window.player().seek(480);
                        click("practiceLoopStart");
                        window.player().seek(1200);
                        click("practiceLoopEnd");
                        editorControl<QCheckBox>(window, "practiceLoop")->setChecked(true);
                        window.session().setPath(folder + "/image-loop.jpp");
                        editorControl<QAction>(window, "menuSave")->trigger();
                        const auto practice = loadProject(window.session().path()).practiceSettings;
                        check("The saved loop extends into the lengthened note",
                              practice && practice->loopEnabled && practice->loopStart == 480 &&
                                  practice->loopEnd == 1200);
                        window.undoMaterialEdit();
                        check("Shortening the score by undo clamps the effective loop",
                              window.hasUnsavedChanges() && window.currentProjectPractice().loopEnd == 960);
                        window.redoMaterialEdit();
                        const auto restored = window.currentProjectPractice();
                        check("Redo at the save point restores the explicit loop from disk",
                              practice && !window.hasUnsavedChanges() && restored.loopEnabled &&
                                  restored.loopStart == practice->loopStart &&
                                  restored.loopEnd == practice->loopEnd);
                    });
            attempt(
                "recognized image editing",
                [&]
                {
                    auto original = fixture(false, 0);
                    original.score.title = "Image score";
                    original.score.notes.resize(8);
                    for (int index = 0; index < 8; ++index)
                        original.score.notes[std::size_t(index)].degree = index % 7 + 1;
                    original.image = renderNumberedScore(original.score);
                    original.image.setPixelColor(1, 1, Qt::gray);
                    const auto &missing = original.score.notes[1].source;
                    const QPointF gap(missing.x + missing.width / 2, missing.y + missing.height / 2);
                    auto recognized = original;
                    recognized.generatedNotation = false;
                    recognized.score.notes.erase(recognized.score.notes.begin() + 1);
                    recognized.score.notes.front().degree = 3;
                    recognized.score.notes.front().confidence = .5;
                    setup(recognized);
                    auto *views = window.findChild<QComboBox *>("numberedImageView");
                    auto *entry = window.findChild<QAction *>("menuPianoStepEntry");
                    const auto canvas = [&]
                    {
                        for (auto *item : window.scoreView()->scene()->items())
                            if (auto *raster = qgraphicsitem_cast<QGraphicsPixmapItem *>(item))
                                return raster->pixmap().toImage().convertToFormat(QImage::Format_RGB32);
                        return QImage{};
                    };
                    const auto key =
                        [&](int value, Qt::KeyboardModifiers mods = Qt::NoModifier, bool repeat = false)
                    {
                        QKeyEvent event(QEvent::KeyPress, value, mods, QString(), repeat);
                        QApplication::sendEvent(window.scoreView(), &event);
                    };
                    const auto doubleClick = [&](const QPointF &scene)
                    {
                        const auto point = window.scoreView()->mapFromScene(scene);
                        const auto global = window.scoreView()->viewport()->mapToGlobal(point);
                        QMouseEvent event(QEvent::MouseButtonDblClick, QPointF(point), QPointF(global),
                                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                        QApplication::sendEvent(window.scoreView()->viewport(), &event);
                    };
                    const auto source = original.image.convertToFormat(QImage::Format_RGB32);
                    check("Image score opens on the original, with the editor switch and piano entry available",
                          views->isVisible() && views->currentIndex() == 0 && entry->isEnabled() &&
                              !editorControl<QWidget>(window, "numberedEditorToolbar")->isVisible() &&
                              canvas() == source);
                    entry->trigger();
                    key(Qt::Key_Q);
                    check("A piano key corrects the selected recognized note and updates playback MIDI",
                          window.project().score.notes.front().degree == 1 &&
                              window.project().score.notes.front().confidence == 1 &&
                              window.timeline().events.front().midiPitch == 60 &&
                              window.project().score.notes.front().source == original.score.notes.front().source);
                    window.selectNote(4, false);
                    const auto &existing = original.score.notes.front().source;
                    doubleClick({existing.x + existing.width / 2, existing.y + existing.height / 2});
                    check("Double-click on a recognized note does not duplicate it",
                          window.project().score.notes.size() == 7);
                    doubleClick(gap);
                    key(Qt::Key_W);
                    check("Inserting a missing image note follows the printed position, not the old selection",
                          window.project().score.notes.size() == 8 && window.materialSelection().selected == 1 &&
                              std::abs(window.project().score.notes[1].source.x - gap.x()) < 2 &&
                              window.timeline().events[1].midiPitch == 62 && canvas() == source);
                    const auto beforeView = scoreToJson(window.project().score);
                    views->setCurrentIndex(1);
                    check("Image editor displays the real authoring toolbar without changing the document",
                          window.numberedEditorActive() &&
                              editorControl<QWidget>(window, "numberedEditorToolbar")->isVisible() &&
                              window.findChild<QPushButton *>("editorDuration480")->isVisible() &&
                              views->currentText() == trText("ui.editor.reflow_view") && !canvas().isNull() &&
                              canvas() != source && window.project().image == original.image &&
                              scoreToJson(window.project().score) == beforeView);
                    const auto firstReflow = canvas();
                    key(Qt::Key_W, Qt::ShiftModifier);
                    check("Editing in reflow updates engraving and playback immediately",
                          window.timeline().events[1].midiPitch == 63 && canvas() != firstReflow &&
                              window.project().image == original.image);
                    key(Qt::Key_Escape);
                    key(Qt::Key_E);
                    key(Qt::Key_R);
                    key(Qt::Key_R, Qt::NoModifier, true);
                    check("Piano step entry appends one note per key and ignores keyboard auto-repeat",
                          window.project().score.notes.size() == 10 &&
                              !window.project().score.notes.back().hasImageAnchor &&
                              window.timeline().events[8].midiPitch == 64 &&
                              window.timeline().events[9].midiPitch == 65 &&
                              window.timeline().events[9].startTick - window.timeline().events[8].startTick ==
                                  TicksPerQuarter);
                    window.selectNote(1, false);
                    click("editorDuration240");
                    check("The same duration toolbar edits imported notes and the playback clock",
                          window.project().score.notes[1].durationTicks == 240 &&
                              window.timeline().events[2].startTick ==
                                  window.timeline().events[1].startTick + 240 &&
                              window.project().image == original.image);
                    click("editorAddBars");
                    check("Adding bars in the image editor exposes empty beats in the actual editing canvas",
                          !window.numberedLayout().slots.empty() && window.project().score.editorMinimumBars > 0 &&
                              window.project().score.notes.size() == 10 &&
                              window.project().image == original.image);
                    window.findChild<QPushButton *>("editorPropertiesToggle")->setChecked(false);
                    QApplication::processEvents();
                    check("Closing the properties panel returns the width to the score",
                          editorControl<QWidget>(window, "inspectorScroll")->isHidden() &&
                              window.scoreView()->width() >= window.centralWidget()->width() - 32);
                    check("Image project uses the numbered editing workspace screenshot",
                          window.grab().save(folder + "/image-editor.png"));
                    views->setCurrentIndex(0);
                    check("Returning to the original only switches the canvas and toolbar",
                          !window.numberedEditorActive() &&
                              !editorControl<QWidget>(window, "numberedEditorToolbar")->isVisible() &&
                              canvas() == source && window.project().score.notes[1].durationTicks == 240);
                    const auto path = folder + "/edited-image-score.jpp";
                    saveProject(path, window.project());
                    window.setProject(loadProject(path));
                    QApplication::processEvents();
                    check("Reopening preserves edited playback and returns to the unchanged original raster",
                          views->currentIndex() == 0 && canvas() == source &&
                              window.project().score.notes.size() == 10 &&
                              window.timeline().events[1].midiPitch == 63 &&
                              window.project().score.notes[1].durationTicks == 240);
                    check("Original image-score workspace screenshot",
                          window.grab().save(folder + "/image-original.png"));
                    setup(fixture(false));
                    window.selectNumberedInput(numberedDuration(window.project().score));
                    key(Qt::Key_Q);
                    check("The same piano keys enter notes into an authored score",
                          window.project().score.notes.size() == 3 &&
                              window.timeline().events.back().midiPitch == 60);
                    entry->trigger();
                    key(Qt::Key_5);
                    check("Turning piano entry off restores the existing numbered keys",
                          window.project().score.notes.size() == 4 &&
                              window.project().score.notes.back().degree == 5);
                });
            const auto scoreKey = [&](int key, quint32 scan = 0, Qt::KeyboardModifiers mods = Qt::NoModifier)
            {
                QKeyEvent event(QEvent::KeyPress, key, mods, scan, 0, 0);
                QApplication::sendEvent(window.scoreView(), &event);
            };
            attempt("right arrow stops at the next input position",
                    [&]
                    {
                        auto single = fixture(false);
                        single.score.notes.back().durationTicks = 240;
                        setup(single);
                        window.selectNumberedInput(1920);
                        window.selectNote(1, false);
                        const auto before = window.project().score;
                        scoreKey(Qt::Key_Right);
                        check("Right leaves the last note at its exact end, not a previously clicked empty beat",
                              window.materialSelection().selected == -1 &&
                                  window.materialSelection().inputTick == 720 &&
                                  window.scoreView()->currentNoteIndex() == -1);
                        scoreKey(Qt::Key_Right);
                        window.updatePlayback();
                        check("A second Right does not wrap or add a rest or history",
                              window.materialSelection().selected == -1 &&
                                  window.materialSelection().inputTick == 720 &&
                                  window.project().score == before && !window.hasUnsavedChanges());
                        scoreKey(Qt::Key_Left);
                        check("Left returns to the last written note", window.materialSelection().selected == 1);
                        scoreKey(Qt::Key_Right);
                        scoreKey(Qt::Key_5, 0x4c, Qt::KeypadModifier);
                        const auto &notes = window.project().score.notes;
                        check("Typing at the input position appends without overwriting the last note",
                              notes.size() == 3 && notes[1].degree == 3 && notes[2].degree == 5 &&
                                  window.timeline().events.at(2).startTick == 720);
                        window.undoMaterialEdit();
                        check("One undo returns to the clean input position",
                              !window.hasUnsavedChanges() && window.project().score == before &&
                                  window.materialSelection().selected == -1 &&
                                  window.materialSelection().inputTick == 720);

                        auto full = fixture(false, 1);
                        full.score.notes.resize(4);
                        setup(full);
                        window.selectNote(3, false);
                        scoreKey(Qt::Key_Right);
                        scoreKey(Qt::Key_Right);
                        check("A full last bar has a single append position without adding measures",
                              window.materialSelection().selected == -1 &&
                                  window.materialSelection().inputTick == 1920 &&
                                  window.project().score.editorMinimumBars == 1 && !window.hasUnsavedChanges());
                        scoreKey(Qt::Key_6);
                        check("Typing at the end of a full bar starts the next bar",
                              window.project().score.notes.size() == 5 &&
                                  window.project().score.notes.back().degree == 6 &&
                                  window.project().score.notes.back().measure == 1);

                        setup(fixture());
                        window.selectNumberedVoice(2);
                        window.selectNote(0, false);
                        scoreKey(Qt::Key_Right);
                        scoreKey(Qt::Key_Right);
                        check("Right stops at the active voice end even when another voice continues",
                              window.materialSelection().activeVoice == 2 &&
                                  window.materialSelection().selected == -1 &&
                                  window.materialSelection().inputTick == 480 && !window.hasUnsavedChanges());
                    });
            attempt("arrow navigation in the displayed score",
                    [&]
                    {
                        auto image = fixture(false, 0);
                        image.generatedNotation = false;
                        image.score.notes.resize(32);
                        image.image = renderNumberedScore(image.score);
                        // The scan has four notes per row. Re-engraving fits four measures per row.
                        for (int i = 0; i < 32; ++i)
                        {
                            auto &note = image.score.notes[std::size_t(i)];
                            note.line = i / 4;
                            const double x = note.line == 1 ? 60 + 120 * (i % 4) : 80 + 200 * (i % 4);
                            note.source = {x, 100.0 + note.line * 150 + (i % 3), 24, 32};
                        }
                        setup(image);
                        auto *step = window.findChild<QAction *>("menuPianoStepEntry");
                        for (bool enabled : {false, true})
                        {
                            step->setChecked(enabled);
                            scoreKey(Qt::Key_Right, 0xe04d);
                            scoreKey(Qt::Key_Down, 0xe050);
                            window.updatePlayback();
                            check(enabled ? "F4 leaves arrow selection on the nearest note in the next row"
                                          : "The idle playback refresh keeps the arrow selection visible",
                                  window.materialSelection().selected == 6 &&
                                      window.scoreView()->currentNoteIndex() == 6);
                            scoreKey(Qt::Key_Up, 0xe048);
                            scoreKey(Qt::Key_Left, 0xe04b);
                            check("Up and Left return to the first note without editing",
                                  window.materialSelection().selected == 0 && !window.hasUnsavedChanges());
                        }
                        window.setNumberedImageReflow(true);
                        window.selectNote(1, false);
                        scoreKey(Qt::Key_Down, 0xe050);
                        check("Vertical movement uses reflowed rows without moving source anchors",
                              window.materialSelection().selected == 17 &&
                                  window.project().score.notes == image.score.notes);
                        auto parts = fixture();
                        auto &lower = parts.numberedComposition->voices[1].notes;
                        lower.resize(3);
                        lower[0].durationTicks = lower[1].durationTicks = 240;
                        setup(parts);
                        window.selectNote(1, false);
                        scoreKey(Qt::Key_Down, 0xe050);
                        check("Down selects the aligned lower voice at its own note index",
                              window.materialSelection().activeVoice == 2 &&
                                  window.materialSelection().selected == 2);
                        scoreKey(Qt::Key_Up, 0xe048);
                        check("Up restores the aligned upper note without adding history",
                              window.materialSelection().activeVoice == 1 &&
                                  window.materialSelection().selected == 1 && !window.hasUnsavedChanges());
                        step->setChecked(false);
                    });
            attempt("selected note keyboard edits",
                    [&]
                    {
                        auto single = fixture(false);
                        auto &target = single.score.notes[1];
                        target.durationTicks = 240;
                        target.accidental = 1;
                        target.lyric = "唱";
                        setup(single);
                        window.selectNote(1, false);
                        const int originalPitch = window.timeline().events.at(1).midiPitch;
                        auto *step = window.findChild<QAction *>("menuPianoStepEntry");
                        step->setChecked(true);
                        for (int octave : {1, 0, -1, 0, 1})
                        {
                            const bool up = octave > window.project().score.notes[1].octave;
                            scoreKey(up ? Qt::Key_Up : Qt::Key_Down, up ? 0xe048 : 0xe050, Qt::ShiftModifier);
                            check("Shift arrows move only the selected pitch by one octave across middle C",
                                  window.materialSelection().selected == 1 &&
                                      window.project().score.notes[0].octave == 0 &&
                                      window.project().score.notes[1].octave == octave &&
                                      window.timeline().events.at(1).midiPitch == originalPitch + octave * 12);
                            const auto &box = window.project().score.notes[1].source;
                            const auto &image = window.project().image;
                            const int x = qRound(box.x + box.width / 2);
                            const bool upperDot = qGray(image.pixel(x, qRound(box.y - 5))) < 128;
                            // The eighth-note underline sits between the digit and its lower dot.
                            const bool lowerDot = qGray(image.pixel(x, qRound(box.y + box.height + 13))) < 128;
                            check("The printed octave dot follows the selected pitch across zero",
                                  upperDot == (octave > 0) && lowerDot == (octave < 0));
                        }
                        constexpr quint32 pad[] = {0x52, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47};
                        for (bool keypad : {false, true})
                        {
                            bool preserved = true;
                            for (int degree = 1; degree <= 7; ++degree)
                            {
                                scoreKey(Qt::Key_0 + degree, keypad ? pad[degree] : degree + 1,
                                         keypad ? Qt::KeypadModifier : Qt::NoModifier);
                                const auto &note = window.project().score.notes[1];
                                preserved &= window.materialSelection().selected == 1 &&
                                             window.project().score.notes.size() == 2 && note.degree == degree &&
                                             note.octave == 1 && note.accidental == 1 &&
                                             note.durationTicks == 240 && note.lyric == target.lyric;
                            }
                            check(keypad ? "Numpad 1-7 change only the degree"
                                         : "Number row 1-7 change only the degree",
                                  preserved);
                        }
                        step->setChecked(false);
                        const auto beforeDelete = window.project().score;
                        scoreKey(Qt::Key_Delete, 0xe053);
                        check("Delete removes only the selected note",
                              window.project().score.notes.size() == 1 &&
                                  window.project().score.notes.front().degree == 1);
                        window.undoMaterialEdit();
                        check("Undo restores the deleted note and its selection",
                              window.materialSelection().selected == 1 && window.project().score == beforeDelete);
                        scoreKey(Qt::Key_0, pad[0], Qt::KeypadModifier);
                        const auto rest = window.project().score;
                        const int history = window.session().history().stack().index();
                        scoreKey(Qt::Key_Up, 0xe048, Qt::ShiftModifier);
                        check("Numpad zero makes a rest and Shift+Up leaves it unchanged",
                              rest.notes.size() == 2 && rest.notes[1].degree == 0 &&
                                  rest.notes[1].durationTicks == 240 && window.project().score == rest &&
                                  window.session().history().stack().index() == history);
                        window.selectNumberedInput(numberedDuration(rest));
                        const int preset = window.inputOctave();
                        scoreKey(Qt::Key_Down, 0xe050, Qt::ShiftModifier);
                        check("No selection means no octave edit or entry preset change",
                              window.materialSelection().selected == -1 && window.inputOctave() == preset &&
                                  window.project().score == rest &&
                                  window.session().history().stack().index() == history);
                        single.score.notes[0].octave = -4;
                        single.score.notes[1].octave = 4;
                        setup(single);
                        scoreKey(Qt::Key_Down, 0xe050, Qt::ShiftModifier);
                        window.selectNote(1, false);
                        scoreKey(Qt::Key_Up, 0xe048, Qt::ShiftModifier);
                        check("Octave limits do not create empty undo steps",
                              !window.hasUnsavedChanges() && window.project().score.notes[0].octave == -4 &&
                                  window.project().score.notes[1].octave == 4);
                        single.score.tonic = 11;
                        target.degree = 7;
                        target.octave = 3;
                        setup(single);
                        window.selectNote(1, false);
                        scoreKey(Qt::Key_Up, 0xe048, Qt::ShiftModifier);
                        check("A MIDI pitch above 127 is rejected even below the written octave limit",
                              window.project().score.notes[1].octave == 3 && !window.hasUnsavedChanges());
                    });
            attempt(
                "editor commands and printed markings",
                [&]
                {
                    auto original = fixture(false, 0);
                    original.score.notes.resize(7);
                    for (int index = 0; index < 7; ++index)
                        original.score.notes[std::size_t(index)].degree = index + 1;
                    original.image = renderNumberedScore(original.score);
                    original.generatedNotation = false;
                    original.score.repeats = {{2, 6, 2, 4}};
                    setup(original);
                    auto *views = window.findChild<QComboBox *>("numberedImageView");
                    views->setCurrentIndex(1);
                    auto *piano = window.findChild<QAction *>("menuPianoStepEntry");
                    piano->setChecked(true);
                    window.selectNote(2, false);
                    scoreKey(Qt::Key_Right, 0xe04d);
                    check("Physical Right selects the next note even with piano step entry on",
                          window.materialSelection().selected == 3 && window.project().score.notes[3].degree == 4);
                    scoreKey(Qt::Key_Delete, 0xe053);
                    check("Physical Delete removes instead of playing the piano-mapped note",
                          window.project().score.notes.size() == 6 && window.project().score.notes[3].degree == 5);
                    window.undoMaterialEdit();
                    window.selectNote(3, false);
                    scoreKey(Qt::Key_Insert, 0xe052, Qt::ShiftModifier);
                    check("Shift+Insert creates a rest before the selected note and remaps repeat bounds",
                          window.materialSelection().selected == 3 && window.project().score.notes.size() == 8 &&
                              !window.project().score.notes[3].hasImageAnchor &&
                              window.project().score.notes[3].degree == 0 &&
                              window.project().score.repeats.front() == RepeatSection{2, 7, 2, 5} &&
                              window.timeline().valid());
                    scoreKey(Qt::Key_R);
                    check("The inserted rest can be replaced directly by a piano pitch",
                          window.project().score.notes[3].degree == 4 &&
                              window.project().score.notes[4].degree == 4);
                    window.undoMaterialEdit();
                    window.undoMaterialEdit();
                    window.selectNote(1, false);
                    scoreKey(Qt::Key_Insert, 0xe052);
                    check("Insert creates a rest after the selected note inside the score",
                          window.materialSelection().selected == 2 && window.project().score.notes.size() == 8 &&
                              window.project().score.notes[2].degree == 0);
                    window.undoMaterialEdit();
                    const auto unmarked = renderScoreOutput(window.project()).image;
                    window.selectNote(0, false);
                    const auto duration = window.timeline().durationTicks;
                    scoreKey(Qt::Key_9, 0x0a, Qt::ShiftModifier);
                    window.selectNote(1, false);
                    scoreKey(Qt::Key_0, 0x0b, Qt::ShiftModifier);
                    check("Piano step entry keys add printable parentheses without changing pitch or duration",
                          window.project().score.notes[0].openingParenthesis &&
                              window.project().score.notes[1].closingParenthesis &&
                              window.project().score.notes[0].degree == 1 &&
                              window.project().score.notes[1].degree == 2 &&
                              window.timeline().durationTicks == duration &&
                              window.project().image == original.image &&
                              renderScoreOutput(window.project()).image != unmarked);
                    QObject responder;
                    QTimer::singleShot(0, &responder,
                                       []
                                       {
                                           if (auto *dialog =
                                                   qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
                                           {
                                               dialog->setDoubleValue(2);
                                               dialog->accept();
                                           }
                                       });
                    window.findChild<QAction *>("menuNumberedPickup")->trigger();
                    const auto measures = window.numberedEditorMeasures(window.project().score);
                    auto engraved = window.project().score;
                    renderNumberedScore(engraved);
                    check("Opening bar dialog and renderer use the chosen two-beat pickup",
                          window.project().score.pickupTicks == 2 * TicksPerQuarter &&
                              measures.front().end == 2 * TicksPerQuarter && engraved.notes[2].measure == 1);
                    const auto beforeMeterChange = projectToJson(window.project());
                    editorControl<QSpinBox>(window, "meterTop")->setValue(2);
                    check("A meter that would turn the pickup into a full bar is rejected atomically",
                          editorControl<QSpinBox>(window, "meterTop")->value() == 4 &&
                              projectToJson(window.project()) == beforeMeterChange);
                    const auto path = folder + "/numbered-edit-fix.jpp";
                    saveProject(path, window.project());
                    const auto reopened = loadProject(path);
                    check(
                        "JPP roundtrip preserves parentheses, pickup and the original raster",
                        reopened.score.notes[0].openingParenthesis && reopened.score.notes[1].closingParenthesis &&
                            reopened.score.pickupTicks == 2 * TicksPerQuarter && reopened.image == original.image);
                    views->setCurrentIndex(0);
                    check("Returning to the original preserves selected note index",
                          window.materialSelection().selected == 1);
                    piano->setChecked(false);
                });
            attempt(
                "main editor live piano input",
                [&]
                {
                    auto score = fixture(false);
                    score.score.bpm = 30;
                    score.score.notes[0].degree = 4;
                    score.score.notes[1].degree = 6;
                    setup(score);
                    auto *panel = editorControl<PianoInputPanel>(window, "editorKeyboardHost");
                    auto *keys = panel->keyboard_;
                    auto *preview = panel->preview_;
                    auto *toggle = window.findChild<QPushButton *>("editorKeyboardToggle");
                    auto *properties = window.findChild<QPushButton *>("editorPropertiesToggle");
                    const bool hadKeyboard = toggle->isChecked();
                    const bool hadProperties = properties->isChecked();
                    const auto previousSize = window.size();
                    panel->silentForCheck_ = true;
                    const auto restore = qScopeGuard(
                        [&]
                        {
                            panel->useStepMode();
                            panel->releaseAudio();
                            panel->silentForCheck_ = false;
                            toggle->setChecked(hadKeyboard);
                            properties->setChecked(hadProperties);
                            window.resize(previousSize);
                        });
                    window.resize(1320, 940);
                    window.activateWindow();
                    toggle->setChecked(true);
                    properties->setChecked(true);
                    editorControl<QTabWidget>(window, "editorInspectorTabs")->setCurrentIndex(0);
                    QApplication::processEvents();
                    const auto numpad = [](QWidget *target, QEvent::Type type, int digit, bool repeat = false)
                    {
                        QKeyEvent key(type, Qt::Key_0 + digit, Qt::KeypadModifier, 0x4e + digit, 0x60 + digit, 0,
                                      QString::number(digit), repeat);
                        QApplication::sendEvent(target, &key);
                    };
                    click("pianoModeStep");
                    auto *middleC = keys->findChild<QPushButton *>("piano_0_1_0");
                    middleC->click();
                    check("Step mode edits the selected note without recording",
                          !panel->capturing() && window.project().score.notes[0].degree == 1);
                    window.undoMaterialEdit();
                    auto *step = window.findChild<QAction *>("menuPianoStepEntry");
                    step->setChecked(false);
                    step->trigger();
                    check("F4 enables piano step entry",
                          step->shortcut() == QKeySequence(Qt::Key_F4) && step->isChecked());
                    click("pianoModeFree");
                    check("Free playing clears the F4 step-entry toggle", !step->isChecked());
                    window.scoreView()->setFocus();
                    scoreKey(Qt::Key_Right, 0xe04d);
                    scoreKey(Qt::Key_Up, 0xe048, Qt::ShiftModifier);
                    numpad(window.scoreView(), QEvent::KeyPress, 2);
                    numpad(window.scoreView(), QEvent::KeyRelease, 2);
                    check("The focused score handles arrows and digits before the live piano",
                          panel->held_.empty() && window.materialSelection().selected == 1 &&
                              window.project().score.notes[1].degree == 2 &&
                              window.project().score.notes[1].octave == 1);
                    scoreKey(Qt::Key_Delete, 0xe053);
                    check("The focused score consumes Delete even in free play",
                          panel->held_.empty() && window.project().score.notes.size() == 1);
                    scoreKey(Qt::Key_Right);
                    numpad(window.scoreView(), QEvent::KeyPress, 3);
                    numpad(window.scoreView(), QEvent::KeyRelease, 3);
                    check("Numpad entry follows the score cursor into the empty slot",
                          panel->held_.empty() && window.project().score.notes.size() == 2 &&
                              window.project().score.notes.back().degree == 3);
                    window.undoMaterialEdit();
                    window.undoMaterialEdit();
                    window.undoMaterialEdit();
                    window.undoMaterialEdit();
                    check("Undo restores the original notes after keyboard edits",
                          !window.hasUnsavedChanges() && window.project().score.notes.size() == 2 &&
                              window.project().score.notes[1].degree == 6 &&
                              window.project().score.notes[1].octave == 0);
                    auto *title = window.findChild<QLineEdit *>("editorTitle");
                    title->setFocus();
                    const auto text = title->text();
                    title->setCursorPosition(int(text.size()));
                    numpad(title, QEvent::KeyPress, 1);
                    check("Text fields receive numpad input without sounding a key",
                          title->text() == text + "1" && panel->held_.empty() && !middleC->isDown());
                    numpad(title, QEvent::KeyRelease, 1);
                    title->setText(text);
                    keys->setFocus();
                    numpad(keys, QEvent::KeyPress, 1);
                    check("Free mode sounds middle C without changing the score",
                          middleC->isDown() && !panel->capturing() && !window.hasUnsavedChanges());
                    numpad(keys, QEvent::KeyRelease, 1);
                    click("pianoModeLive");
                    window.selectNote(1, false);
                    panel->countIn_->setChecked(false);
                    panel->metronome_->setChecked(false);
                    auto *grid = panel->grid_;
                    grid->setCurrentIndex(grid->findData(120));
                    const auto before = projectToJson(window.project());
                    const int history = window.session().history().stack().index();
                    click("pianoLiveRecord");
                    QApplication::processEvents();
                    check("Recording keeps the keyboard usable and locks the score",
                          panel->capturing() && panel->isVisible() && keys->isEnabled() && keys->isVisible() &&
                              preview->isVisible() &&
                              (!window.scoreView()->isVisible() || !window.scoreView()->isEnabled()));
                    keys->setFocus();
                    const auto empty = preview->grab().toImage();
                    numpad(keys, QEvent::KeyPress, 1);
                    numpad(keys, QEvent::KeyRelease, 1, true);
                    numpad(keys, QEvent::KeyPress, 1, true);
                    check("Auto-repeat does not release or duplicate a held numpad note",
                          preview->noteCount() == 1 && preview->heldCount() == 1 && middleC->isDown());
                    numpad(keys, QEvent::KeyPress, 2);
                    check("The live preview shows the chord before any score edit",
                          preview->noteCount() == 2 && preview->heldCount() == 2 && preview->voiceCount() == 2 &&
                              preview->rowCount() == 1 && preview->rowHand(0) == PianoHand::Right &&
                              preview->rowDepth(0) == 2 && preview->grab().toImage() != empty &&
                              projectToJson(window.project()) == before);
                    const auto liveWindow = window.grab();
                    numpad(keys, QEvent::KeyRelease, 1);
                    check("Releasing C leaves only D held", preview->heldCount() == 1 && !middleC->isDown());
                    QKeyEvent sustain(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
                    QApplication::sendEvent(keys, &sustain);
                    check("Space holds the sustain pedal", panel->pedal_);
                    QEvent deactivate(QEvent::WindowDeactivate);
                    QApplication::sendEvent(&window, &deactivate);
                    check("Window deactivation releases keys and sustain without losing the chord",
                          !panel->pedal_ && panel->held_.empty() && preview->heldCount() == 0 &&
                              preview->noteCount() == 2 && panel->capturing());
                    const auto rasters = numberedRasterizationCount();
                    panel->saveRecordingDraft();
                    check("Live autosave leaves the document, history and score images unchanged",
                          projectToJson(window.project()) == before &&
                              window.session().history().stack().index() == history &&
                              !window.hasUnsavedChanges() && numberedRasterizationCount() == rasters);
                    const auto draft = loadProject(window.session().numberedDraftPath());
                    check("The recording draft reopens with both voices and the original suffix",
                          draft.numberedComposition && draft.numberedComposition->voices.size() == 2 &&
                              draft.numberedComposition->voices[0].hand == PianoHand::Right &&
                              draft.numberedComposition->voices[1].hand == PianoHand::Right &&
                              draft.processing.value("numberedDraft").toBool() &&
                              compositionPlaybackPlan(draft.score, *draft.numberedComposition).events.size() ==
                                  4 &&
                              !draft.score.notes.empty() && draft.score.notes.back().degree == 6);
                    check("Main editor live preview screenshot", liveWindow.save(folder + "/main-piano-live.png"));
                    window.resize(980, 700);
                    QApplication::processEvents();
                    const auto inside = [&](QWidget *widget)
                    {
                        return widget->isVisible() && !widget->size().isEmpty() &&
                               window.rect().contains(QRect(widget->mapTo(&window, QPoint()), widget->size()));
                    };
                    check("The narrow recording layout keeps the preview, keyboard and stop button in view",
                          window.size() == QSize(980, 700) && inside(preview) && inside(keys) &&
                              inside(panel->record_));
                    click("pianoLiveRecord");
                    const auto insertedChord = [&](int duration)
                    {
                        if (!window.project().numberedComposition ||
                            window.project().numberedComposition->voices.size() != 2)
                            return false;
                        const auto plan = window.activeAccompanimentPlan();
                        const auto &events = plan.events;
                        return events.size() == 4 && events[0].midiPitch == 65 && events[0].startTick == 0 &&
                               events[1].startTick == 480 && events[2].startTick == 480 &&
                               std::min(events[1].midiPitch, events[2].midiPitch) == 60 &&
                               std::max(events[1].midiPitch, events[2].midiPitch) == 62 &&
                               events[1].durationTicks == duration && events[2].durationTicks == duration &&
                               events[3].midiPitch == 69 && events[3].startTick == 480 + duration;
                    };
                    check("Stop inserts one chord before the selected note and preserves both original notes",
                          !panel->capturing() && window.scoreView()->isVisible() &&
                              window.scoreView()->isEnabled() && insertedChord(120) &&
                              window.session().history().stack().index() == history + 1);
                    grid->setCurrentIndex(grid->findData(240));
                    for (bool countIn : {true, false})
                    {
                        panel->countIn_->setChecked(countIn);
                        click("pianoLiveRecord");
                        check(countIn ? "The new count-in starts" : "The empty recording starts",
                              panel->capturing() && panel->beats_.countingIn() == countIn);
                        click("pianoLiveRecord");
                        check(countIn ? "Cancelling count-in keeps the previous take"
                                      : "Stopping an empty recording keeps the previous take",
                              !panel->capturing() && panel->take_.size() == 2 && panel->requantize_->isVisible() &&
                                  panel->requantize_->isEnabled() && insertedChord(120) &&
                                  window.session().history().stack().index() == history + 1);
                    }
                    click("pianoLiveRequantize");
                    check("Requantizing replaces the take instead of inserting it twice",
                          insertedChord(240) && window.session().history().stack().index() == history + 2);
                    window.undoMaterialEdit();
                    check("Undoing quantization restores the recorded take", insertedChord(120));
                    window.undoMaterialEdit();
                    check("One recording undo returns to the original score and save point",
                          projectToJson(window.project()) == before && !window.hasUnsavedChanges());
                    window.redoMaterialEdit();
                    check("One redo restores the whole chord", insertedChord(120));
                    click("pianoLiveRecord");
                    numpad(keys, QEvent::KeyPress, 2);
                    numpad(keys, QEvent::KeyRelease, 2);
                    click("pianoLiveRecord");
                    grid->setCurrentIndex(grid->findData(120));
                    check("The new take can be requantized before switching scores",
                          panel->take_.size() == 1 && panel->requantize_->isVisible() &&
                              panel->requantize_->isEnabled());
                    // Start with a high left-hand key and then play a lower navigation key.
                    window.selectNumberedInput(numberedDuration(window.project().score));
                    click("pianoLiveRecord");
                    const auto physical = [keys](QEvent::Type type, int key, quint32 scan)
                    {
                        QKeyEvent event(type, key, Qt::NoModifier, scan, 0, 0);
                        QApplication::sendEvent(keys, &event);
                    };
                    physical(QEvent::KeyPress, Qt::Key_1, 0x02);
                    physical(QEvent::KeyPress, Qt::Key_Left, 0xe04b);
                    check("The main preview routes high typing keys below low navigation keys",
                          preview->rowCount() == 2 && preview->rowHand(0) == PianoHand::Right &&
                              preview->rowHand(1) == PianoHand::Left && preview->heldCount() == 2);
                    physical(QEvent::KeyRelease, Qt::Key_1, 0x02);
                    physical(QEvent::KeyRelease, Qt::Key_Left, 0xe04b);
                    click("pianoLiveRecord");
                    const auto &parts = window.project().numberedComposition->voices;
                    check("Adding a left-hand row keeps the previous right-hand chord in the melody group",
                          parts.size() == 3 && parts[0].hand == PianoHand::Right &&
                              parts[1].hand == PianoHand::Left && parts[2].hand == PianoHand::Right &&
                              midiPitch(parts[0].notes.back(), 0) == 48 &&
                              midiPitch(parts[1].notes.back(), 0) == 72);
                    check("Both hands in the editor", window.grab().save(folder + "/piano-hands.png"));
                    setup(fixture(false));
                    check("Switching scores clears the prior take and its quantization command",
                          panel->take_.empty() && !panel->requantize_->isVisible() && preview->noteCount() == 0);
                    auto blank = fixture(false);
                    blank.score.notes.clear();
                    blank.score.bpm = 120;
                    setup(blank);
                    click("pianoModeLive");
                    click("pianoLiveRecord");
                    for (int i = 1; i <= 9; ++i)
                    {
                        QKeyEvent press(QEvent::KeyPress, Qt::Key_0 + i, Qt::KeypadModifier);
                        QApplication::sendEvent(keys, &press);
                    }
                    click("pianoLiveRecord");
                    check("A nine-note chord stays pending without replacing the current score",
                          panel->capturing() && panel->take_.size() == 9 && panel->discard_->isVisible() &&
                              window.project().score.notes.empty() && !window.hasUnsavedChanges());
                    check("Cancelling discard leaves the take available",
                          cancelDialogs([&] { click("pianoLiveDiscard"); }) == 1 && panel->take_.size() == 9 &&
                              panel->capturing());
                    QTimer::singleShot(0, panel,
                                       []
                                       {
                                           if (auto *box =
                                                   qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                                               box->done(QMessageBox::Discard);
                                       });
                    click("pianoLiveDiscard");
                    check("Explicit discard restores the original blank editor",
                          !panel->capturing() && panel->take_.empty() && window.scoreView()->isEnabled() &&
                              !window.hasUnsavedChanges());
                    panel->useStepMode();
                    panel->silentForCheck_ = args.isSet("diagnostic-no-audio");
                    click("pianoModeLive");
                    if (!panel->ready_)
                        throw std::runtime_error(panel->session_.errorString().toStdString());
                    panel->metronome_->setChecked(true);
                    grid->setCurrentIndex(grid->findData(240));
                    std::uint64_t frame = 0;
                    const auto syncInput = [&]
                    {
                        if (panel->silentForCheck_ && !panel->session_.setSilentFrameForCheck(frame))
                            throw std::runtime_error("Silent input clock is unavailable");
                    };
                    const auto startTake = [&]
                    {
                        click("pianoLiveRecord");
                        frame = 0;
                        syncInput();
                    };
                    const auto wait = [&](int ms)
                    {
                        // Keep real timer and metronome callbacks running. A slow repaint must not
                        // change the scripted 48 kHz key timestamps used for quantization checks.
                        QEventLoop loop;
                        QTimer::singleShot(ms, Qt::PreciseTimer, &loop, &QEventLoop::quit);
                        loop.exec();
                        frame += std::uint64_t(ms) * 48;
                        syncInput();
                    };
                    startTake();
                    numpad(keys, QEvent::KeyPress, 1);
                    wait(250);
                    numpad(keys, QEvent::KeyRelease, 1);
                    wait(250);
                    auto *middleE = keys->findChild<QPushButton *>("piano_0_3_0");
                    const QPoint center = middleE->rect().center();
                    const QPoint global = middleE->mapToGlobal(center);
                    QMouseEvent mouseDown(QEvent::MouseButtonPress, QPointF(center), QPointF(global),
                                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                    QApplication::sendEvent(middleE, &mouseDown);
                    wait(500);
                    QMouseEvent mouseUp(QEvent::MouseButtonRelease, QPointF(center), QPointF(global),
                                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(middleE, &mouseUp);
                    check("Both the mouse key and numpad contribute to the running preview",
                          preview->noteCount() == 2 && preview->heldCount() == 0 && preview->voiceCount() == 1);
                    click("pianoLiveRecord");
                    const auto &notes = window.project().score.notes;
                    check("Live input into a blank score keeps one rest, two note lengths and no metronome",
                          !panel->capturing() && window.project().numberedComposition &&
                              window.project().numberedComposition->voices.size() == 1 &&
                              window.project().numberedComposition->voices.front().hand == PianoHand::Right &&
                              notes.size() == 3 && notes[0].degree == 1 && notes[0].durationTicks == 240 &&
                              notes[1].degree == 0 && notes[1].durationTicks == 240 && notes[2].degree == 3 &&
                              notes[2].durationTicks == 480);
                    if (panel->take_.size() == 2)
                    {
                        const auto &take = panel->take_;
                        metrics.insert("livePianoHardware", !panel->silentForCheck_);
                        metrics.insert("livePianoFrames",
                                       QJsonArray{qint64(take[0].endFrame - take[0].startFrame),
                                                  qint64(take[1].startFrame - take[0].endFrame),
                                                  qint64(take[1].endFrame - take[1].startFrame)});
                    }
                    window.undoMaterialEdit();
                    check("Undoing the first take restores the empty score",
                          window.project().score.notes.empty() && !window.hasUnsavedChanges() &&
                              window.materialSelection().inputTick == 0);
                    startTake();
                    physical(QEvent::KeyPress, Qt::Key_1, 0x02);
                    wait(250);
                    physical(QEvent::KeyRelease, Qt::Key_1, 0x02);
                    physical(QEvent::KeyPress, Qt::Key_Left, 0xe04b);
                    wait(250);
                    physical(QEvent::KeyRelease, Qt::Key_Left, 0xe04b);
                    check("Non-overlapping typing and navigation keys remain on separate hands",
                          preview->rowCount() == 2 && preview->rowHand(0) == PianoHand::Right &&
                              preview->rowHand(1) == PianoHand::Left && preview->noteCount() == 2);
                    click("pianoLiveRecord");
                    const auto &duet = window.project().numberedComposition;
                    check("Final capture keeps the delayed low melody above the high left-hand opening",
                          duet && duet->voices.size() == 2 && duet->voices[0].hand == PianoHand::Right &&
                              duet->voices[1].hand == PianoHand::Left && duet->voices[0].notes.at(0).degree == 0 &&
                              duet->voices[0].notes.at(0).durationTicks == 240 &&
                              midiPitch(duet->voices[0].notes.at(1), 0) == 48 &&
                              midiPitch(duet->voices[1].notes.at(0), 0) == 72);
                });
            attempt("score export and print",
                    [&]
                    {
                        Project project;
                        project.generatedNotation = true;
                        project.score.title = "Export sample";
                        project.score.editorMinimumBars = 100; // Export should omit these editing placeholders.
                        for (int index = 0; index < 288; ++index)
                        {
                            Note note;
                            note.degree = index % 7 + 1;
                            project.score.notes.push_back(note);
                        }
                        setup(project);
                        const auto before = projectToJson(window.project());
                        const auto beforeImage = window.project().image;
                        const auto exportTo = [&](const char *name, const QString &path)
                        {
                            QTimer::singleShot(
                                0, &window,
                                [&]
                                {
                                    auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                                    if (!dialog)
                                        return;
                                    dialog->setDirectory(QFileInfo(path).absolutePath());
                                    dialog->selectFile(path);
                                    if (auto *filename = dialog->findChild<QLineEdit *>("fileNameEdit"))
                                        filename->setText(path);
                                    QMetaObject::invokeMethod(dialog, "accept");
                                });
                            window.findChild<QAction *>(name)->trigger();
                        };
                        // Keep repeat runs out of the interactive overwrite confirmation.
                        QTemporaryDir exports(folder + "/score-output-XXXXXX");
                        if (!exports.isValid())
                            throw std::runtime_error("Cannot create score export fixture");
                        const auto pngPath = exports.filePath("score-output.png");
                        const auto pdfPath = exports.filePath("score-output.pdf");
                        exportTo("menuExportScorePng", pngPath);
                        exportTo("menuExportScorePdf", pdfPath);
                        const QImage png(pngPath);
                        check("PNG export writes a clean score without editor placeholders",
                              !png.isNull() && png.width() == beforeImage.width() &&
                                  png.height() < beforeImage.height());
                        const auto pageCount = [](const QString &path)
                        {
                            QFile file(path);
                            if (!file.open(QIODevice::ReadOnly))
                                return 0;
                            const auto bytes = file.readAll();
                            if (!bytes.startsWith("%PDF-"))
                                return 0;
                            const QRegularExpression page(QStringLiteral(R"(/Type\s*/Page\b)"));
                            int count = 0;
                            for (auto pages = page.globalMatch(QString::fromLatin1(bytes)); pages.hasNext();)
                            {
                                pages.next();
                                ++count;
                            }
                            return count;
                        };
                        const int pdfPages = pageCount(pdfPath);
                        metrics.insert("scorePdfPages", pdfPages);
                        check("PDF export paginates a long score", pdfPages >= 2);
                        QPrinter printer(QPrinter::HighResolution);
                        printer.setOutputFormat(QPrinter::PdfFormat);
                        printer.setPageSize(QPageSize(QPageSize::A4));
                        const auto printPath = exports.filePath("score-print.pdf");
                        printer.setOutputFileName(printPath);
                        const auto rendered = renderScoreOutput(window.project());
                        const bool printed = printScoreOutput(printer, rendered);
                        const int printedPages = pageCount(printPath);
                        metrics.insert("scorePrintPages", printedPages);
                        check("Print uses the same complete score on the printer device",
                              printed && printedPages >= 2);
                        auto *print = window.findChild<QAction *>("menuPrintScore");
                        check("Print is available through the standard shortcut",
                              print && print->shortcut() == QKeySequence::Print);
                        check("Export and print leave the editable project unchanged",
                              projectToJson(window.project()) == before && window.project().image == beforeImage &&
                                  !window.hasUnsavedChanges());
                        Project repeated;
                        repeated.notationStyle = NotationStyle::Numbered;
                        repeated.score.notes.resize(8);
                        const auto plain = renderScoreOutput(repeated).image;
                        repeated.score.repeats = {{1, 5, 2, 3}};
                        const auto marked = renderScoreOutput(repeated).image;
                        repeated.score.repeats.front().count = 3;
                        const auto threePasses = renderScoreOutput(repeated).image;
                        repeated.score.repeats.front().firstEndingNote = -1;
                        check("Score output preserves repeat positions, counts and alternate endings",
                              plain != marked && marked != threePasses &&
                                  threePasses != renderScoreOutput(repeated).image);
                        auto polyphonic = fixture();
                        const auto voices = renderScoreOutput(polyphonic);
                        check("Authored multivoice score can be exported", !voices.image.isNull());
                    });
            attempt("stacked piano chords",
                    [&]
                    {
                        auto project = fixture(true, 8);
                        auto &composition = *project.numberedComposition;
                        auto &voices = composition.voices;
                        voices[0].hand = PianoHand::Right;
                        voices[1].hand = PianoHand::Left;
                        voices[1].notes.resize(2);
                        Note gap, upper, lower;
                        gap.degree = 0;
                        upper.degree = 5;
                        upper.lyric = "唱";
                        lower.degree = 3;
                        lower.octave = -1;
                        voices.push_back({3, "Upper chord", {gap, upper}, PianoHand::Right});
                        voices.push_back({4, "Lower chord", {gap, lower}, PianoHand::Left});
                        composition.nextId = 5;
                        const auto rasters = numberedRasterizationCount();
                        validateNumberedCompositionLayout(project.score, composition);
                        check("Chord layout preflight creates no images", rasters == numberedRasterizationCount());
                        NumberedScoreLayout layout;
                        project.image = renderNumberedComposition(project.score, composition, 3, layout);
                        const auto &right = voices[0].notes[1].source;
                        const auto &left = voices[1].notes[1].source;
                        const auto &high = voices[2].notes[1].source;
                        const auto &low = voices[3].notes[1].source;
                        const auto center = [](const SourceRect &box) { return box.x + box.width / 2; };
                        check("Chord members share the beat and stack inside their own hand",
                              std::abs(center(high) - center(right)) < 1 &&
                                  std::abs(center(low) - center(left)) < 1 && right.y + right.height < high.y &&
                                  high.y + high.height < left.y && left.y + left.height < low.y &&
                                  high.y - right.y < 120);
                        check("Only the two hand labels remain, and no empty chord rows trail the notes",
                              layout.voiceLabels.size() == 4 && layout.voiceLabels[0].voiceId == 1 &&
                                  layout.voiceLabels[1].voiceId == 2 && layout.systems.size() == 2 &&
                                  layout.systems[1].height() < layout.systems[0].height());
                        check("Silent spacers keep time without creating false hit targets",
                              !voices[2].notes.front().hasImageAnchor && !voices[3].notes.front().hasImageAnchor &&
                                  voices[2].notes.front().durationTicks == TicksPerQuarter &&
                                  layout.notes.size() == 6 && project.score.notes[1].lyric == upper.lyric);
                        for (const auto &hit : layout.notes)
                        {
                            const auto &note = numberedVoice(composition, hit.voiceId).notes.at(hit.noteIndex);
                            const auto &box = note.source;
                            check("Every stacked note is editable at the rendered location",
                                  note.degree && hit.bounds == QRectF(box.x, box.y, box.width, box.height));
                        }
                        const auto output = renderScoreOutput(project);
                        const QRect music(0, 0, int(layout.measures.at(0).right()),
                                          int(std::ceil(low.y + low.height)));
                        check("Export keeps both hands aligned and drops trailing editor rows",
                              output.image.height() < project.image.height() &&
                                  output.image.height() >= music.height() &&
                                  output.image.copy(music) == project.image.copy(music));
                    });
            attempt("translation",
                    [&]
                    {
                        setup(fixture());
                        window.languages().setLanguage("en_US");
                        QApplication::processEvents();
                        auto *propertyTitle = window.findChild<QLineEdit *>("editorTitle");
                        auto *propertyTempo = window.findChild<QDoubleSpinBox *>("editorTempo");
                        check("Property accessible label follows the installed language",
                              propertyTitle && propertyTitle->accessibleName() == trText("ui.editor.title"));
                        check("Properties do not repeat the tempo unit",
                              propertyTempo && propertyTempo->suffix().isEmpty());
                        QApplication::processEvents();
                        check("Position text retranslates immediately",
                              window.findChild<QLabel *>("editorPosition")->text().startsWith("Measure"));
                        auto *keys = window.findChild<QComboBox *>("editorKey");
                        check("Property key names retranslate", keys->itemText(3) == trText("ui.key.3"));
                        bool translated = false;
                        for (auto *item : window.scoreView()->scene()->items())
                            if (auto *text = dynamic_cast<QGraphicsSimpleTextItem *>(item))
                                translated |= text->text() == trText("ui.editor.add_bars");
                        check("Canvas add-bars text retranslates immediately", translated);
                        window.languages().setLanguage("zh_CN");
                    });
            writeJsonReport(args.value("report"), {{"passed", passed}, {"checks", checks}, {"metrics", metrics}});
            QTextStream(stdout) << "NUMBERED_REVIEW passed=" << passed << " checks=" << checks.size() << Qt::endl;
            app.exit(passed ? 0 : 3);
        });
}
} // namespace singlilt
