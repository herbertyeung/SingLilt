// Live piano playback and take capture.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once

#include "application/PianoTranscription.h"
#include <QString>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace singlilt
{
// Control calls and destruction belong to the GUI thread.
class PianoSession final
{
  public:
    PianoSession();
    ~PianoSession();
    PianoSession(const PianoSession &) = delete;
    PianoSession &operator=(const PianoSession &) = delete;

    bool open();
    bool openSilentForCheck();
    // Use explicit timestamps for silent input fixtures that assert exact grid positions.
    bool setSilentFrameForCheck(std::uint64_t frame);
    void close();
    bool audioInterrupted() const;
    QString errorString() const;
    std::optional<std::uint64_t> noteOn(int midi, PianoHand hand = PianoHand::Right);
    bool noteOff(std::uint64_t id);
    bool setPedal(bool down);
    bool allOff();
    bool click(bool accent);
    bool beginTake();
    // Preview times use the GUI input clock. The native take uses the SDK's final sample timestamps.
    std::vector<PianoRecordedNote> liveNotes() const;
    // If the native recording is incomplete, return the input events and flag audioInterrupted().
    std::optional<std::vector<PianoRecordedNote>> endTake();
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    // The editor diagnostic uses the SDK's event-only clock without opening an audio device.
    bool attachNativeRecorderForCheck(bool startRecording);
    bool prepareInterruptedTakeForCheck(bool twoHandUnison = false);
#endif

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace singlilt
