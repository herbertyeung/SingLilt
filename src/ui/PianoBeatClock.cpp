// Count-in and beat cues for live piano input.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT
#include "PianoBeatClock.h"
#include "domain/Score.h"
#include <algorithm>
#include <cmath>

namespace singlilt
{
void PianoBeatClock::start(const Score &score, bool countIn, bool metronome, std::function<void(int, bool)> pulse)
{
    stop();
    const int beat = ticksPerMetronomeBeat(score);
    if (beat <= 0 || !std::isfinite(score.bpm) || score.bpm < MinimumScoreBpm || score.bpm > MaximumScoreBpm)
        return;
    const int beats = ticksPerBar(score) / beat;
    const double period = 60000.0 * beat / (TicksPerQuarter * score.bpm);
    remaining_ = countIn ? beats : 0;
    elapsed_.start();
    if (remaining_ || metronome)
    {
        timer_.setTimerType(Qt::PreciseTimer);
        timer_.setSingleShot(true);
        QObject::connect(&timer_, &QTimer::timeout, &timer_,
                         [this, beats, period, metronome, pulse, origin = 0.0]() mutable
                         {
                             const auto now = elapsed_.elapsed();
                             auto index = std::max<qint64>(1, std::llround((now - origin) / period));
                             if (remaining_)
                             {
                                 // A delayed count-in must still play every cue before capture starts.
                                 --remaining_;
                                 index = beats - remaining_;
                                 if (now - origin > (index + 0.5) * period)
                                     origin = now - index * period;
                             }
                             // Keep the metronome on the same timebase after capture starts.
                             if (remaining_ || metronome)
                                 timer_.start(std::max(1, int(std::lround(origin + (index + 1) * period - now))));
                             pulse(remaining_, index % beats == 0);
                         });
        timer_.start(std::max(1, int(std::lround(period))));
    }
    pulse(remaining_, true);
}

void PianoBeatClock::stop()
{
    timer_.stop();
    timer_.disconnect();
    remaining_ = 0;
}

bool PianoBeatClock::countingIn() const
{
    return remaining_ > 0;
}
} // namespace singlilt
