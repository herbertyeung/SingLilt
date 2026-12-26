// Numbered editor creation, input, history and persistence regressions.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "NumberedEditorCheck.h"
#include "NumberedCheckControls.h"
#include "application/PianoTranscription.h"
#include "cli/JsonReport.h"
#include "domain/NumberedEditing.h"
#include "i18n/LanguageManager.h"
#include "storage/NumberedCompositionStore.h"
#include "storage/ProjectStore.h"
#include "ui/MainWindow.h"
#include "ui/NewScoreDialog.h"
#include "ui/NumberedEditorToolbar.h"
#include "ui/PianoInputPanel.h"
#include "ui/PianoPerformanceDialog.h"
#include "ui/PianoTakeView.h"
#include "ui/ScoreView.h"
#include "ui/ThemeManager.h"
#include "ui/WorkspaceHeader.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLineF>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace singlilt
{
namespace
{
bool checkPianoKeyboardGuide(MainWindow &window)
{
    bool correct = false;
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *piano = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                           if (!piano || piano->objectName() != "pianoPerformanceDialog")
                               return;
                           if (auto *more = piano->findChild<QPushButton *>("pianoKeyboardHelp"))
                           {
                               QTimer::singleShot(
                                   0, piano,
                                   [piano, &correct]
                                   {
                                       auto *guide = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                                       if (!guide || guide == piano)
                                           return;
                                       const auto *mainQ = guide->findChild<QLabel *>("pianoBinding10");
                                       const auto *navEnd = guide->findChild<QLabel *>("pianoBindinge04f");
                                       const auto *padOne = guide->findChild<QLabel *>("pianoBinding4f");
                                       correct = mainQ && mainQ->text().endsWith("C4") && navEnd &&
                                                 navEnd->text().endsWith("D5") && padOne &&
                                                 padOne->text().endsWith("C4");
                                       guide->reject();
                                   });
                               more->click();
                           }
                           piano->reject();
                       });
    window.findChild<QAction *>("menuPianoPerformance")->trigger();
    return correct;
}
} // namespace

