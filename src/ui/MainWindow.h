// Score workspace, playback controls, and import coordination.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once
#include "NotationRenderer.h"
#include "application/ProjectSession.h"
#include "application/RecognitionCoordinator.h"
#include "audio/OriginalAudioPlayer.h"
#include "audio/PlaybackEngine.h"
#include "domain/AccompanimentTimeline.h"
#include "settings/AppSettings.h"
#include <QFutureWatcher>
#include <QMainWindow>
#include <QPointer>
#include <QStringList>
#include <functional>
#include <memory>
class QBoxLayout;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QDoubleSpinBox;
class QComboBox;
class QLineEdit;
class QCheckBox;
class QPlainTextEdit;
class QCloseEvent;
class QVBoxLayout;
class QAction;
class QMenu;
class QTimer;
class QTabWidget;
class QStackedWidget;
namespace singlilt
{
class PreviewAudioSession;
class ScoreView;
class RecognitionPreviewDialog;
class LanguageManager;
class ThemeManager;
class AccompanimentPanel;
class ClassroomDialog;
class StaffNoteEditor;
class ScorePropertiesPanel;
class NumberedEditorToolbar;
class WorkspaceHeader;
enum class VoiceAction;
class PianoInputPanel;
enum class NumberedEditAction;
class MainWindow : public QMainWindow
{
  public:
    MainWindow(LanguageManager &languageManager, ThemeManager &themes, QWidget *parent = nullptr);
    ~MainWindow() override;
    ProjectSession &session()
    {
        return session_;
    }
    void openFile(const QString &path);
    void importMusicXml(const QString &path, int trackIndex = -1);
    void importStaffImage(const QString &path);
    void importStaffImages(const QStringList &paths);
    bool startLocalStaffRecognitionPages(std::vector<StaffPageInput> pages, QString label,
                                         LocalStaffRecognitionOptions options = {});
    void setStaffPage(int pageIndex, bool fit = true);
    int staffPageIndex() const
    {
        return staffPageIndex_;
    }
    bool startLocalStaffRecognition(QImage image, QString path, LocalStaffRecognitionOptions options = {});
    LocalStaffRecognitionTask &localStaffRecognitionTask()
    {
        return recognition_.staff();
    }
    void setNotationStyle(NotationStyle style);
    void setProject(Project project, bool modified = false,
                    std::optional<NumberedScoreLayout> preparedLayout = std::nullopt);
    void openStaffCorrection();
    void confirmStaffTempo();
    void applyStaffCorrection(Project corrected);
    PlaybackEngine &player()
    {
        return player_;
    }
    const Project &project() const
    {
        return session_.project();
    }
    const Timeline &timeline() const
    {
        return session_.timeline();
    }
    ProjectPracticeSettings currentProjectPractice() const;
    bool hasUnsavedChanges() const
    {
        return session_.dirty();
    }
    bool isRecognizing() const
    {
        return busy_ || recognition_.isRunning();
    }
    CloudRecognitionTask &cloudRecognitionTask()
    {
        return recognition_.cloud();
    }
    bool isAudioLoading() const
    {
        return audioLoading_;
    }
    AudioTranscriptionTask &audioTranscriptionTask()
    {
        return recognition_.audio();
    }
    OriginalAudioPlayer &originalAudioPlayer()
    {
        return originalAudio_;
    }
    void openAudioImport(const QString &path);
    void openClassroom();
    void openOptions(int page = 0);
    bool applyOptions(const AppSettings &settings, const OptionsContext &context);
    OptionsContext optionsContext() const;
    const AppSettings &appSettings() const
    {
        return settings_;
    }

    MaterialSelection materialSelection() const;
    bool numberedEditorActive() const;
    std::vector<NumberedMeasureSpan> numberedEditorMeasures(const Score &score) const;
    bool canReflowNumberedImage() const;
    void setNumberedImageReflow(bool enabled);
    void setCorrectionMode(bool correction);
    void selectNote(int index, bool seek = true);
    void selectNumberedInput(std::int64_t tick);
    bool selectNumberedVoice(int id);
    void inputNumberedPitch(int degree, int octave, int accidental);
    void inputImageNumberedPitch(int degree, int octave, int accidental);
    void applyNumberedMetadata(Score score);
    NumberedComposition currentNumberedComposition() const;
    static void namePianoVoices(NumberedComposition &composition, int firstNewId);
    bool commitNumberedComposition(Score score, NumberedComposition composition, int active, int selection,
                                   const char *key);
    bool importPianoTake(Score score, NumberedComposition composition);
    bool resolveNoteDraft();
    void updateNote();
    void refreshNotationControls();
    void rebuild(bool preservePosition, bool renderNotation = true, std::optional<int> transpose = std::nullopt);
    void editRepeats();
    bool confirmDiscard();
    void undoMaterialEdit();
    void redoMaterialEdit();

