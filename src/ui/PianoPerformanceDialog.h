// Piano performance and recording without mutating the open score.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT
#pragma once

#include "PianoBeatClock.h"
#include "audio/PianoSession.h"
#include "domain/NumberedComposition.h"
#include <QDialog>
#include <functional>
#include <map>
#include <optional>

class QApplication;
class QCheckBox;
class QComboBox;
class QCommandLineParser;
class QDoubleSpinBox;
class QLabel;
class QKeyEvent;
class QPushButton;
class QSpinBox;

namespace singlilt
{
class MainWindow;
class PianoPerformanceKeyboard;
class PianoTakeView;

class PianoPerformanceDialog final : public QDialog
{
  public:
    explicit PianoPerformanceDialog(const Score &defaults, QWidget *parent = nullptr);
    ~PianoPerformanceDialog() override;
    static std::optional<int> typingKeyMidi(const QKeyEvent &event);
    static int typingKeySource(const QKeyEvent &event);
    static PianoHand sourceHand(int source);

    // A rejected import leaves the recorded take in the dialog.
    std::function<bool(Score, NumberedComposition)> importRequested;

    void reject() override;

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    friend void runNumberedEditorCheck(MainWindow &window, const QCommandLineParser &args, QApplication &app);
    Score score() const;
    void focusPiano();
    void showKeyboardGuide();
    void pressNote(int source, int midi);
    void releaseNote(int source);
    bool releaseAll();
    void clearKeyHighlights();
    void disableAudio();
    void finishRecording(std::optional<std::vector<PianoRecordedNote>> captured);
    void toggleRecording();
    void onBeat(int remaining, bool accent);
    void refreshPreview();
    void refreshControls();
    void generateScore();

    struct HeldNote
    {
        int midi;
        std::uint64_t id;
    };

    PianoSession session_;
    PianoBeatClock beatClock_;
    std::map<int, HeldNote> heldNotes_;
    std::vector<PianoRecordedNote> take_;
    PianoPerformanceKeyboard *keyboard_ = nullptr;
    PianoTakeView *preview_ = nullptr;
    QCheckBox *countIn_ = nullptr;
    QCheckBox *metronome_ = nullptr;
    QDoubleSpinBox *tempo_ = nullptr;
    QComboBox *tonic_ = nullptr;
    QSpinBox *beats_ = nullptr;
    QComboBox *beatUnit_ = nullptr;
    QComboBox *grid_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *record_ = nullptr;
    QPushButton *generate_ = nullptr;
    bool available_ = false;
    bool recording_ = false;
    bool pedalDown_ = false;
};
} // namespace singlilt
