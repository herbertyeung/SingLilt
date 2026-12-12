// Convert a piano performance into editable numbered notation.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once

#include "domain/NumberedComposition.h"
#include <cstdint>
#include <span>
#include <vector>

namespace singlilt
{
struct PianoRecordedNote
{
    int midi;
    std::uint64_t startFrame, endFrame; // PianoNative's 48 kHz capture clock.
    bool held = false;
    PianoHand hand = PianoHand::Unspecified;
};

struct PianoHeldNote
{
    int voiceId;
    std::int64_t startTick, endTick; // Relative to the first onset of this take.
    int midi;
};

Note spellPianoPitch(int midi, int tonic);
int pianoWrittenDuration(int ticks);
NumberedComposition transcribePianoTake(std::span<const PianoRecordedNote> notes, const Score &metadata,
                                        int gridTicks, std::vector<PianoHeldNote> *held = nullptr);
bool canInsertPianoTake(const Score &metadata, const NumberedComposition &original);
NumberedComposition insertPianoTake(const Score &metadata, const NumberedComposition &original, int activeVoiceId,
                                    std::int64_t tick, const NumberedComposition &take);
} // namespace singlilt