    AccompanimentPlan activeAccompanimentPlan() const;
    void seekFromSlider();
    void seekPracticeTick(std::int64_t tick);
    void togglePlayback();
    void updatePlayback();

    QPushButton *button(const char *key, QBoxLayout *layout);
    QCheckBox *checkBox(const char *key);
    void bindText(QObject *object, const char *key, const char *property = "text");
    void setStatus(const char *key, const QStringList &arguments = {});
    void setStatusMessage(const QString &message);

    ScoreView *scoreView() const
    {
        return view_;
    }
    const NumberedScoreLayout &numberedLayout() const
    {
        return numberedLayout_;
    }
    int inputDuration() const
    {
        return inputDuration_;
    }
    int inputOctave() const
    {
        return inputOctave_;
    }
    int playingVerse() const
    {
        return playingVerse_;
    }
    const QString &statusSource() const
    {
        return statusSource_;
    }
    LanguageManager &languages()
    {
        return languageManager_;
    }
    ThemeManager &themes()
    {
        return themes_;
    }

    bool preparePianoAudio();
    bool canRecordPiano() const;
    void setPianoCaptureActive(bool active);
    void stopPlayback();
    void setLocalRecognitionBusy(bool busy);
    void attachClassroom(ClassroomDialog &dialog);

  protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

