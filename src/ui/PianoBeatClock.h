// Count-in and beat cues for live piano input.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT
#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <functional>

namespace singlilt
{
struct Score;

class PianoBeatClock final
{
  public:
    // A zero count starts capture, even when the audible metronome is off.
    void start(const Score &score, bool countIn, bool metronome, std::function<void(int, bool)> pulse);
    void stop();
    bool countingIn() const;

  private:
    QTimer timer_;
    QElapsedTimer elapsed_;
    int remaining_ = 0;
};
} // namespace singlilt
