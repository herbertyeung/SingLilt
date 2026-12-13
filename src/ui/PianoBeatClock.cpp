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
                         [this, beats, period, metronome, pulse, beatInBar = 0, deadline = period]() mutable
                         {
                             // A delayed repaint must not turn a weak beat into a second downbeat.
                             beatInBar = (beatInBar + 1) % beats;
                             if (remaining_)
                                 --remaining_;
                             if (remaining_ || metronome)
                             {
                                 // Keep absolute deadlines for ordinary jitter. After a long stall,
                                 // resume at tempo without a burst of overdue clicks.
                                 const auto now = elapsed_.elapsed();
                                 deadline += period;
                                 if (deadline - now < period / 2)
                                     deadline = now + period;
                                 timer_.start(std::max(1, int(std::lround(deadline - now))));
                             }
                             pulse(remaining_, beatInBar == 0);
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