  private:
    void retranslateUi();
    void refreshPlaybackText();
    void refreshIssues();
    QLabel *label(const char *key);
    void addTranslatedItem(QComboBox *combo, const char *key, const QVariant &value,
                           const QStringList &arguments = {});
    QString chooseFile(bool saving);
    void showMessage(const QString &text, const char *titleKey, bool warning);
    void createUi();
    void createNumberedEditor(QVBoxLayout *layout);
    void refreshNumberedEditor();
    void refreshNumberedImageCanvas();
    int numberedEditorBar(const Score &score, const std::vector<NumberedMeasureSpan> &measures) const;
    bool commitNumberedScore(Score score, const char *key, int selection, bool resolveDraft = true);
    void editNumberedStructure(bool repeat);
    void numberedVoiceAction(VoiceAction action);
    void setNumberedDynamic(int level);
    void numberedAction(NumberedEditAction action);
    void moveNumberedSelection(int key);
    void editSelectedNumberedPitch(int key);
    void insertNumberedNoteAdjacent(bool before);
    void setNumberedParenthesis(bool opening);
    void editNumberedPickup();
    int numberedInputTonic() const;
    void editNumberedLyrics();
    void openPianoPerformance();
    void updateNumberedMetadata();
    void selectStaffNote(int index);
    void beginStaffAnchorEdit(int index);
    void moveStaffAnchor(int index, const SourceRect &anchor);
    void refreshStaffAnchorEditing();
    void refreshStaffAnchorView();
    bool canEditOriginalStaff(bool allowDraft = false) const;
    void addStaffNoteAt(QPointF position, std::optional<int> sameBeatReference = {});
    void deleteStaffNote(int index);
    void applyStaffNoteEdit(Project corrected, int selectedIndex, const char *undoKey);
    void moveStaffNote(int index, const SourceRect &anchor, bool pitchEditing, bool timingEditing);
    bool applyStaffInspectorNote();
    void cancelStaffInspectorNote();
    void refreshStaffNoteInspector();
    void previewStaffInspectorNote(const StaffPerformanceNote &before, const StaffPerformanceNote &note);
    void auditionStaffNote(const StaffPerformanceNote &note);
    void recoverStaffEdits();
    void recoverNumberedDraft();
    void createHeader(QVBoxLayout *layout);
    void createMenus();
    void startCloudRecognition();
    void confirmCloudRecognition(QImage image, QString path, QString label, RecognitionNotation notation,
                                 bool retryImport);
    void exportWaveFile();
    enum class ScoreExportFormat
    {
        Png,
        Pdf
    };
    void exportScoreFile(ScoreExportFormat format);
    void printScore();
    void createScoreOptions(QVBoxLayout *layout);
    QWidget *createInspector();
    void createScorePane(QVBoxLayout *layout);
    void refreshZoomControls();
    void createTransport(QVBoxLayout *layout);
    void createPracticeControls(QVBoxLayout *layout);
    void generatePracticeAccompaniment();
    bool auditionAccompaniment(const AccompanimentArrangement &arrangement);
    bool confirmAccompaniment(const AccompanimentArrangement &arrangement);
    void cancelAccompanimentPreview();
    void updatePracticeMix();
    void refreshPracticeControls();
    void changeAccompanimentPattern();
    void chooseGmSoundFont();
    void createAudioControls(QVBoxLayout *layout);
    void populateAudioImportDialog(const QString &path, QDialog *dialog, PreviewAudioSession *audition);
    void refreshAudioTaskUi();
    void previewAudioResult();
    void applyAudioResult();
    void discardAudioResult();
    void changePlaybackSource();
    std::function<void(QString)> restorePendingOriginalSource_;
    bool originalAudioMode() const;
    bool originalMappingCurrent() const;
    void updateOriginalPlayback();
    std::int64_t practicePositionTick() const;
    void editLyrics();
    void recognize(QImage image, QString path);
    void openPracticeExample(bool imageOnly);
    void createCloudTaskBanner(QVBoxLayout *layout);
    void createLocalStaffTaskBanner(QVBoxLayout *layout);
    void refreshStaffPageControls();
    void refreshStaffSourceView();
    ScoreView *displayedScoreView() const;
    void refreshLocalStaffTaskUi();
    void previewLocalStaffResult();
    void applyLocalStaffResult();
    void discardLocalStaffResult();
    bool cloudWorkspaceAvailable() const;
    void refreshCloudTaskUi();
    void previewCloudResult();
    void applyCloudResult();
    void discardCloudResult();
    void refreshSynthPosition(std::int64_t tick);
    void seekVerse(int verse);
    void updateVersePrograms();
    void save(bool saveAs = false);
    void newProject();
    void createNumberedProject(Score score, bool modified = false);
    void refreshPlaybackWorkspace();
    void restoreProjectPractice();
    void configureCloud();
    void showError(const QString &text);
    MaterialState materialState() const;
    void commitMaterialEdit(const MaterialState &before, const char *key, bool anchorOnly = false);
    void restoreMaterialView(const MaterialState &state, bool anchorOnly);
    bool hasNoteDraft() const;
    void removeNote();
    void insertNote(QPointF position);
    void refreshReviewStatus();
    void nextUncertainNote();
    void batchEditNotes();
    void batchEditStaff(int first, int last, bool wholeVoice, int semitones, int scale);
    void refreshProjectIdentity();
    void refreshSourceControls();
    void rememberProject(const QString &path);
    void refreshRecentProjects();
    LanguageManager &languageManager_;
    ThemeManager &themes_;
    ProjectSession session_;
    PlaybackEngine player_;
    OriginalAudioPlayer originalAudio_;
    RecognitionCoordinator recognition_;
    QPointer<RecognitionPreviewDialog> audioPreview_;
    QPointer<QDialog> audioImportDialog_;
    VisionConfig vision_;
    AppSettings settings_;
    QPointer<RecognitionPreviewDialog> localStaffPreview_;
    QWidget *localStaffBanner_ = nullptr;
    QLabel *localStaffStatus_ = nullptr;
    QPushButton *localStaffPreviewButton_ = nullptr;
    QPushButton *localStaffCancelButton_ = nullptr;
    QPushButton *localStaffDiscardButton_ = nullptr;
    QPointer<RecognitionPreviewDialog> cloudPreview_;
    QPointer<AccompanimentPanel> accompanimentPanel_;
    QPointer<ClassroomDialog> classroom_;
    std::optional<AccompanimentArrangement> auditionArrangement_;
    std::optional<PracticeMix> preAuditionMix_;
    std::optional<int> preAuditionPlaybackSource_;
    PracticeMix auditionMix_;
    QFutureWatcher<RecognitionResult> watcher_;
    QFutureWatcher<bool> audioWatcher_;
    QImage pendingImage_;
    QImage localStaffOriginalImage_;
    QString debugText_;
    int selected_ = -1;
    int selectedStaffNote_ = -1;
    int playingNote_ = -1;
    int playingVerse_ = -1;
    bool busy_ = false;
    bool loadingNote_ = false;
    bool correctionMode_ = false;
    QWidget *inspectorScroll_ = nullptr;
    QPushButton *practiceModeButton_ = nullptr;
    QPushButton *correctionModeButton_ = nullptr;
    QComboBox *notationStyle_ = nullptr;
    QComboBox *numberedImageView_ = nullptr;
    bool numberedImageReflow_ = false;
    QComboBox *staffPageSelector_ = nullptr;
    QWidget *staffPageToolbar_ = nullptr;
    QCheckBox *staffAutoPage_ = nullptr;
    QPushButton *staffPreviousPage_ = nullptr, *staffNextPage_ = nullptr;
    int staffPageIndex_ = 0;
    QDoubleSpinBox *practiceSpeed_ = nullptr;
    QLabel *projectIdentity_ = nullptr, *reviewStatus_ = nullptr;
    QMenu *recentProjects_ = nullptr;
    QAction *undoAction_ = nullptr, *redoAction_ = nullptr;
    bool playIntent_ = false;
    bool audioLoading_ = false;
    bool notePreviewLoading_ = false;
    QString lastAudioError_;
    QString statusSource_;
    QStringList statusArguments_;
    bool statusIsKey_ = true;
    bool playbackActive_ = false;
    int playingProgram_ = 0;
    QString playingLyric_;
    int64_t loopStart_ = 0, loopEnd_ = 0;
    std::uint64_t loopEditRevision_ = 0;
    QDoubleSpinBox *zoomPercent_ = nullptr;
    ScoreView *view_ = nullptr;
    WorkspaceHeader *workspaceHeader_ = nullptr;
    QWidget *scoreContextToolbar_ = nullptr;
    QWidget *staffEditToolbar_ = nullptr;
    NumberedEditorToolbar *editorToolbar_ = nullptr;
    ScorePropertiesPanel *scoreProperties_ = nullptr;
    PianoInputPanel *keyboardHost_ = nullptr;
    QTabWidget *editorInspectorTabs_ = nullptr;
    NumberedScoreLayout numberedLayout_;
    std::int64_t numberedInputTick_ = 0;
    int inputDuration_ = TicksPerQuarter;
    int inputOctave_ = 0;
    int inputAccidental_ = 0;
    int activeNumberedVoice_ = 1;
    int inputDynamic_ = 0;
    bool inputAccent_ = false, inputStaccato_ = false;
    ScoreView *staffSourceView_ = nullptr;
    QTabWidget *staffScoreTabs_ = nullptr;
    QStackedWidget *noteInspectorStack_ = nullptr;
    StaffNoteEditor *staffNoteEditor_ = nullptr;
    int staffInspectorNote_ = -1;
    QLabel *title_ = nullptr, *subtitle_ = nullptr, *time_ = nullptr, *lyric_ = nullptr, *noteTitle_ = nullptr,
           *status_ = nullptr, *verseStatus_ = nullptr;
    QPushButton *play_ = nullptr, *import_ = nullptr, *cloud_ = nullptr;
    QWidget *cloudTaskBanner_ = nullptr;
    QLabel *cloudTaskStatus_ = nullptr;
    QPushButton *cloudTaskPreview_ = nullptr, *cloudTaskCancel_ = nullptr, *cloudTaskDiscard_ = nullptr;
    QSlider *position_ = nullptr, *volume_ = nullptr;
    QDoubleSpinBox *tempo_ = nullptr, *duration_ = nullptr;
    QSpinBox *octave_ = nullptr, *accidental_ = nullptr, *transpose_ = nullptr, *meterTop_ = nullptr,
             *velocity_ = nullptr;
    QComboBox *key_ = nullptr, *meterBottom_ = nullptr, *degree_ = nullptr, *noteKey_ = nullptr,
              *verseView_ = nullptr, *programA_ = nullptr, *programB_ = nullptr, *audioSource_ = nullptr,
              *languageSelector_ = nullptr;
    QLineEdit *lyricEdit_ = nullptr, *lyricBEdit_ = nullptr;
    QCheckBox *metronome_ = nullptr, *tie_ = nullptr, *loop_ = nullptr, *sharedLyric_ = nullptr,
              *accentBeats_ = nullptr;
    QPlainTextEdit *issues_ = nullptr;
    QCheckBox *melodyEnabled_ = nullptr, *accompanimentEnabled_ = nullptr;
    QSlider *accompanimentVolume_ = nullptr;
    QComboBox *accompanimentPattern_ = nullptr;
    QLabel *accompanimentState_ = nullptr;
    QComboBox *playbackSource_ = nullptr;
    QLabel *audioTaskStatus_ = nullptr;
    int previousOriginalSource_ = 0;
    QPushButton *audioPreviewButton_ = nullptr, *audioCancelButton_ = nullptr, *audioDiscardButton_ = nullptr;
};
} // namespace singlilt