void runNumberedEditorCheck(MainWindow &window, const QCommandLineParser &args, QApplication &app)
{
    QTimer::singleShot(
        100, &window,
        [&window, &args, &app]
        {
            QJsonArray checks;
            const auto folder = QFileInfo(args.value("report")).absolutePath();
            QDir().mkpath(folder);
            auto check = [&checks](const char *name, bool passed)
            {
                checks.append(QJsonObject{{"name", name}, {"passed", passed}});
                if (!passed)
                    throw std::runtime_error(name);
            };
            auto click = [&window](const char *name)
            {
                auto *button = window.findChild<QAbstractButton *>(name);
                if (!button)
                    throw std::runtime_error(name);
                button->click();
            };
            auto key = [&window](int code)
            {
                QKeyEvent event(QEvent::KeyPress, code, Qt::NoModifier);
                QApplication::sendEvent(window.scoreView(), &event);
            };
            bool passed = true;
            try
            {
                const auto trigger = [&window](const char *name)
                {
                    auto *action = window.findChild<QAction *>(name);
                    if (!action)
                        throw std::runtime_error(name);
                    action->trigger();
                };
                check("Launch opens a clean, editable four-bar numbered project",
                      window.numberedEditorActive() && !window.hasUnsavedChanges() &&
                          window.scoreView()->hasFocus() && window.project().score.notes.empty() &&
                          window.numberedLayout().slots.size() == 16 &&
                          !editorControl<QPushButton>(window, "play")->isEnabled());
                check("Launch gives the score the full width and keeps practice in the menu",
                      editorControl<QWidget>(window, "inspectorScroll")->isHidden() &&
                          editorControl<PianoInputPanel>(window, "editorKeyboardHost")->isHidden() &&
                          !editorControl<QPushButton>(window, "practiceModeButton")->isVisible() &&
                          window.findChild<QToolButton *>("editorOpen")->isVisible() &&
                          !window.findChild<QAction *>("menuPracticeMode")->isEnabled());
                for (const auto *name : {"editorOpen", "editorNew", "editorSave", "editorUndo", "editorRedo"})
                {
                    auto *button = editorControl<QToolButton>(window, name);
                    check("Document commands use accessible icons with tooltips",
                          button->isVisible() && button->toolButtonStyle() == Qt::ToolButtonIconOnly &&
                              !button->icon().isNull() && !button->toolTip().isEmpty() &&
                              !button->accessibleName().isEmpty());
                }
                auto *position = editorControl<QLabel>(window, "editorPosition");
                check("Input position shares the status bar",
                      position->isVisible() && window.statusBar()->isAncestorOf(position));
                const int lineHeight = window.fontMetrics().height();
                const int headerBudget = qMax(36, 2 * lineHeight);
                const int toolsBudget = qMax(64, 4 * lineHeight);
                check("Score follows the compact header and tool rows",
                      window.scoreView()->mapTo(window.centralWidget(), QPoint()).y() <=
                          headerBudget + toolsBudget + 8);
                check("Startup screenshot", window.grab().save(folder + "/startup-editor.png"));
                key(Qt::Key_1);
                check("First numeric key adds a note and enables ordinary playback without switching",
                      window.project().score.notes.size() == 1 &&
                          editorControl<QPushButton>(window, "play")->isEnabled() &&
                          window.numberedEditorActive() && window.hasUnsavedChanges() &&
                          window.findChild<QWidget *>("practiceTransportControls")->isHidden() &&
                          window.findChild<QAction *>("menuPracticeMode")->isEnabled());
                trigger("menuUndo");
                check("Undo restores the untouched startup document",
                      !window.hasUnsavedChanges() && window.project().score.notes.empty());
                const auto original = scoreToJson(window.project().score);
                QTimer::singleShot(0, &window,
                                   []
                                   {
                                       if (auto *dialog =
                                               qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                                           dialog->reject();
                                   });
                window.findChild<QAction *>("menuNew")->trigger();
                check("Cancel new leaves current score intact", original == scoreToJson(window.project().score));
                QTimer::singleShot(
                    0, &window,
                    [&folder, &check]
                    {
                        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        if (!dialog)
                            return;
                        auto *details = dialog->findChild<QToolButton *>("newScoreDetails");
                        auto *subtitle = dialog->findChild<QLineEdit *>("editorSubtitle");
                        check("New score gives priority to title, key, meter and tempo",
                              details->isVisible() && !subtitle->isVisible() &&
                                  dialog->findChild<QDoubleSpinBox *>("editorTempo")->isVisible());
                        check("Compact new-score screenshot", dialog->grab().save(folder + "/new-score.png"));
                        details->click();
                        check("Optional score metadata is accessible on demand", subtitle->isVisible());
                        auto *newTitle = dialog->findChild<QLineEdit *>("editorTitle");
                        newTitle->clear();
                        auto *newScore = dynamic_cast<NewScoreDialog *>(dialog);
                        check("Blank titles keep the numbered score default",
                              newScore && newScore->score().title == NewScoreDialog::initialScore().title);
                        newTitle->setText(QStringLiteral("春日练习"));
                        subtitle->setText(QStringLiteral("简谱创作 · 四小节起步"));
                        dialog->findChild<QLineEdit *>("editorComposer")->setText(QStringLiteral("示例作者"));
                        dialog->accept();
                    });
                window.findChild<QAction *>("menuNew")->trigger();
                check("New creates four empty bars at 120 BPM",
                      window.project().score.notes.empty() && window.project().score.editorMinimumBars == 4 &&
                          window.project().score.bpm == 120);
                check("Empty score has 16 input slots", window.numberedLayout().slots.size() == 16);
                check("New activates authoring workspace", window.numberedEditorActive());
                check("Header owns shared undo and redo actions",
                      window.findChild<QToolButton *>("editorUndo")->defaultAction() ==
                              editorControl<QAction>(window, "menuUndo") &&
                          window.findChild<QToolButton *>("editorRedo")->defaultAction() ==
                              editorControl<QAction>(window, "menuRedo"));
                check("Authoring hides legacy context row and navigation buttons",
                      editorControl<QWidget>(window, "scoreContextToolbar")->isHidden() &&
                          !window.findChild<QPushButton *>("songPracticeTask"));
                auto *toolTabs = window.findChild<QTabWidget *>("editorToolTabs");
                check("Panel controls share the category tab row",
                      toolTabs->cornerWidget(Qt::TopRightCorner) ==
                          window.findChild<QWidget *>("editorPanelToggles"));

                editorControl<QTabWidget>(window, "editorInspectorTabs")->setCurrentIndex(0);
                window.resize(1320, 940);
                QApplication::processEvents();
                window.scoreView()->fitWidth();
                check("Empty workspace screenshot", window.grab().save(folder + "/empty-editor.png"));
                key(Qt::Key_1);
                key(Qt::Key_2);
                key(Qt::Key_3);
                check("Numeric entry advances without overwriting",
                      window.project().score.notes.size() == 3 && window.project().score.notes.back().degree == 3);
                click("editorDuration240");
                key(Qt::Key_4);
                check("Duration applies to new notes", window.project().score.notes.back().durationTicks == 240);
                click("editorKeyboardToggle");
                click("editorPropertiesToggle");
                window.selectNote(0, false);
                click("piano_1_5_1");
                check("Piano changes selected pitch", window.project().score.notes[0].degree == 5 &&
                                                          window.project().score.notes[0].octave == 1 &&
                                                          window.project().score.notes[0].accidental == 1);
                click("editorUndo");
                check("Undo restores pitch", window.project().score.notes[0].degree == 1);
                click("editorRedo");
                check("Redo restores pitch", window.project().score.notes[0].degree == 5);
                QTimer::singleShot(
                    0, &window,
                    [&folder]
                    {
                        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        if (!dialog)
                            return;
                        dialog->findChild<QPlainTextEdit *>("numberedLyricsText")
                            ->setPlainText(QStringLiteral("(春风)%_来"));
                        dialog->grab().save(folder + "/lyrics.png");
                        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
                    });
                click("editorLyrics");
                check("Lyrics grouping blank and extension", window.project().score.notes[0].lyric == "春风" &&
                                                                 window.project().score.notes[1].lyric.empty() &&
                                                                 window.project().score.notes[2].lyric == "—" &&
                                                                 window.project().score.notes[3].lyric == "来");
                auto *title = window.findChild<QLineEdit *>("editorTitle");
                title->setText(QStringLiteral("春日新作"));
                QMetaObject::invokeMethod(title, "editingFinished");
                check("Properties edit reaches score", window.project().score.title == "春日新作");
                const auto countBefore = window.project().score.notes.size();
                QKeyEvent textKey(QEvent::KeyPress, Qt::Key_7, Qt::NoModifier, "7");
                QApplication::sendEvent(title, &textKey);
                check("Text input does not enter a note", window.project().score.notes.size() == countBefore);
                title->setText(QStringLiteral("春日新作"));
                click("editorAddBars");
                check("Add four measures", numberedBarCount(window.project().score) == 8);
                click("editorUndo");
                check("Undo restores blank layout", numberedBarCount(window.project().score) == 4);
                window.selectNumberedInput(1920);
                key(Qt::Key_6);
                check("Skipped beats become rests", numberedDuration(window.project().score) == 2160 &&
                                                        window.project().score.notes[4].degree == 0);
                window.selectNote(0, false);
                click("editorBarBefore");
                check("Measure insertion shifts melody",
                      window.project().score.notes[0].degree == 0 &&
                          window.project().score.notes[0].durationTicks == 1920);
                click("editorUndo");
                const auto path = folder + "/roundtrip.jpp";
                saveProject(path, window.project());
                const auto loaded = loadProject(path);
                check("Save reopen preserves metadata and notes",
                      scoreToJson(loaded.score) == scoreToJson(window.project().score));
                auto invalid = scoreToJson(loaded.score);
                invalid.insert("editorMinimumBars", -1);
                bool rejected = false;
                try
                {
                    scoreFromJson(invalid);
                }
                catch (const std::exception &)
                {
                    rejected = true;
                }
                check("Malformed layout rejected", rejected);
                QApplication::processEvents();
                window.scoreView()->fitWidth();
                check("Edited screenshot", window.grab().save(folder + "/editor.png"));
                check("Shared document shortcuts retained",
                      editorControl<QAction>(window, "menuUndo")->shortcut() == QKeySequence::Undo &&
                          window.findChild<QAction *>("menuNew")->shortcut() == QKeySequence::New &&
                          window.findChild<QAction *>("menuSave")->shortcut() == QKeySequence::Save);
                editorControl<QTabWidget>(window, "editorInspectorTabs")->setCurrentIndex(1);
                const QString committedLyric = editorControl<QLineEdit>(window, "lyricAEditor")->text();
                editorControl<QLineEdit>(window, "lyricAEditor")->setText("Unapplied header test lyric");
                QTimer::singleShot(0, &window,
                                   []
                                   {
                                       auto *message =
                                           qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                                       if (message && message->button(QMessageBox::Cancel))
                                           message->button(QMessageBox::Cancel)->click();
                                   });
                trigger("menuPracticeMode");
                check("Cancelling mode switch preserves note draft and edit selection",
                      window.numberedEditorActive() &&
                          editorControl<QPushButton>(window, "correctionModeButton")->isChecked() &&
                          !editorControl<QPushButton>(window, "practiceModeButton")->isChecked() &&
                          editorControl<QLineEdit>(window, "lyricAEditor")->text() ==
                              "Unapplied header test lyric");
                editorControl<QLineEdit>(window, "lyricAEditor")->setText(committedLyric);
                editorControl<QTabWidget>(window, "editorInspectorTabs")->setCurrentIndex(0);
                click("editorKeyboardToggle");

                trigger("menuPracticeMode");
                check("Preview keeps document commands without old button rows",
                      editorControl<WorkspaceHeader>(window, "workspaceHeader")->isVisible() &&
                          editorControl<QWidget>(window, "numberedEditorToolbar")->isHidden() &&
                          editorControl<QWidget>(window, "scoreContextToolbar")->isHidden() &&
                          editorControl<PianoInputPanel>(window, "editorKeyboardHost")->isHidden() &&
                          window.findChild<QToolButton *>("editorSave")->isVisible());
                const auto previewScore = scoreToJson(window.project().score);
                key(Qt::Key_5);
                check("Preview blocks score entry", scoreToJson(window.project().score) == previewScore);
                check("Preview screenshot", window.grab().save(folder + "/preview.png"));
                trigger("menuCorrectionMode");
                check("Return to editor restores tools",
                      window.numberedEditorActive() &&
                          !editorControl<QWidget>(window, "numberedEditorToolbar")->isHidden());
                check("Panel preference survives preview roundtrip",
                      editorControl<PianoInputPanel>(window, "editorKeyboardHost")->isHidden());
                click("editorKeyboardToggle");
                const auto theme = window.themes().mode();
                window.themes().setMode(ThemeMode::Dark);
                QApplication::processEvents();
                check("Dark editor screenshot", window.grab().save(folder + "/editor-dark.png"));
                const auto materialBeforeZoom = scoreToJson(window.project().score);
                const bool dirtyBeforeZoom = window.hasUnsavedChanges();
                auto *zoom = window.findChild<QDoubleSpinBox *>("scoreZoomPercent");
                zoom->setValue(200);
                QApplication::processEvents();
                check("Percentage control sets manual zoom",
                      std::abs(window.scoreView()->zoom() - 2) < 1e-6 && !window.scoreView()->isFittingWidth());
                click("scoreZoomIn");
                check("Zoom-in control and displayed percentage agree",
                      std::abs(window.scoreView()->zoom() - 2.3) < 1e-6 && std::abs(zoom->value() - 230) < .1);
                click("scoreZoomOut");
                check("Zoom-out reverses zoom-in", std::abs(window.scoreView()->zoom() - 2) < 1e-6);
                const auto wheel = [&window](QPoint pixelDelta, QPoint angleDelta)
                {
                    const QPoint anchor = window.scoreView()->viewport()->rect().center() + QPoint(40, 25);
                    QWheelEvent event(QPointF(anchor),
                                      QPointF(window.scoreView()->viewport()->mapToGlobal(anchor)), pixelDelta,
                                      angleDelta, Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
                    QApplication::sendEvent(window.scoreView()->viewport(), &event);
                };
                const QPoint zoomAnchor = window.scoreView()->viewport()->rect().center() + QPoint(40, 25);
                const auto anchorBefore = window.scoreView()->mapToScene(zoomAnchor);
                wheel({}, QPoint(0, 120));
                check("Ctrl-wheel keeps the pointer's score position",
                      std::abs(window.scoreView()->zoom() - 2.3) < 1e-6 &&
                          QLineF(anchorBefore, window.scoreView()->mapToScene(zoomAnchor)).length() < 2);
                const auto wheelZoom = window.scoreView()->zoom();
                wheel({}, {});
                check("Zero wheel delta does not shrink score", window.scoreView()->zoom() == wheelZoom);
                wheel(QPoint(0, 30), {});
                check("Pixel-delta trackpad zoom works", window.scoreView()->zoom() > wheelZoom);
                window.scoreView()->setZoom(50);
                check("Maximum zoom clamps and disables plus",
                      window.scoreView()->zoom() == ScoreView::MaximumZoom &&
                          !window.findChild<QPushButton *>("scoreZoomIn")->isEnabled());
                window.scoreView()->setZoom(.01);
                check("Minimum zoom clamps and disables minus",
                      window.scoreView()->zoom() == ScoreView::MinimumZoom &&
                          !window.findChild<QPushButton *>("scoreZoomOut")->isEnabled());
                window.scoreView()->setZoom(std::numeric_limits<double>::quiet_NaN());
                check("Nonfinite zoom is ignored", window.scoreView()->zoom() == ScoreView::MinimumZoom);
                click("scoreZoomReset");
                check("Actual-size button resets scale", window.scoreView()->zoom() == 1 && zoom->value() == 100);
                QKeyEvent zoomKey(QEvent::KeyPress, Qt::Key_Plus, Qt::ControlModifier);
                QApplication::sendEvent(window.scoreView(), &zoomKey);
                check("Focused Ctrl-plus zooms", std::abs(window.scoreView()->zoom() - 1.15) < 1e-6);
                QKeyEvent resetKey(QEvent::KeyPress, Qt::Key_0, Qt::ControlModifier);
                QApplication::sendEvent(window.scoreView(), &resetKey);
                check("Focused Ctrl-zero resets scale without entering rest",
                      window.scoreView()->zoom() == 1 &&
                          scoreToJson(window.project().score) == materialBeforeZoom);
                zoom->setValue(175);
                trigger("menuPracticeMode");
                QApplication::processEvents();
                trigger("menuCorrectionMode");
                QApplication::processEvents();
                check("Manual zoom survives preview roundtrip",
                      std::abs(window.scoreView()->zoom() - 1.75) < 1e-6);
                click("editorPropertiesToggle");
                QApplication::processEvents();
                click("editorPropertiesToggle");
                QApplication::processEvents();
                check("Manual zoom survives inspector resize", std::abs(window.scoreView()->zoom() - 1.75) < 1e-6);
                QImage originalImage(720, 500, QImage::Format_RGB32);
                originalImage.fill(Qt::white);
                editorControl<ScoreView>(window, "staffSourceView")->setScore(originalImage, Score{});
                editorControl<QTabWidget>(window, "staffScoreTabs")->setTabVisible(1, true);
                editorControl<QTabWidget>(window, "staffScoreTabs")->setCurrentIndex(1);
                QApplication::processEvents();
                zoom->setValue(150);
                check("Zoom controls target the displayed original view",
                      editorControl<ScoreView>(window, "staffSourceView")->zoom() == 1.5 &&
                          window.scoreView()->zoom() == 1.75);
                editorControl<QTabWidget>(window, "staffScoreTabs")->setCurrentIndex(0);
                editorControl<QTabWidget>(window, "staffScoreTabs")->setTabVisible(1, false);
                QApplication::processEvents();
                check("Returning to score restores its independent ratio", zoom->value() == 175);
                window.resize(1100, 800);
                QApplication::processEvents();
                check("Manual zoom survives window resize", window.scoreView()->zoom() == 1.75);
                window.resize(1320, 940);
                QApplication::processEvents();
                check("Zoom does not dirty or mutate score",
                      scoreToJson(window.project().score) == materialBeforeZoom &&
                          window.hasUnsavedChanges() == dirtyBeforeZoom);
                zoom->setValue(100);
                window.scoreView()->horizontalScrollBar()->setValue(
                    window.scoreView()->horizontalScrollBar()->minimum());
                window.scoreView()->verticalScrollBar()->setValue(
                    window.scoreView()->verticalScrollBar()->minimum());
                check("Zoomed screenshot", window.grab().save(folder + "/zoom-100.png"));
                click("scoreZoomFit");
                QApplication::processEvents();
                check("Fit-width resumes automatic fitting",
                      window.scoreView()->isFittingWidth() &&
                          window.scoreView()->horizontalScrollBar()->maximum() == 0);
                check("Zoom controls screenshot", window.grab().save(folder + "/zoom-controls.png"));

                window.themes().setMode(theme);

                window.resize(980, 700);
                QApplication::processEvents();
                window.scoreView()->fitWidth();
                check("Small window retains requested geometry", window.size() == QSize(980, 700));
                window.scoreView()->verticalScrollBar()->setValue(
                    window.scoreView()->verticalScrollBar()->minimum());
                check("Small screenshot", window.grab().save(folder + "/editor-small.png"));
                auto *header = editorControl<WorkspaceHeader>(window, "workspaceHeader");
                check("Document bar remains compact", header->height() <= headerBudget);
                const auto titleBounds =
                    QRect(header->titleLabel()->mapTo(header, QPoint()), header->titleLabel()->size());
                auto *open = window.findChild<QToolButton *>("editorOpen");
                const auto openBounds = QRect(open->mapTo(header, QPoint()), open->size());
                check("Title and the visible Open command do not overlap", !titleBounds.intersects(openBounds));
                check("Save command visible at minimum window width",
                      window.findChild<QToolButton *>("editorSave")->isVisible());
                const QString savedTitle = title->text();
                const QString longTitle(200, QChar(0x6625));
                title->setText(longTitle);
                QMetaObject::invokeMethod(title, "editingFinished");
                QApplication::processEvents();
                check("Long title is elided with full tooltip",
                      header->titleLabel()->text().endsWith(QChar(0x2026)) &&
                          header->titleLabel()->toolTip() == longTitle);
                title->setText(savedTitle);
                QMetaObject::invokeMethod(title, "editingFinished");

                click("editorKeyboardToggle");
                check("Keyboard collapses",
                      editorControl<PianoInputPanel>(window, "editorKeyboardHost")->isHidden());
                click("editorKeyboardToggle");
                Project empty;
                empty.generatedNotation = true;
                empty.score.editorMinimumBars = 4;
                empty.score.notes.push_back(Note{});
                window.setProject(empty);
                window.scoreView()->setZoom(1.25);
                QApplication::processEvents();
                check("Deferred document layout does not override a newer manual zoom",
                      window.scoreView()->zoom() == 1.25);
                window.setCorrectionMode(true);
                window.selectNote(0, false);
                click("editorDeleteNote");
                check("Last note deletion restores empty slots",
                      window.project().score.notes.empty() && window.numberedLayout().slots.size() == 16);
                saveProject(folder + "/empty.jpp", window.project());
                check("Empty project roundtrip", loadProject(folder + "/empty.jpp").score.notes.empty());
                Project poly;
                poly.generatedNotation = true;
                poly.score.title = "多声部练习";
                poly.score.editorMinimumBars = 4;
                poly.score.notes = {Note{}, Note{}};
                poly.score.notes[1].degree = 3;
                window.setProject(poly);
                window.setCorrectionMode(true);
                window.scoreView()->setZoom(.6);
                click("voiceAdd");
                check("Add voice creates authoritative composition",
                      window.project().numberedComposition &&
                          window.project().numberedComposition->voices.size() == 2 &&
                          window.materialSelection().activeVoice == 2 && window.project().score.notes.empty());
                click("editorUndo");
                check("Undo first voice addition restores legacy document",
                      !window.project().numberedComposition && window.project().score.notes.size() == 2);
                click("editorRedo");
                check("Redo voice addition restores empty input origin",
                      window.project().numberedComposition && window.materialSelection().activeVoice == 2 &&
                          window.materialSelection().inputTick == 0);
                key(Qt::Key_5);
                key(Qt::Key_6);
                check("Entry targets only the selected voice",
                      numberedVoice(*window.project().numberedComposition, 1).notes[0].degree == 1 &&
                          numberedVoice(*window.project().numberedComposition, 2).notes[0].degree == 5);
                window.selectNote(0, false);
                window.findChild<QComboBox *>("numberedDynamics")->setCurrentIndex(2);
                click("editorAccent");
                click("editorStaccato");
                const auto marked = numberedVoice(*window.project().numberedComposition, 2).notes[0];
                check("Mark tools update selected note",
                      marked.dynamicLevel == 2 && marked.accent && marked.staccato);
                const auto plan = window.activeAccompanimentPlan();
                const auto found = std::find_if(plan.events.begin(), plan.events.end(), [](const auto &event)
                                                { return event.midiPitch == 67 && event.startTick == 0; });
                check("UI marks reach actual playback plan", found != plan.events.end() && found->velocity == 64 &&
                                                                 found->durationTicks == 240 &&
                                                                 plan.events.size() == 4);
                auto *voices = window.findChild<QComboBox *>("numberedVoiceSelector");
                voices->setCurrentIndex(voices->findData(1));
                check("Voice switch restores its own notes and preserves zoom",
                      window.project().score.notes[0].degree == 1 &&
                          std::abs(window.scoreView()->zoom() - .6) < 1e-6);
                const auto &composition = *window.project().numberedComposition;
                check("Shared measure starts align across voices",
                      std::abs(numberedVoice(composition, 1).notes[0].source.x -
                               numberedVoice(composition, 2).notes[0].source.x) < .1 &&
                          numberedVoice(composition, 2).notes[0].source.y >
                              numberedVoice(composition, 1).notes[0].source.y);
                const auto hit =
                    std::find_if(window.numberedLayout().notes.begin(), window.numberedLayout().notes.end(),
                                 [](const auto &note) { return note.voiceId == 2 && note.noteIndex == 0; });
                check("All voice notes have hit identities", hit != window.numberedLayout().notes.end());
                const auto point = window.scoreView()->mapFromScene(hit->bounds.center());
                QMouseEvent press(QEvent::MouseButtonPress, QPointF(point),
                                  QPointF(window.scoreView()->viewport()->mapToGlobal(point)), Qt::LeftButton,
                                  Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(window.scoreView()->viewport(), &press);
                check("Canvas hit selects voice and note",
                      window.materialSelection().activeVoice == 2 && window.materialSelection().selected == 0);
                QTimer::singleShot(0, &window,
                                   []
                                   {
                                       if (auto *dialog =
                                               qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
                                       {
                                           dialog->setTextValue("低声部");
                                           dialog->accept();
                                       }
                                   });
                click("voiceRename");
                click("voiceUp");
                check("Rename and reorder preserve stable identity",
                      window.project().numberedComposition->voices.front().id == 2 &&
                          window.project().numberedComposition->voices.front().name == "低声部");
                window.selectNote(0, false);
                QTimer::singleShot(
                    0, &window,
                    []
                    {
                        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        if (!dialog)
                            return;
                        dialog->findChild<QPlainTextEdit *>("numberedLyricsText")->setPlainText("低音");
                        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
                    });
                click("editorLyrics");
                check("Lyrics are independent per voice",
                      numberedVoice(*window.project().numberedComposition, 2).notes[0].lyric == "低" &&
                          numberedVoice(*window.project().numberedComposition, 1).notes[0].lyric.empty());
                check("Only one shared instrument control is shown",
                      !editorControl<QComboBox>(window, "programA")->isHidden() &&
                          editorControl<QComboBox>(window, "programB")->isHidden());
                const auto beforeDelete =
                    numberedCompositionToJson(window.project().score, *window.project().numberedComposition);
                QTimer::singleShot(0, &window,
                                   []
                                   {
                                       if (auto *message =
                                               qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                                           message->button(QMessageBox::Cancel)->click();
                                   });
                click("voiceRemove");
                check("Voice deletion cancel preserves material",
                      numberedCompositionToJson(window.project().score, *window.project().numberedComposition) ==
                          beforeDelete);
                QTimer::singleShot(0, &window,
                                   []
                                   {
                                       if (auto *message =
                                               qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                                           message->button(QMessageBox::Yes)->click();
                                   });
                click("voiceRemove");
                check("Voice deletion removes only selected part",
                      window.project().numberedComposition->voices.size() == 1 &&
                          window.project().numberedComposition->voices[0].id == 1);
                click("editorUndo");
                check("Undo restores full voice and marks",
                      window.materialSelection().activeVoice == 2 &&
                          numberedCompositionToJson(window.project().score,
                                                    *window.project().numberedComposition) == beforeDelete);
                window.selectNote(0, false);
                click("editorBarBefore");
                check("Measure operation shifts every voice equally",
                      numberedVoice(*window.project().numberedComposition, 1).notes[0].degree == 0 &&
                          numberedVoice(*window.project().numberedComposition, 2).notes[0].degree == 0);
                click("editorUndo");
                const auto multiPath = folder + "/composition.jpp";
                saveProject(multiPath, window.project());
                auto reopened = loadProject(multiPath);
                check("Versioned save reopens all voices and marks",
                      projectToJson(reopened).value("schemaVersion").toInt() == 7 &&
                          numberedCompositionToJson(reopened.score, *reopened.numberedComposition) ==
                              beforeDelete);
                auto malformed = projectToJson(reopened);
                auto payload = malformed.value("numberedComposition").toObject();
                auto entries = payload.value("voices").toArray();
                auto duplicate = entries[1].toObject();
                duplicate.insert("id", entries[0].toObject().value("id"));
                entries[1] = duplicate;
                payload.insert("voices", entries);
                malformed.insert("numberedComposition", payload);
                bool invalidRejected = false;
                try
                {
                    projectFromJson(malformed, reopened.image);
                }
                catch (const std::exception &)
                {
                    invalidRejected = true;
                }
                check("Duplicate persisted voice identity is rejected", invalidRejected);
                window.setProject(reopened);
                window.setCorrectionMode(true);
                voices->setCurrentIndex(voices->findData(1));
                check("Selection is not a document edit", !window.hasUnsavedChanges());
                window.resize(1320, 940);
                window.scoreView()->fitWidth();
                QApplication::processEvents();
                window.scoreView()->verticalScrollBar()->setValue(
                    window.scoreView()->verticalScrollBar()->minimum());
                check("Multi-voice screenshot", window.grab().save(folder + "/voices.png"));
                voices->setCurrentIndex(voices->findData(2));
                window.findChild<QTabWidget *>("editorToolTabs")->setCurrentIndex(4);
                window.selectNote(0, false);
                QApplication::processEvents();
                check("Mark toolbar screenshot", window.grab().save(folder + "/marks.png"));
                window.findChild<QTabWidget *>("editorToolTabs")->setCurrentIndex(2);
                check("Voice toolbar screenshot", window.grab().save(folder + "/voice-tools.png"));
                const auto voicesTheme = window.themes().mode();
                const auto scorePixels = window.project().image;
                window.themes().setMode(ThemeMode::Dark);
                QEventLoop settleTheme;
                QTimer::singleShot(80, &settleTheme, &QEventLoop::quit);
                settleTheme.exec();
                check("Theme changes preserve score pixels", window.project().image == scorePixels);
                check("Rendered voice score image", window.project().image.save(folder + "/voices-score.png"));
                check("Dark multi-voice screenshot", window.grab().save(folder + "/voices-dark.png"));
                window.themes().setMode(voicesTheme);
                window.resize(980, 700);
                QApplication::processEvents();
                check("Multi-voice narrow layout",
                      window.size() == QSize(980, 700) && window.grab().save(folder + "/voices-small.png"));

                click("voiceAdd");
                check("Empty active voice still retains full playback duration",
                      window.project().score.notes.empty() && window.timeline().durationTicks == 960 &&
                          editorControl<QPushButton>(window, "play")->isEnabled());

                check("Piano is available from the Edit menu and authoring toolbar",
                      window.findChild<QAction *>("menuPianoPerformance") &&
                          window.findChild<QAbstractButton *>("editorPianoPerformance"));
                check("Piano guide distinguishes the main, navigation and number-pad zones",
                      checkPianoKeyboardGuide(window));
                const auto keyHand = [](int key, quint32 scan, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
                {
                    QKeyEvent event(QEvent::KeyPress, key, modifiers, scan, 0, 0);
                    return PianoPerformanceDialog::sourceHand(PianoPerformanceDialog::typingKeySource(event));
                };
                check("Navigation, arrows and number pad use the right hand regardless of Num Lock or Shift",
                      keyHand(Qt::Key_Insert, 0xe052) == PianoHand::Right &&
                          keyHand(Qt::Key_Delete, 0xe053) == PianoHand::Right &&
                          keyHand(Qt::Key_Left, 0xe04b, Qt::ShiftModifier) == PianoHand::Right &&
                          keyHand(Qt::Key_End, 0x4f, Qt::KeypadModifier) == PianoHand::Right &&
                          keyHand(Qt::Key_1, 0x4f, Qt::KeypadModifier) == PianoHand::Right &&
                          keyHand(Qt::Key_Slash, 0xe035, Qt::KeypadModifier) == PianoHand::Right);
                check("Shared characters and equal pitches on the main keyboard still use the left hand",
                      keyHand(Qt::Key_1, 0x02) == PianoHand::Left && keyHand(Qt::Key_Q, 0x10) == PianoHand::Left &&
                          keyHand(Qt::Key_Slash, 0x35) == PianoHand::Left);
                {
                    PianoSession session;
                    check("Count-in and recording clicks do not create notes",
                          session.openSilentForCheck() && session.click(true) && session.beginTake() &&
                              session.click(false) && session.liveNotes().empty());
                    const auto firstKey = session.noteOn(60);
                    const auto held = session.liveNotes();
                    check("A pressed key defaults to the right hand in the live take",
                          firstKey && held.size() == 1 && held[0].midi == 60 && held[0].held &&
                              held[0].hand == PianoHand::Right);
                    QEventLoop clockDelay;
                    QTimer::singleShot(20, &clockDelay, &QEventLoop::quit);
                    clockDelay.exec();
                    const auto live = session.liveNotes();
                    check("The held note advances without changing its onset",
                          live.size() == 1 && live[0].startFrame == held[0].startFrame &&
                              live[0].endFrame > held[0].endFrame && live[0].held);
                    check("The sustain pedal accepts a physical key release",
                          session.setPedal(true) && session.noteOff(*firstKey));
                    const auto released = session.liveNotes();
                    const auto secondKey = session.noteOn(62, PianoHand::Left);
                    check("Sustain does not extend the written note or record metronome clicks",
                          released.size() == 1 && !released[0].held && released[0].endFrame >= live[0].endFrame &&
                              secondKey && session.click(true) && session.setPedal(false));
                    const auto captured = session.endTake();
                    check("Stopping closes held keys and clears the live preview",
                          captured && captured->size() == 2 && (*captured)[0].endFrame == released[0].endFrame &&
                              (*captured)[0].hand == PianoHand::Right && (*captured)[1].hand == PianoHand::Left &&
                              (*captured)[1].midi == 62 && !(*captured)[1].held &&
                              (*captured)[1].endFrame >= (*captured)[1].startFrame && session.liveNotes().empty());
                    session.close();
                    check("A closed piano rejects input and reopens with no held keys",
                          !session.noteOn(64) && session.openSilentForCheck() && session.beginTake() &&
                              session.liveNotes().empty());
                    const auto leftC = session.noteOn(60, PianoHand::Left);
                    const auto rightC = session.noteOn(60, PianoHand::Right);
                    check("Opposite hands can release a unison independently under sustain",
                          leftC && rightC && leftC != rightC && session.setPedal(true) &&
                              session.noteOff(*leftC) && session.setPedal(false));
                    const auto unison = session.liveNotes();
                    check("Releasing the pedal leaves the right-hand C4 held",
                          unison.size() == 2 && unison[0].hand == PianoHand::Left && !unison[0].held &&
                              unison[1].hand == PianoHand::Right && unison[1].held && session.allOff());
                    const auto twoHands = session.endTake();
                    check("Focus loss closes both notes without changing their hands",
                          twoHands && twoHands->size() == 2 && !(*twoHands)[0].held && !(*twoHands)[1].held &&
                              (*twoHands)[0].hand == PianoHand::Left && (*twoHands)[1].hand == PianoHand::Right);
                }
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
                {
                    PianoSession session;
                    check("An event-only native take can outlive its output",
                          session.prepareInterruptedTakeForCheck());
                    const auto captured = session.endTake();
                    check("The native recorder preserves the right-hand zone for released and held keys",
                          captured && captured->size() == 2 && (*captured)[0].hand == PianoHand::Right &&
                              (*captured)[1].hand == PianoHand::Right);
                    check("The SDK accepts simultaneous C4 keys in separate zones",
                          session.prepareInterruptedTakeForCheck(true));
                    const auto unison = session.endTake();
                    check("Native unison capture retains each hand and its independent release frame",
                          unison && unison->size() == 2 && (*unison)[0].hand == PianoHand::Right &&
                              (*unison)[1].hand == PianoHand::Left && (*unison)[0].midi == 60 &&
                              (*unison)[1].midi == 60 && (*unison)[0].startFrame == 0 &&
                              (*unison)[1].startFrame == 0 && (*unison)[0].endFrame == 24000 &&
                              (*unison)[1].endFrame == 36000);
                }
                for (bool startNative : {false, true})
                {
                    PianoSession session;
                    check("The input clock starts without a device",
                          session.openSilentForCheck() && session.beginTake());
                    const auto firstKey = session.noteOn(60, PianoHand::Left);
                    check("The input clock sees one released and one held key",
                          firstKey && session.noteOff(*firstKey) && session.noteOn(64));
                    const auto pending = session.liveNotes();
                    // A fresh event-only SDK session returns HP_NOT_FOUND or a valid take with no keys.
                    check("Attach an independent native recorder without an audio sink",
                          pending.size() == 2 && !pending[0].held && pending[1].held &&
                              session.attachNativeRecorderForCheck(startNative));
                    const auto captured = session.endTake();
                    check(startNative ? "An empty native take recovers both input events"
                                      : "A failed native stop recovers both input events",
                          captured && captured->size() == 2 && session.audioInterrupted() &&
                              (*captured)[0].hand == PianoHand::Left && (*captured)[1].hand == PianoHand::Right &&
                              (*captured)[0].midi == 60 && (*captured)[0].startFrame == pending[0].startFrame &&
                              (*captured)[0].endFrame == pending[0].endFrame && !(*captured)[0].held &&
                              (*captured)[1].midi == 64 && (*captured)[1].startFrame == pending[1].startFrame &&
                              (*captured)[1].endFrame >= pending[1].endFrame && !(*captured)[1].held &&
                              session.liveNotes().empty());
                    session.close();
                    check("Closing clears the recovery warning", !session.audioInterrupted());
                }
#endif
                Score pianoMetadata;
                pianoMetadata.title = "Piano recording";
                pianoMetadata.bpm = 120;
                pianoMetadata.editorMinimumBars = 4;
                {
                    PianoPerformanceDialog liveDialog(pianoMetadata, &window);
                    check("The piano dialog accepts an event-only session",
                          liveDialog.session_.openSilentForCheck());
                    liveDialog.available_ = true;
                    liveDialog.refreshControls();
                    liveDialog.show();
                    QApplication::processEvents();
                    auto *keyboard = liveDialog.findChild<QWidget *>("pianoKeyboard");
                    auto *preview = liveDialog.preview_;
                    check("The live score and keyboard are visible together",
                          keyboard && keyboard->isVisible() && preview && preview->isVisible());
                    const auto sendKey =
                        [keyboard](QEvent::Type type, int code, Qt::KeyboardModifiers mods = Qt::NoModifier)
                    {
                        QKeyEvent event(type, code, mods);
                        QApplication::sendEvent(keyboard, &event);
                    };
                    liveDialog.countIn_->setChecked(false);
                    liveDialog.record_->click();
                    const auto waiting = preview->grab().toImage();
                    sendKey(QEvent::KeyPress, Qt::Key_Q);
                    check("A pressed key draws a held numbered note before recording stops",
                          liveDialog.recording_ && preview->noteCount() == 1 && preview->heldCount() == 1 &&
                              preview->grab().toImage() != waiting && !liveDialog.generate_->isEnabled());
                    check("Playing Q alone reserves the top melody row",
                          preview->rowCount() == 2 && preview->rowHand(0) == PianoHand::Right &&
                              preview->rowDepth(0) == 0 && preview->rowHand(1) == PianoHand::Left &&
                              preview->rowDepth(1) == 1);
                    sendKey(QEvent::KeyPress, Qt::Key_3, Qt::KeypadModifier);
                    const auto chord = preview->grab().toImage();
                    check("Two simultaneous keys draw separate live voices",
                          preview->voiceCount() == 2 && preview->heldCount() == 2 && preview->rowDepth(0) == 1 &&
                              preview->rowDepth(1) == 1 &&
                              liveDialog.grab().save(folder + "/piano-live-dialog.png"));
                    sendKey(QEvent::KeyRelease, Qt::Key_Q);
                    check("Releasing just C4 keeps the chord visible and E4 held",
                          liveDialog.recording_ && preview->noteCount() == 2 && preview->heldCount() == 1 &&
                              preview->grab().toImage() != chord);
                    sendKey(QEvent::KeyPress, Qt::Key_Space);
                    QEvent deactivate(QEvent::WindowDeactivate);
                    QApplication::sendEvent(&liveDialog, &deactivate);
                    check("Losing focus releases the pedal and keys without erasing the live score",
                          liveDialog.recording_ && !liveDialog.pedalDown_ && liveDialog.heldNotes_.empty() &&
                              preview->heldCount() == 0 && preview->noteCount() == 2 &&
                              preview->voiceCount() == 2);
                    liveDialog.record_->click();
                    liveDialog.grid_->setCurrentIndex(liveDialog.grid_->findData(TicksPerQuarter / 2));
                    const auto expectedTake =
                        transcribePianoTake(liveDialog.take_, pianoMetadata, TicksPerQuarter / 2);
                    check("Numpad E4 is the melody and Q remains in the second row after requantizing",
                          expectedTake.voices.size() == 2 && expectedTake.voices[0].hand == PianoHand::Right &&
                              expectedTake.voices[1].hand == PianoHand::Left &&
                              expectedTake.voices[0].notes.at(0).degree == 3 &&
                              expectedTake.voices[1].notes.at(0).degree == 1);
                    int imports = 0;
                    liveDialog.importRequested = [&](Score, const NumberedComposition &draft)
                    {
                        if (draft == expectedTake && draft.voices.size() == 2)
                            ++imports;
                        return imports == 2;
                    };
                    liveDialog.generate_->click();
                    check("Cancel keeps the requantized two-voice recording available for import",
                          imports == 1 && liveDialog.isVisible() && liveDialog.generate_->isEnabled() &&
                              liveDialog.take_.size() == 2 && preview->voiceCount() == 2);
                    liveDialog.countIn_->setChecked(true);
                    liveDialog.record_->click();
                    check("A new count-in keeps the previous preview until capture starts",
                          liveDialog.beatClock_.countingIn() && !liveDialog.recording_ &&
                              preview->noteCount() == 2);
                    liveDialog.record_->click();
                    liveDialog.generate_->click();
                    check("Cancelling count-in allows the previous recording to be accepted",
                          imports == 2 && liveDialog.result() == QDialog::Accepted && !liveDialog.isVisible());
                }
                {
                    PianoPerformanceDialog interrupted(pianoMetadata, &window);
                    interrupted.recording_ = true;
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
                    check("The event-only piano clock records a release and a held note without a sink",
                          interrupted.session_.prepareInterruptedTakeForCheck());
                    interrupted.available_ = true;
                    interrupted.toggleRecording();
#else
                    interrupted.available_ = false;
                    interrupted.finishRecording(
                        std::vector<PianoRecordedNote>{{60, 0, 24000}, {62, 24000, 36000}});
#endif
                    check("Output loss keeps the take and warns before creating a score",
                          interrupted.take_.size() == 2 && interrupted.take_[0].endFrame == 24000 &&
                              interrupted.take_[1].startFrame == 24000 && interrupted.take_[1].endFrame == 36000 &&
                              !interrupted.record_->isEnabled() && interrupted.generate_->isEnabled() &&
                              interrupted.status_->text() == trText("ui.piano.recovered").arg(2));
                    bool recovered = false;
                    interrupted.importRequested = [&recovered](Score, const NumberedComposition &draft)
                    {
                        if (draft.voices.size() != 1)
                            return false;
                        const auto &notes = draft.voices.front().notes;
                        recovered = notes.size() == 2 && notes[0].degree == 1 && notes[0].durationTicks == 480 &&
                                    notes[1].degree == 2 && notes[1].durationTicks == 240;
                        return false;
                    };
                    interrupted.generate_->click();
                    check("The recovered take transcribes correctly and survives a cancelled import",
                          recovered && interrupted.generate_->isEnabled() && interrupted.take_.size() == 2);
                }
                const PianoRecordedNote recording[]{{60, 0, 24000, false, PianoHand::Right},
                                                    {64, 0, 12000, false, PianoHand::Left},
                                                    {62, 36000, 48000, false, PianoHand::Right}};
                const auto piano = transcribePianoTake(recording, pianoMetadata, 120);
                auto answerUnsaved = [&window](QMessageBox::StandardButton answer)
                {
                    QTimer::singleShot(0, &window,
                                       [answer]
                                       {
                                           if (auto *message =
                                                   qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                                               message->button(answer)->click();
                                       });
                };
                const auto previousProject = projectToJson(window.project());
                answerUnsaved(QMessageBox::Cancel);
                check("Cancel piano import keeps the previous score",
                      !window.importPianoTake(pianoMetadata, piano) &&
                          projectToJson(window.project()) == previousProject);
                answerUnsaved(QMessageBox::Discard);
                check("Piano capture opens as an editable new score",
                      window.importPianoTake(pianoMetadata, piano) && window.numberedEditorActive() &&
                          window.hasUnsavedChanges() && window.session().path().isEmpty() &&
                          window.project().numberedComposition &&
                          window.project().numberedComposition->voices.size() == 2 &&
                          window.timeline().durationTicks == 960);
                QTemporaryDir pianoFolder(folder + "/piano-capture-XXXXXX");
                check("Create temporary piano project location", pianoFolder.isValid());
                const auto pianoPath = pianoFolder.filePath("piano-capture.jpp");
                saveProject(pianoPath, window.project());
                const auto pianoReopened = loadProject(pianoPath);
                check("Piano capture saves and reopens with voices and timing intact",
                      pianoReopened.numberedComposition &&
                          pianoReopened.numberedComposition->voices.at(0).hand == PianoHand::Right &&
                          pianoReopened.numberedComposition->voices.at(1).hand == PianoHand::Left &&
                          pianoReopened.score.notes.front().degree == 1 &&
                          numberedCompositionToJson(pianoReopened.score, *pianoReopened.numberedComposition) ==
                              numberedCompositionToJson(window.project().score,
                                                        *window.project().numberedComposition));
                window.setProject(pianoReopened);
                const PianoRecordedNote solo[]{{72, 0, 24000, false, PianoHand::Left}};
                check("Left-hand solo opens as an editable score",
                      window.importPianoTake(pianoMetadata, transcribePianoTake(solo, pianoMetadata, 120)));
                const auto soloPath = pianoFolder.filePath("left-only.jpp");
                saveProject(soloPath, window.project());
                const auto reopenedSolo = loadProject(soloPath);
                check("Left-only JPP retains an empty melody and a playable second row",
                      reopenedSolo.numberedComposition && reopenedSolo.score.notes.empty() &&
                          reopenedSolo.numberedComposition->voices.size() == 2 &&
                          reopenedSolo.numberedComposition->voices[1].hand == PianoHand::Left &&
                          compositionPlaybackPlan(reopenedSolo.score, *reopenedSolo.numberedComposition)
                              .events.at(0).midiPitch == 72);
            }
            catch (const std::exception &error)
            {
                passed = false;
                checks.append(QJsonObject{{"error", QString::fromUtf8(error.what())}});
            }
            writeJsonReport(args.value("report"), {{"passed", passed}, {"checks", checks}});
            QTextStream(stdout) << "NUMBERED_EDITOR passed=" << passed << " checks=" << checks.size() << Qt::endl;
            app.exit(passed ? 0 : 3);
        });
}
} // namespace singlilt
