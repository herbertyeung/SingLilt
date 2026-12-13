// Main editor piano input and the current recording transaction.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT
#pragma once

#include "PianoBeatClock.h"
#include "audio/PianoSession.h"
#include <QWidget>
#include <map>

class QApplication;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QCommandLineParser;
class QLabel;
class QPushButton;

namespace singlilt
{
class MainWindow;
class PianoKeyboard;
class PianoTakeView;

class PianoInputPanel final : public QWidget
{
  public:
    PianoInputPanel(MainWindow &window, QWidget *workspace);
    void retranslate();
    void refreshScore();
    void useStepMode();
    void resetForProject();
    void releaseAudio();
    void shutdown();
    bool capturing() const;
    bool performing() const;
    bool finishForClose();

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    friend void runNumberedReviewCheck(MainWindow &, const QCommandLineParser &, QApplication &);
    enum Mode
    {
        Step,
        Free,
        Live
    };
    enum class State
    {
        Idle,
        Counting,
        Recording,
        Pending
    };
    struct HeldKey
    {
        int midi;
        std::uint64_t id;
    };

    void switchMode(Mode mode);
    void updateControls();
    bool prepareAudio();
    void playKey(int source, int midi, bool down);
    void releaseKeys();
    void audioFailed();
    void startRecording();
    void onBeat(int remaining, bool accent);
    void refreshPreview();
    void saveRecordingDraft();
    void stopRecording(bool review = false);
    bool insertRecording();
    void discardRecording();
    void showEditor();

    MainWindow &window_;
    QWidget *workspace_;
    QButtonGroup *modes_;
    QLabel *hint_;
    QDoubleSpinBox *tempo_;
    QComboBox *grid_;
    QCheckBox *countIn_;
    QCheckBox *metronome_;
    QPushButton *record_;
    QPushButton *requantize_;
    QPushButton *discard_;
    PianoKeyboard *keyboard_;
    PianoTakeView *preview_;
    PianoSession session_;
    PianoBeatClock beats_;
    QTimer monitor_;
    QTimer draftTimer_;
    Mode mode_ = Step;
    State state_ = State::Idle;
    bool ready_ = false;
    bool pedal_ = false;
    bool silentForCheck_ = false;
    std::map<int, HeldKey> held_;
    NumberedComposition before_;
    std::int64_t recordingTick_ = 0;
    std::int64_t startTick_ = 0;
    int voice_ = 1;
    std::vector<PianoRecordedNote> take_;
    int appliedGrid_ = 0;
    bool inserting_ = false;
    bool hasLiveDraft_ = false;
};
} // namespace singlilt
