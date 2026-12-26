// Regression tests for score, timeline, and accompaniment behavior.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "NumberedPerformanceTests.h"
#include "SingingTests.h"
#include "application/NumberedCompositionEditing.h"
#include "application/PianoTranscription.h"
#include "audio/OutputLevel.h"
#include "domain/Accompaniment.h"
#include "domain/AccompanimentTimeline.h"
#include "domain/NumberedComposition.h"
#include "domain/NumberedEditing.h"
#include "domain/Score.h"
#include "domain/SingingAssessment.h"
#include "domain/Timeline.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{

void check(bool result, const std::string &message)
{
    if (!result)
        throw std::runtime_error(message);
}

void near(double actual, double expected, const std::string &message)
{
    check(std::abs(actual - expected) < 0.000001, message);
}

void pianoTakeMelody()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    score.tonic = 2;
    const PianoRecordedNote notes[]{{63, 96000, 108000}, {61, 60000, 84000}};
    const auto composition = transcribePianoTake(notes, score, 120);
    check(composition.voices.size() == 1, "Separated piano notes form one voice");
    const auto &voice = composition.voices.front().notes;
    check(voice.size() == 3 && voice[0].durationTicks == 480 && voice[1].degree == 0 &&
              voice[1].durationTicks == 240 && voice[2].durationTicks == 240,
          "Trim leading silence, quantize holds, and retain the internal pause");
    check(voice[0].degree == 7 && voice[0].octave == -1 && voice[0].accidental == 0 && voice[2].degree == 1 &&
              voice[2].accidental == 1,
          "Spell the recorded pitches relative to the project key");
    const auto plan = compositionPlaybackPlan(score, composition);
    check(plan.events.size() == 2 && plan.events[0].startTick == 0 && plan.events[0].midiPitch == 61 &&
              plan.events[1].startTick == 720 && plan.events[1].midiPitch == 63,
          "The resulting numbered notes play at the captured pitches and onsets");
}

void pianoTakeChords()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    const PianoRecordedNote notes[]{{60, 400, 24400}, {67, 0, 12000}, {72, 6000, 18000}};
    const auto composition = transcribePianoTake(notes, score, 120);
    const PianoRecordedNote reversed[]{{72, 6000, 18000}, {67, 0, 12000}, {60, 400, 24400}};
    check(composition == transcribePianoTake(reversed, score, 120), "Chord transcription ignores release order");
    const PianoRecordedNote lowFirst[]{{60, 0, 24000}, {67, 400, 12400}};
    const auto simultaneous = transcribePianoTake(lowFirst, score, 120);
    check(simultaneous.voices.size() == 2 && simultaneous.voices[0].notes.front().degree == 5 &&
              simultaneous.voices[1].notes.front().degree == 1,
          "Unassigned chord tones on the same grid line are ordered by pitch despite key jitter");
    check(composition.voices.size() == 3, "Overlapping held pitches keep independent voices");
    const auto plan = compositionPlaybackPlan(score, composition);
    check(plan.events.size() == 3 && plan.events[0].startTick == 0 && plan.events[0].durationTicks == 240 &&
              plan.events[0].midiPitch == 67 && plan.events[1].startTick == 0 &&
              plan.events[1].durationTicks == 480 && plan.events[1].midiPitch == 60 &&
              plan.events[2].startTick == 120 && plan.events[2].midiPitch == 72,
          "Quantized simultaneous onsets and overlapping notes keep every pitch and hold");
}

void pianoTakePitchRange()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    std::vector<PianoRecordedNote> keyboard;
    for (int midi = 21; midi <= 108; ++midi)
    {
        const auto onset = std::uint64_t(midi - 21) * 6000;
        keyboard.push_back({midi, onset, onset + 6000});
    }
    for (int tonic = 0; tonic < 12; ++tonic)
    {
        score.tonic = tonic;
        const auto composition = transcribePianoTake(keyboard, score, 120);
        check(composition.voices.size() == 1, "A chromatic run remains one voice");
        const auto &written = composition.voices.front().notes;
        check(written.size() == keyboard.size(), "All 88 piano keys generate one note each");
        for (std::size_t i = 0; i < written.size(); ++i)
            check(written[i].octave >= -4 && written[i].octave <= 4 &&
                      midiPitch(written[i], tonic) == keyboard[i].midi,
                  "Every piano key has a pitch-preserving spelling accepted by .jpp");
    }
}

void pianoTakeRhythm()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    const PianoRecordedNote notes[]{{60, 0, 30000}, {62, 90000, 108000}};
    const auto composition = transcribePianoTake(notes, score, 120);
    check(composition.voices.size() == 1, "A tied hold remains one voice");
    const auto &voice = composition.voices.front().notes;
    check(voice.size() == 6 && voice[0].durationTicks == 480 && voice[0].tieToNext &&
              voice[1].durationTicks == 120 && voice[2].degree == 0 && voice[2].durationTicks == 960 &&
              voice[3].degree == 0 && voice[3].durationTicks == 240 && voice[4].durationTicks == 120 &&
              voice[4].tieToNext && voice[5].durationTicks == 240,
          "Nonstandard holds and the barline get readable tied values and rests");
    const auto plan = compositionPlaybackPlan(score, composition);
    check(plan.events.size() == 2 && plan.events[0].durationTicks == 600 && plan.events[1].startTick == 1800 &&
              plan.events[1].durationTicks == 360,
          "Rhythm splits do not retrigger notes during playback");
}

void pianoTakeRoundingAndLimits()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    const PianoRecordedNote melody[]{{60, 0, 1}, {64, 3600, 13200}, {65, 13200, 19200}};
    const auto composition = transcribePianoTake(melody, score, 120);
    check(composition.voices.size() == 1, "Quantization does not invent an overlap between separated grid onsets");
    const auto plan = compositionPlaybackPlan(score, composition);
    check(plan.events.size() == 3 && plan.events[0].durationTicks == 120 && plan.events[1].durationTicks == 120 &&
              plan.events[2].startTick == 240,
          "A fast tap keeps one subdivision without hiding a later note");

    const auto rejected = [&](std::span<const PianoRecordedNote> take, int grid)
    {
        try
        {
            transcribePianoTake(take, score, grid);
            return false;
        }
        catch (const std::invalid_argument &)
        {
            return true;
        }
        catch (const std::length_error &)
        {
            return true;
        }
    };
    const PianoRecordedNote invalidPitch[]{{128, 0, 1}};
    const PianoRecordedNote unstorablePitch[]{{0, 0, 1}};
    const PianoRecordedNote invalidTime[]{{60, 1, 0}};
    const PianoRecordedNote tooLong[]{{60, 0, std::numeric_limits<std::uint64_t>::max()}};
    check(rejected({}, 120) && rejected(invalidPitch, 120) && rejected(unstorablePitch, 120) &&
              rejected(invalidTime, 120) && rejected(melody, 7),
          "Reject invalid recording inputs");
    check(rejected(tooLong, 120), "Reject recordings that exceed the score's bounds without overflow");
    score.pickupTicks = 480;
    const std::uint64_t lastFrame = (std::uint64_t(MaximumEditorBars - 1) * ticksPerBar(score) + 480) * 50;
    PianoRecordedNote boundary[]{{60, 0, lastFrame}};
    check(!rejected(boundary, 120), "A take can end exactly at the pickup-adjusted bar limit");
    boundary[0].endFrame += 6000;
    check(rejected(boundary, 120), "One extra subdivision after the pickup-adjusted limit is rejected");
    check(!appendNumberedNote(score, numberedTickLimit(score), Note{}),
          "Manual note entry respects the same pickup-adjusted bar limit");
    score.pickupTicks = 0;
    std::vector<PianoRecordedNote> chord;
    for (int pitch = 60; pitch <= 68; ++pitch)
        chord.push_back({pitch, 0, 12000});
    check(rejected(chord, 120), "Reject takes requiring more voices instead of truncating polyphony");
}

void numberedEditing()
{
    using namespace singlilt;
    Score score;
    score.editorMinimumBars = 4;
    check(numberedBarCount(score) == 4 && numberedDuration(score) == 0, "Empty bars are not notes");
    Note note;
    note.degree = 3;
    Score wrapped;
    wrapped.notes = {note, note};
    for (auto &n : wrapped.notes)
    {
        n.hasImageAnchor = true;
        n.source.width = 12;
    }
    wrapped.notes.back().measure = wrapped.notes.front().measure + 1;
    wrapped.notes.back().line = wrapped.notes.front().line + 1;
    check(inferredNumberedPickupTicks(wrapped) == 480, "Pickup survives a line break at the first barline");
    check(appendNumberedNote(score, 2400, note), "Enter a note after an empty measure");
    check(numberedDuration(score) == 2880 && score.notes.size() == 3 && score.notes.front().degree == 0,
          "Skipped input becomes explicit rests");
    check(!appendNumberedNote(score, 0, note), "Append must not overwrite earlier time");
    check(insertNumberedBar(score, 0) && numberedDuration(score) == 4800 && numberedBarCount(score) == 5,
          "Insert measure shifts later notes");
    check(removeNumberedBar(score, 0) && numberedDuration(score) == 2880 && numberedBarCount(score) == 4,
          "Delete measure restores timing");
    score.notes = {note};
    score.notes[0].durationTicks = 4800;
    score.notes[0].lyric = "held";
    score.notes[0].dynamicLevel = 4;
    score.notes[0].accent = true;
    score.notes[0].staccato = true;
    check(insertNumberedBar(score, 1), "Insertion splits crossing note");
    check(score.notes.size() == 3 && score.notes[0].durationTicks == 1920 && score.notes[1].degree == 0 &&
              score.notes[2].durationTicks == 2880 && score.notes[2].lyric.empty(),
          "Split keeps pitch and one lyric");
    check(score.notes.front().accent && score.notes.front().staccato && score.notes.front().dynamicLevel == 4 &&
              !score.notes.back().accent && !score.notes.back().staccato && score.notes.back().dynamicLevel == 0,
          "An inserted measure does not duplicate the original attack's markings");
    check(removeNumberedBar(score, 1) && numberedDuration(score) == 4800, "Remove inserted silence");
    score.repeats = {{0, 2, 2}};
    check(!insertNumberedBar(score, 0) && !removeNumberedBar(score, 0),
          "Repeat indices cannot be silently damaged");
    score.repeats.clear();
    score.notes[0].keyOverride = 2;
    check(!removeNumberedBar(score, 0), "Do not discard a timed key override with its measure");
    score.notes[0].keyOverride = -1;
    score.editorMinimumBars = MaximumEditorBars;
    check(!insertNumberedBar(score, 0), "Bound blank layout size");
    check(!appendNumberedNote(score, std::int64_t(MaximumEditorBars) * ticksPerBar(score), note),
          "Bound note entry");
    score = Score{};
    score.notes = {note};
    check(removeNumberedBar(score, 0) && score.notes.empty() && numberedBarCount(score) == 1,
          "Deleting the last measure retains an editable empty bar");
    note.durationTicks = 1;
    score.notes.assign(MaximumScoreNotes, note);
    const int lastBar = numberedBarCount(score);
    check(insertNumberedBar(score, lastBar) && score.notes.size() == MaximumScoreNotes,
          "A trailing empty measure does not need note capacity");
    score.notes.pop_back();
    check(insertNumberedBar(score, 0) && score.notes.size() == MaximumScoreNotes,
          "Boundary-aligned insertion uses just one note slot");
}

singlilt::Note note(int degree, int ticks = singlilt::TicksPerQuarter)
{
    singlilt::Note result;
    result.degree = degree;
    result.durationTicks = ticks;
    return result;
}

void pianoHeldNotes()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    PianoRecordedNote playing[]{{72, 48000, 72000, true}, {60, 60000, 72000, true}, {64, 72000, 72000, true}};
    std::vector<PianoHeldNote> held;
    const auto take = transcribePianoTake(playing, score, 120, &held);
    check(take.voices.size() == 3 && held.size() == 3, "An unreleased key remains active at the capture boundary");
    check(held[0].voiceId == take.voices[0].id && held[0].midi == 72 && held[0].startTick == 0 &&
              held[0].endTick == 480 && held[1].voiceId == take.voices[1].id && held[1].midi == 60 &&
              held[1].startTick == 240 && held[1].endTick == 480 && held[2].startTick == 480 &&
              held[2].endTick == 600,
          "Live key highlights use the take's quantized clock and minimum duration");
    for (auto &key : playing)
        key.held = false;
    const auto finished = transcribePianoTake(playing, score, 120, &held);
    check(held.empty() && finished == transcribePianoTake(playing, score, 120),
          "Released keys leave no highlights and preserve completed transcription");
}

void pianoHandRouting()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    const PianoRecordedNote left{72, 0, 12000, false, PianoHand::Left};
    const PianoRecordedNote right{48, 12000, 24000, false, PianoHand::Right};
    const auto onlyLeft = transcribePianoTake({&left, 1}, score, 120);
    check(onlyLeft.voices.size() == 2 && onlyLeft.voices[0].hand == PianoHand::Right &&
              onlyLeft.voices[0].notes.empty() && onlyLeft.voices[1].hand == PianoHand::Left &&
              onlyLeft.voices[1].notes.front().octave == 1,
          "Left-hand solo leaves the melody row available even when the pitch is high");
    const PianoRecordedNote alternating[]{
        left, right, {60, 24000, 36000, false, PianoHand::Left}, {60, 24000, 36500, true, PianoHand::Right}};
    std::vector<PianoHeldNote> held;
    const auto both = transcribePianoTake(alternating, score, 120, &held);
    check(both.voices.size() == 2 && both.voices[0].notes[0].degree == 0 &&
              both.voices[0].notes[0].durationTicks == 240 && both.voices[0].notes[1].octave == -1 &&
              both.voices[1].notes[1].degree == 0 && held.size() == 1 && held.front().voiceId == 1,
          "Alternating hands share one clock and equal pitches stay on their own hands");
    const auto plan = compositionPlaybackPlan(score, both);
    check(plan.events.size() == 4 && plan.events[0].midiPitch == 72 && plan.events[1].midiPitch == 48 &&
              plan.events[2].startTick == 480 && plan.events[3].startTick == 480,
          "Hand routing preserves the sounding sequence");
    const PianoRecordedNote legato[]{{60, 0, 12500, false, PianoHand::Right}, right};
    const auto melody = transcribePianoTake(legato, score, 120);
    check(melody.voices.size() == 1 && melody.voices[0].notes.size() == 2,
          "A short overlap at a grid boundary does not push melody notes into another voice");
    const PianoRecordedNote chord[]{
        left, {60, 0, 24000, false, PianoHand::Right}, {64, 0, 12000, false, PianoHand::Right}};
    const auto harmony = transcribePianoTake(chord, score, 120);
    check(harmony.voices.size() == 3 && harmony.voices[0].hand == PianoHand::Right &&
              harmony.voices[1].hand == PianoHand::Left && harmony.voices[2].hand == PianoHand::Right &&
              compositionPlaybackPlan(score, harmony).events.size() == 3,
          "Extra notes of a chord never borrow the opposite hand");
}

void pianoHandInsertion()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    const NumberedComposition original{{{7, "Lead", {note(2)}}, {4, "Bass", {note(5)}}}, 9};
    const PianoRecordedNote input[]{{72, 0, 12000, false, PianoHand::Left},
                                    {48, 0, 12000, false, PianoHand::Right}};
    const auto take = transcribePianoTake(input, score, 120);
    const auto once = insertPianoTake(score, original, 4, 0, take);
    const auto twice = insertPianoTake(score, once, 4, 240, take);
    check(twice.voices.size() == 2 && twice.voices[0].id == 7 && twice.voices[1].id == 4 &&
              twice.voices[0].notes[0].octave == -1 && twice.voices[1].notes[0].octave == 1 &&
              twice.voices[0].notes[1].octave == -1 && twice.voices[1].notes[1].octave == 1 &&
              twice.voices[0].notes.back().degree == 2 && twice.voices[1].notes.back().degree == 5,
          "Repeated takes reuse both hands even when the lower voice is active");
    const auto solo = transcribePianoTake({input, 1}, score, 120);
    const auto inserted = insertPianoTake(score, original, 7, 0, solo);
    check(inserted.voices.size() == 2 && inserted.voices[0].notes.front().degree == 0 &&
              inserted.voices[1].notes.front().octave == 1,
          "Inserting a left-hand solo reserves the corresponding time in the melody");
    const PianoRecordedNote chord[]{{60, 0, 12000, false, PianoHand::Right},
                                    {67, 480, 12000, false, PianoHand::Right}};
    const auto right = transcribePianoTake(chord, score, 120);
    check(right.voices.size() == 2 && right.voices[0].notes[0].degree == 5 &&
              right.voices[1].notes[0].degree == 1 && right.voices[1].hand == PianoHand::Right,
          "Slightly staggered chord tones stack in pitch order within the right hand");
    auto moved = transcribePianoTake({input + 1, 1}, score, 120);
    const int newId = addNumberedVoice(moved, "New");
    moveNumberedVoice(moved, newId, -1);
    const auto restored = insertPianoTake(score, moved, newId, 0, take);
    check(restored.voices.size() == 2 && restored.voices[0].id == 1 &&
              restored.voices[0].notes.back().octave == -1 && restored.voices[1].id == newId,
          "Hand identity survives promotion of a right-hand solo and manual voice reordering");
    const NumberedComposition empty{{{1, "Lead", {}}}, 2};
    const auto upper = insertPianoTake(score, empty, 1, 0, right);
    const auto split = insertPianoTake(score, upper, 1, 240, take);
    const auto repeated = insertPianoTake(score, split, 1, 480, right);
    check(repeated.voices.size() == 3 && repeated.voices[1].hand == PianoHand::Left &&
              repeated.voices[2].id == upper.voices[1].id && repeated.voices[2].hand == PianoHand::Right &&
              compositionPlaybackPlan(score, repeated).events.size() == 6,
          "A new left hand moves the right-hand chord part intact and later chords reuse it");
}

void pianoInsertVoices()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    auto sustained = note(4, 960);
    sustained.lyric = "held";
    sustained.dynamicLevel = 4;
    sustained.accent = sustained.tieToNext = true;
    sustained.openingParenthesis = sustained.closingParenthesis = true;
    auto first = note(1);
    first.tieToNext = true;
    const NumberedComposition original{{{4, "Bass", {sustained, note(4)}}, {7, "Lead", {first, note(1)}}}, 9};
    const PianoRecordedNote chord[]{{67, 0, 12000}, {60, 0, 24000}};
    const auto take = transcribePianoTake(chord, score, 120);
    const auto inserted = insertPianoTake(score, original, 7, 480, take);
    check(inserted.voices.size() == 3 && inserted.nextId == 10 && inserted.voices[2].id == 9 &&
              inserted.voices[1].name == "Lead" && original.voices.size() == 2 &&
              original.voices[1].notes[0] == first,
          "Insert targets the selected voice and allocates a fresh ID without modifying the original");
    const auto &lead = numberedVoice(inserted, 7).notes;
    check(lead.size() == 4 && !lead[0].tieToNext && lead[1].degree == 5 && lead[1].durationTicks == 240 &&
              lead[2].degree == 0 && lead[2].durationTicks == 240 && lead[3] == original.voices[1].notes.back(),
          "The shorter take lane pads to the longest release before the original suffix");
    const auto &bass = numberedVoice(inserted, 4).notes;
    check(bass.size() == 4 && bass[0].durationTicks == 480 && !bass[0].tieToNext && bass[0].lyric == "held" &&
              bass[0].openingParenthesis && !bass[0].closingParenthesis && bass[1].degree == 0 &&
              bass[1].durationTicks == 480 && bass[2].durationTicks == 480 && bass[2].tieToNext &&
              bass[2].lyric.empty() && !bass[2].accent && !bass[2].openingParenthesis &&
              bass[2].closingParenthesis,
          "An interrupted note resumes after the gap without duplicating lyrics or attack markings");
    const auto plan = compositionPlaybackPlan(score, inserted);
    check(plan.events.size() == 6 && plan.events[2].startTick == 480 && plan.events[2].midiPitch == 67 &&
              plan.events[3].startTick == 480 && plan.events[3].midiPitch == 60 &&
              plan.events[4].startTick == 960 && plan.events[4].durationTicks == 960 &&
              plan.events[5].startTick == 960 && plan.events[5].midiPitch == 60,
          "The added voice attacks with the active lane and both original parts resume at the same tick");
}

void pianoInsertTiming()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    const NumberedComposition blank{{{1, "Piano", {}}}, 2};
    const PianoRecordedNote held[]{{60, 0, 30000}};
    const auto take = transcribePianoTake(held, score, 120);
    for (int pickup : {0, 480})
    {
        score.pickupTicks = pickup;
        const int cursor = (pickup ? pickup : 1920) - 120;
        check(canInsertPianoTake(score, blank), "Uniform scores allow recording with or without a pickup");
        const auto inserted = insertPianoTake(score, blank, 1, cursor, take);
        const auto &notes = inserted.voices.front().notes;
        const auto onset = std::find_if(notes.begin(), notes.end(), [](const Note &n) { return n.degree != 0; });
        check(onset != notes.end() && onset->durationTicks == 120 && onset->tieToNext && !notes.back().tieToNext,
              "Inserted holds split at the destination barline");
        const auto plan = compositionPlaybackPlan(score, inserted);
        check(plan.events.size() == 1 && plan.events.front().startTick == cursor &&
                  plan.events.front().durationTicks == 600 && plan.durationTicks == cursor + 600,
              "Leading silence and existing ties preserve one attack at the chosen cursor");
    }
}

void pianoInsertLimits()
{
    using namespace singlilt;
    Score score;
    NumberedComposition original{{{1, "Existing", {note(1)}}}, 2};
    const NumberedComposition take{{{1, "Piano", {note(2)}}}, 2};
    const auto rejected = [&](std::int64_t tick, const NumberedComposition &clip, const char *reason)
    {
        try
        {
            insertPianoTake(score, original, 1, tick, clip);
            return false;
        }
        catch (const std::logic_error &error)
        {
            return std::string(error.what()) == reason;
        }
    };
    check(rejected(-1, take, "ui.editor.piano_invalid_take") && rejected(0, {}, "ui.editor.piano_invalid_take") &&
              rejected(std::numeric_limits<std::int64_t>::max(), take, "ui.editor.piano_take_too_long"),
          "Invalid clips and cursor overflow are rejected before insertion");
    original.structure.measures.push_back({1});
    check(!canInsertPianoTake(score, original) && rejected(0, take, "ui.editor.structure_unavailable"),
          "Structured scores are refused before recording");
    original.structure = {};
    score.repeats = {{0, 1, 2}};
    check(!canInsertPianoTake(score, original), "Note-index repeats cannot silently move during recording");
    score.repeats.clear();
    original.voices.front().notes.assign(MaximumEditorBars, note(1, 1920));
    check(rejected(0, take, "ui.editor.piano_take_too_long"), "The shifted suffix must fit the editor");
    original.voices.front().notes.assign(MaximumScoreNotes, note(1, 1));
    check(rejected(0, take, "ui.editor.piano_take_too_long"), "Original and inserted notes share one note limit");
    original.voices.front().notes.clear();
    while (original.voices.size() < MaximumNumberedVoices)
        addNumberedVoice(original, "Track");
    auto chord = take;
    addNumberedVoice(chord, "Bass");
    chord.voices.back().notes.push_back(note(1));
    check(rejected(0, chord, "ui.editor.piano_too_many_voices"),
          "A take cannot silently discard notes when the existing score is out of voices");
}

void numberedMeasureRests()
{
    using namespace singlilt;
    Score score;
    score.editorMinimumBars = 4;
    auto held = note(1, 4800);
    held.lyric = "held";
    held.accent = true;
    held.dynamicLevel = 3;
    held.tieToNext = true;
    score.notes = {held, note(1)};
    check(replaceNumberedBarWithRest(score, 1), "Replace inside a sustained note");
    check(score.notes.size() == 4 && score.notes[0].durationTicks == 1920 && score.notes[1].degree == 0 &&
              score.notes[1].durationTicks == 1920 && score.notes[2].durationTicks == 960 &&
              score.notes[3].durationTicks == 480,
          "Rest replacement keeps absolute suffix time");
    check(!score.notes[0].tieToNext && score.notes[2].tieToNext && score.notes[0].lyric == "held" &&
              score.notes[2].lyric.empty() && !score.notes[2].accent && score.notes[2].dynamicLevel == 0,
          "Split attacks and tie boundaries have explicit semantics");
    NumberedComposition composition{{{1, "Voice", score.notes}}, 2};
    const auto sounding = compositionPlaybackPlan(score, composition);
    check(sounding.events.size() == 2 && sounding.events[0].durationTicks == 1920 &&
              sounding.events[1].startTick == 3840 && sounding.events[1].durationTicks == 1440,
          "No sounding event bridges the replaced interval");
    score.notes = {note(1, 1920), note(1, 1920), note(3)};
    score.notes[0].tieToNext = true;
    score.notes[1].dynamicLevel = 2;
    const auto outside = score.notes.back();
    check(replaceNumberedBarWithRest(score, 1) && !score.notes[0].tieToNext && score.notes[1].dynamicLevel == 2 &&
              score.notes.back() == outside,
          "Boundary rests retain future inherited dynamics and outside notes");
    composition.voices[0].notes = score.notes;
    const auto after = compositionPlaybackPlan(score, composition);
    check(after.events.back().startTick == 3840 && after.events.back().velocity == 48,
          "Post-rest inherited dynamics stay unchanged");
    const auto once = score;
    check(replaceNumberedBarWithRest(score, 1) && score == once, "Repeated rest replacement is a no-op");
    score.notes.clear();
    check(replaceNumberedBarWithRest(score, 3) && numberedDuration(score) == 7680 &&
              score.notes.back().degree == 0,
          "An empty voice pads up to the requested measure");
    const auto padded = score;
    check(!replaceNumberedBarWithRest(score, 4) && score == padded, "Out-of-range rest is atomic");
    score.notes = {note(2)};
    check(replaceNumberedBarWithRest(score, 0) && score.notes.size() == 1 && score.notes[0].durationTicks == 1920,
          "Partial measure becomes a whole measure rest");
    score.beatsPerBar = 64;
    score.beatUnit = 1;
    score.notes.clear();
    check(replaceNumberedBarWithRest(score, 0) && score.notes[0].durationTicks == MaximumNoteDurationTicks,
          "Wide meter duration stays exact before layout validation");
    score = Score{};
    score.editorMinimumBars = 4;
    score.notes = {note(1), note(2), note(3), note(4), note(5)};
    for (int i = 0; i < 4; ++i)
        score.notes[std::size_t(i)].dynamicLevel = i + 2;
    check(replaceNumberedBarWithRest(score, 0) && score.notes[0].dynamicLevel == 5,
          "The last dynamic in the replaced interval wins");
    composition.voices[0].notes = score.notes;
    check(compositionPlaybackPlan(score, composition).events[0].velocity == 96,
          "Multiple removed dynamics preserve the effective boundary velocity");
    score.notes = {note(1, 4800), note(1)};
    score.notes[0].staccato = true;
    check(replaceNumberedBarWithRest(score, 1) && score.notes[0].staccato && !score.notes[2].staccato,
          "The surviving onset keeps staccato but the restarted suffix does not duplicate it");
}

void numberedRestRepeats()
{
    using namespace singlilt;
    Score original;
    for (int degree : {1, 2, 3})
        for (int beat = 0; beat < 4; ++beat)
            original.notes.push_back(note(degree));

    auto score = original;
    score.repeats = {{4, 8, 2}};
    check(replaceNumberedTimeWithRest(score, 0, 1920) && score.repeats.front() == RepeatSection{1, 5, 2},
          "Collapsing the first bar shifts both boundaries of a later repeat");
    const auto timeline = buildTimeline(score);
    check(timeline.valid() && timeline.events.size() == 13 && timeline.durationTicks == 7680 &&
              !timeline.events.front().attack && timeline.events.front().durationTicks == 1920,
          "The opening rest leaves the full performed duration intact");
    for (std::size_t i = 1; i < timeline.events.size(); ++i)
        check(timeline.events[i].midiPitch == (i <= 8 ? 62 : 64), "Only the second bar repeats");

    score = original;
    score.repeats = {{0, 12, 2, 8}};
    check(replaceNumberedBarWithRest(score, 1) && score.repeats.front() == RepeatSection{0, 9, 2, 5},
          "A rest inside the repeat shifts the first ending and the repeat end together");
    const auto ending = buildTimeline(score);
    check(ending.valid() && ending.events.size() == 14 && !ending.events[4].attack && !ending.events[13].attack &&
              ending.durationTicks == 9600,
          "The rest plays on both passes but the first ending plays once");

    score = original;
    score.repeats = {{0, 4, 2}, {4, 12, 3, 8}};
    check(replaceNumberedBarWithRest(score, 1) && score.repeats[0] == RepeatSection{0, 4, 2} &&
              score.repeats[1] == RepeatSection{4, 9, 3, 5},
          "Adjacent repeats retain their shared boundary");
    score.notes = {note(1, 4800), note(2), note(3)};
    score.repeats = {{0, 3, 2, 1}};
    check(replaceNumberedBarWithRest(score, 1) && score.repeats.front() == RepeatSection{0, 5, 2, 3},
          "Splitting a held note moves later boundaries forward");

    for (const RepeatSection repeat :
         {RepeatSection{5, 12, 2}, RepeatSection{0, 6, 2}, RepeatSection{0, 12, 2, 7}})
    {
        score = original;
        score.repeats = {repeat};
        const auto before = score;
        check(!replaceNumberedTimeWithRest(score, 1920, 1920) && score == before,
              "A repeat start, end or first ending inside the new rest rejects the entire edit");
    }
    score.notes = {note(1), note(2)};
    score.repeats = {{0, 2, 2}};
    const auto partial = score;
    check(!replaceNumberedBarWithRest(score, 0) && score == partial,
          "Filling a partial bar must not extend a repeat past its end");
    score.editorMinimumBars = 2;
    check(replaceNumberedBarWithRest(score, 1) && score.repeats == partial.repeats &&
              numberedDuration(score) == 3840,
          "Padding a later empty bar leaves the earlier repeat untouched");
    score = original;
    score.notes[1].keyOverride = 3;
    const auto keyed = score;
    check(!replaceNumberedTimeWithRest(score, 0, 1920) && score == keyed,
          "Replacing a bar cannot silently discard a key change");
}

void numberedDeletionTies()
{
    using namespace singlilt;
    for (int duration : {3840, 4800})
    {
        Score score;
        score.editorMinimumBars = 4;
        score.notes = {note(1, duration), note(1)};
        score.notes[0].tieToNext = true;
        check(removeNumberedBar(score, 1), "Delete interior/terminal measure");
        check(score.notes.size() == 2 && score.notes[0].tieToNext,
              "Surviving adjacent tied notes remain tied after deleting time");
    }
    Score score;
    score.notes = {note(1, 1920), note(1, 1920), note(1)};
    score.notes[0].tieToNext = true;
    check(removeNumberedBar(score, 1) && !score.notes[0].tieToNext,
          "Do not invent a tie to an unrelated survivor when original successor was removed");
}

void structuredNumberedPerformance()
{
    using namespace singlilt;
    Score score;
    score.editorMinimumBars = 4;
    score.bpm = 120;
    auto first = note(1, 1920);
    auto second = note(1, 1440);
    auto ending = note(3, 1440);
    auto tail = note(5, 1440);
    tail.verseLyrics = {"A", "B"};
    score.notes = {first, second, ending, tail};
    NumberedComposition composition{{{1, "Upper", score.notes}, {2, "Lower", {note(4, 6240)}}}, 3};
    composition.structure = {{{1}, {2, 3, 4, 60, 2}, {3}, {4}}, {{1, 3, 3, 2}}, 5};
    const auto map = performedScoreMap(score, composition);
    check(map.order.size() == 6 && map.order[5].measure == 3 && map.order[5].pass == 1,
          "Second ending follows the last repeat pass");
    auto timeline = compositionTimeline(score, composition);
    near(timeline.durationSeconds(), 16, "Repeated mixed tempo duration");
    near(timeline.secondsAtPosition(1920.5), 2 + .5 / 480, "Fractional position crosses tempo boundary");
    near(timeline.positionAtSeconds(8.25), 4800 + 240, "Repeat restores opening tempo");
    check(timeline.tickAtSeconds(timeline.secondsAtTick(6241)) == 6241 && timeline.events.back().lyric == "B",
          "Roundtrip clock and second ending lyric");
    check(std::any_of(timeline.metronomeBeats.begin(), timeline.metronomeBeats.end(),
                      [](const auto &beat) { return beat.startTick == 3360 && beat.downbeat; }),
          "Local meter defines downbeats");
    const auto sound = compositionPlaybackPlan(score, composition);
    check(sound.durationTicks == timeline.durationTicks &&
              std::any_of(sound.events.begin(), sound.events.end(),
                          [](const auto &event) { return event.startTick == 1920 && event.midiPitch == 62; }),
          "Local key drives actual output");
    check(std::any_of(sound.events.begin(), sound.events.end(), [](const auto &event)
                      { return event.startTick == 0 && event.durationTicks == 4800 && event.midiPitch == 65; }),
          "Sustain crosses a tempo and key boundary without retrigger");
    auto invalid = composition;
    invalid.structure.repeats.push_back({2, 4, 0, 2});
    bool rejected = false;
    try
    {
        performedScoreMap(score, invalid);
    }
    catch (const std::invalid_argument &)
    {
        rejected = true;
    }
    check(rejected, "Overlapping repeats are rejected");
    rejected = false;
    try
    {
        timeline.setTempoChanges({{1920, 60}, {1920, 90}});
    }
    catch (const std::invalid_argument &)
    {
        rejected = true;
    }
    check(rejected, "Conflicting tempo boundaries are rejected");
    near(timeline.durationSeconds(), 16, "Invalid tempo edit preserves clock");
    auto edited = composition;
    auto metadata = score;
    editCompositionMeasure(metadata, edited, 1, false);
    check(edited.structure.measures[2].id == 2 && edited.structure.repeats == composition.structure.repeats,
          "Insertion shifts time while keeping repeat references stable");
    editCompositionMeasure(metadata, edited, 1, true);
    check(numberedMeasures(metadata, edited)[1].bpm == 60 &&
              performedScoreMap(metadata, edited).duration == map.duration,
          "Deleting inserted measure restores time");
    const auto before = edited;
    const auto metadataBefore = metadata;
    rejected = false;
    try
    {
        editCompositionMeasure(metadata, edited, 2, true);
    }
    catch (const std::invalid_argument &)
    {
        rejected = true;
    }
    check(rejected && edited == before && metadata == metadataBefore, "Deleting an ending boundary is atomic");
    auto tied = note(1, 2400);
    tied.tieToNext = true;
    Score tieScore;
    tieScore.notes = {tied, note(1, 480)};
    NumberedComposition tiedComposition{{{1, "Tied", tieScore.notes}}, 2};
    tiedComposition.structure = {{{1}, {2, 0, 0, 60}}, {{1, 2, 0, 2}}, 3};
    const auto repeatedTie = compositionTimeline(tieScore, tiedComposition);
    check(repeatedTie.events.size() >= 6 && repeatedTie.events[0].attack && !repeatedTie.events[1].attack &&
              !repeatedTie.events[2].attack && repeatedTie.events[4].attack,
          "Held and tied notes do not retrigger at written boundaries, but do after a repeat jump");
    Score nearLimit;
    nearLimit.notes.assign(MaximumScoreNotes - 1, note(1, 1));
    NumberedComposition dense{{{1, "Dense", nearLimit.notes}, {2, "Long", {note(3, 120000)}}}, 3};
    const auto densePlayback = compositionTimeline(nearLimit, dense);
    check(densePlayback.valid() && densePlayback.durationTicks == 120000 &&
              densePlayback.metronomeBeats.size() == 250 && densePlayback.metronomeBeats.front().startTick == 0 &&
              densePlayback.metronomeBeats.back().startTick == 119520,
          "A near-limit guide preserves uniform-meter clicks from the first note through the silent tail");
    auto high = note(7);
    high.octave = 4;
    score.tonic = 11;
    score.notes = {high};
    NumberedComposition localKey{{{1, "Upper", score.notes}}, 2};
    localKey.structure = {{{1, 0, 0, 0, 0}}, {}, 2};
    check(compositionPlaybackPlan(score, localKey).events.front().midiPitch == 119,
          "An in-range local note is valid even when the global key would overflow");
    score.tonic = 0;
    localKey.structure.measures.front().tonic = 11;
    rejected = false;
    try
    {
        validateNumberedComposition(score, localKey);
    }
    catch (const std::invalid_argument &)
    {
        rejected = true;
    }
    check(rejected, "Local key may not overflow the MIDI range even if the global key is valid");
}

void numberedComposition()
{
    using namespace singlilt;
    Score score;
    score.editorMinimumBars = 4;
    Note first = note(1);
    first.dynamicLevel = 2;
    first.accent = true;
    first.staccato = true;
    NumberedComposition composition{{{1, "Upper", {first, note(3)}}, {2, "Lower", {note(5, 1920)}}}, 3};
    score.notes = composition.voices.front().notes;
    validateNumberedComposition(score, composition);
    const auto plan = compositionPlaybackPlan(score, composition);
    check(plan.events.size() == 3 && plan.durationTicks == 1920, "All voices compile together");
    check(plan.events[0].startTick == 0 && plan.events[1].startTick == 0 && plan.events[2].startTick == 480,
          "Independent voices keep their written onsets");
    check(plan.events[0].velocity == 64 && plan.events[0].durationTicks == 240,
          "Piano + accent raises velocity; staccato halves gate");
    check(plan.events[2].velocity == 48 && plan.events[2].durationTicks == 480,
          "Dynamic inherits independently without staccato leaking");
    const auto playback = compositionPlaybackScore(score, composition);
    check(numberedDuration(playback) == 1920 && score.notes.size() == 2, "Only playback guide is padded");
    const auto beforeInvalidName = composition;
    for (const auto &invalidName : {std::string{}, std::string(257, 'x')})
    {
        bool invalidRejected = false;
        try
        {
            addNumberedVoice(composition, invalidName);
        }
        catch (const std::invalid_argument &)
        {
            invalidRejected = true;
        }
        check(invalidRejected && composition == beforeInvalidName, "Invalid voice name does not consume an ID");
    }
    const int added = addNumberedVoice(composition, "Third");
    moveNumberedVoice(composition, added, -1);
    check(numberedVoice(composition, added).name == "Third" && composition.voices[1].id == added,
          "Reordering preserves identity");
    editCompositionMeasure(score, composition, 0, false);
    check(numberedVoice(composition, 1).notes.front().degree == 0 &&
              numberedVoice(composition, 2).notes.front().degree == 0 && score.editorMinimumBars == 5,
          "Measure insertion shifts every voice by equal time");
    editCompositionMeasure(score, composition, 0, true);
    check(numberedVoice(composition, 1).notes.front().degree == 1 && compositionDuration(composition) == 1920,
          "Measure removal restores independent timing");
    removeNumberedVoice(composition, added);
    composition.voices[0].notes[0].tieToNext = true;
    composition.voices[0].notes[1].degree = 1;
    composition.voices[0].notes[1].staccato = true;
    score.notes = composition.voices[0].notes;
    const auto tied = compositionPlaybackPlan(score, composition);
    check(tied.events.size() == 2 && tied.events[0].durationTicks == 720,
          "Tie sounds once and shortens only its terminal staccato gate");
    auto invalid = composition;
    invalid.voices[1].id = invalid.voices[0].id;
    bool rejected = false;
    try
    {
        validateNumberedComposition(score, invalid);
    }
    catch (const std::exception &)
    {
        rejected = true;
    }
    check(rejected, "Duplicate voice ids rejected");
    while (composition.voices.size() < MaximumNumberedVoices)
        addNumberedVoice(composition, "Extra");
    rejected = false;
    try
    {
        addNumberedVoice(composition, "Overflow");
    }
    catch (const std::exception &)
    {
        rejected = true;
    }
    check(rejected && composition.voices.size() == MaximumNumberedVoices, "Voice count is bounded atomically");
    while (composition.voices.size() > 1)
        removeNumberedVoice(composition, composition.voices.back().id);
    rejected = false;
    try
    {
        removeNumberedVoice(composition, composition.voices.front().id);
    }
    catch (const std::exception &)
    {
        rejected = true;
    }
    check(rejected && composition.voices.size() == 1, "Last voice is retained");
}

void pitchAndTransposition()
{
    using namespace singlilt;
    auto n = note(1);
    check(midiPitch(n, 0) == 60, "C tonic must be C4");
    check(midiPitch(n, 1) == 61, "C-sharp tonic must be C-sharp4");
    n.degree = 7;
    check(midiPitch(n, 0) == 71, "Major degree 7 must be B4");
    n.octave = -1;
    n.accidental = -1;
    check(midiPitch(n, 0, 2) == 60, "Octave, accidental and transpose must compose");
    check(midiPitch(note(0), 0) == -1, "Rest must be silent");
    check(midiPitch(note(9), 0) == -1, "Invalid degree must not index scale table");
    n.octave = std::numeric_limits<int>::max();
    check(midiPitch(n, 0) == -1, "Huge octave must not overflow");

    Score score;
    score.tonic = 1;
    score.notes = {note(1), note(1), note(5)};
    score.notes[1].keyOverride = 2;
    auto timeline = buildTimeline(score, -1);
    check(timeline.valid(), "Key-change score must be valid");
    check(timeline.events[0].midiPitch == 60 && timeline.events[1].midiPitch == 61 &&
              timeline.events[2].midiPitch == 68,
          "Key override must persist forward");
}

void durationsAndMeter()
{
    using namespace singlilt;
    Score score;
    score.bpm = 60;
    score.notes = {note(1, 720), note(0, 240), note(2, 960)};
    auto timeline = buildTimeline(score);
    check(timeline.valid() && timeline.durationTicks == 1920, "Tick durations must remain exact");
    near(timeline.durationSeconds(), 4.0, "Quarter=60 must last four seconds");
    check(timeline.events[1].startTick == 720 && timeline.events[1].midiPitch == -1,
          "Rest must consume time without a pitch");
    check(ticksPerBar(score) == 1920 && ticksPerMetronomeBeat(score) == 480, "4/4 pulse");
    score.beatsPerBar = 6;
    score.beatUnit = 8;
    check(ticksPerBar(score) == 1440 && ticksPerMetronomeBeat(score) == 720, "6/8 dotted-quarter pulse");
    score.beatsPerBar = 3;
    check(ticksPerBar(score) == 720 && ticksPerMetronomeBeat(score) == 240, "3/8 is simple meter");
    score.beatsPerBar = 12;
    check(ticksPerBar(score) == 2880 && ticksPerMetronomeBeat(score) == 720, "12/8 compound pulse");
    score.beatUnit = 3;
    check(ticksPerBar(score) == 0 && ticksPerMetronomeBeat(score) == 0, "Reject non-binary denominator");
}

void repeatsAndEndings()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1), note(2), note(3), note(4), note(5)};
    score.repeats = {{1, 4, 2, 3}};
    auto timeline = buildTimeline(score);
    check(timeline.valid(), "First/second-ending score must be valid");
    const std::vector<std::size_t> expected{0, 1, 2, 3, 1, 2, 4};
    check(timeline.events.size() == expected.size(), "Repeat expansion count");
    for (std::size_t i = 0; i < expected.size(); ++i)
        check(timeline.events[i].sourceNoteIndex == expected[i], "Repeat must retain original source index");

    // A modulation near a repeat's end must not leak into its repeated beginning.
    score.notes[2].keyOverride = 2;
    timeline = buildTimeline(score);
    check(timeline.events[1].midiPitch == timeline.events[4].midiPitch,
          "Repeat must restore the source key context");
    check(timeline.events[2].midiPitch == timeline.events[5].midiPitch,
          "Repeated key change must be deterministic");

    score.repeats = {{0, 2, 3, -1}, {3, 5, 2, -1}};
    timeline = buildTimeline(score);
    check(timeline.valid() && timeline.events.size() == 11, "Multiple separate repeats");
    score.repeats = {{0, 4, 2, -1}, {1, 2, 2, -1}};
    check(!buildTimeline(score).valid(), "Nested repeat must produce explicit error rather than loop");
    score.repeats = {{0, 6, 2, -1}};
    check(!buildTimeline(score).valid(), "Repeat endpoint must be in range");
    score.repeats = {{0, 2, 100, -1}};
    check(!buildTimeline(score).valid(), "Repeat count must be bounded");
    score.repeats = {{0, 4, 2, 4}};
    check(!buildTimeline(score).valid(), "First ending must lie inside repeat interval");
}

void numberedRangeEdits()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(7), note(0), note(1), note(4)};
    score.notes.front().keyOverride = 2;
    score.notes.front().confidence = 0.2;
    const auto shifted = editedNumberedRange(score, 0, 3, 1, -1);
    check(shifted.notes[0].degree == 1 && shifted.notes[0].octave == 1 && shifted.notes[0].keyOverride == 2 &&
              shifted.notes[0].confidence == 1.0 && shifted.notes[1].degree == 0 &&
              shifted.notes[1].durationTicks == 240 && midiPitch(shifted.notes[2], 2) == 63 &&
              shifted.notes[3] == score.notes[3],
          "Semitone carry, rests, key and range boundaries");
    const auto voice = editedNumberedRange(shifted, 0, shifted.notes.size(), -12, 1);
    check(voice.notes[0].octave == 0 && voice.notes[3].octave == -1 && voice.notes[3].durationTicks == 960,
          "A whole voice can move an octave and double in duration");
    score.notes.back().durationTicks = 1;
    bool rejected = false;
    try
    {
        editedNumberedRange(score, 0, score.notes.size(), 1, -1);
    }
    catch (const std::invalid_argument &)
    {
        rejected = true;
    }
    check(rejected && score.notes.front().degree == 7 && score.notes.front().confidence == 0.2,
          "Invalid final duration leaves the entire source untouched");
}

void repeatOccurrences()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1), note(2, 240), note(3, 240), note(4), note(5), note(6)};
    score.repeats = {{0, 3, 3}, {3, 5, 2, 4}};
    const auto timeline = buildTimeline(score);
    check(timeline.valid(), "Independent repeats with a first ending");
    std::vector<int> counts(score.notes.size());
    for (const auto &event : timeline.events)
        ++counts.at(event.sourceNoteIndex);
    check(counts == std::vector<int>{3, 3, 3, 2, 1, 1}, "Each written note has the expected occurrence count");
    check(timeline.durationTicks == 4800, "The first ending contributes exactly one quarter");
}

void alignedVoiceChord()
{
    using namespace singlilt;
    Score score;
    score.editorMinimumBars = 1;
    score.notes = {note(0), note(1)};
    NumberedComposition parts{{{1, "Root", score.notes},
                               {2, "Third", {note(0, 240), note(0, 240), note(3, 240)}},
                               {3, "Fifth", {note(0), note(5, 960)}}},
                              4};
    const auto plan = compositionPlaybackPlan(score, parts);
    check(plan.valid() && plan.events.size() == 3 && plan.durationTicks == 1440, "Three independent gates");
    for (const auto [pitch, ticks] : {std::pair{60, 480}, {64, 240}, {67, 960}})
        check(std::ranges::count_if(plan.events,
                                    [=](const auto &event) {
                                        return event.startTick == 480 && event.midiPitch == pitch &&
                                               event.durationTicks == ticks;
                                    }) == 1,
              "Split rests and sustained voices share the same chord onset");
}

void transposedSpeedBounds()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    score.notes = {note(1, 1), note(0, 479), note(7, MaximumNoteDurationTicks)};
    for (const double speed : {0.25, 2.0})
    {
        const auto timeline = buildTimeline(score, -12);
        const auto tones = expectedSingingTones(timeline, speed);
        check(tones.size() == 2 && tones.front().midiPitch == 48 && tones.back().midiPitch == 59,
              "Speed preserves transposed pitches and rests");
        near(tones.front().endSeconds, 1.0 / (960 * speed), "A one-tick note remains audible");
        near(tones.back().startSeconds, 0.5 / speed, "The rest scales with the notes");
        near(tones.back().endSeconds, (480 + MaximumNoteDurationTicks) / (960 * speed),
             "Maximum duration has an exact exclusive end");
        check(!timeline.eventIndexAtTick(timeline.tickAtSeconds(tones.back().endSeconds * speed)),
              "The final boundary is outside playback");
    }
}

void ties()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(3, 480), note(3, 240), note(3, 240), note(4)};
    score.notes[0].tieToNext = true;
    score.notes[1].tieToNext = true;
    auto timeline = buildTimeline(score);
    check(timeline.valid() && timeline.events.size() == 4, "Ties retain cursor segments");
    check(timeline.events[0].attack && !timeline.events[1].attack && !timeline.events[2].attack &&
              timeline.events[3].attack,
          "Tied notes must not retrigger");
    check(timeline.durationTicks == 1440, "Ties retain exact duration");
    score.notes[2].tieToNext = true;
    timeline = buildTimeline(score);
    check(timeline.valid() && !timeline.diagnostics.empty() && timeline.events[3].attack,
          "Pitch-mismatched tie must warn and retrigger");
    score.notes.back().tieToNext = true;
    check(buildTimeline(score).diagnostics.size() == 2, "Unfinished terminal tie must warn");
}

void validation()
{
    using namespace singlilt;
    Score score;
    check(!buildTimeline(score).valid(), "Empty score cannot play");
    score.notes = {note(1)};
    score.bpm = std::numeric_limits<double>::quiet_NaN();
    check(!buildTimeline(score).valid(), "NaN tempo must fail");
    score.bpm = 90;
    score.notes[0].durationTicks = 0;
    auto timeline = buildTimeline(score);
    check(!timeline.valid() && timeline.events.empty(), "Invalid score must not produce partial playback");
    score.notes[0] = note(8);
    check(!buildTimeline(score).valid(), "Invalid degree must fail");
    score.notes[0] = note(1);
    score.notes[0].keyOverride = 12;
    check(!buildTimeline(score).valid(), "Invalid key override must fail");
    score.notes[0] = note(1);
    check(!buildTimeline(score, 100).valid(), "Out-of-MIDI-range transpose must fail");
    score.notes[0].confidence = 1.1;
    check(!buildTimeline(score).valid(), "Invalid confidence must fail");
    score.notes[0] = note(1);
    score.notes[0].source.width = -1;
    check(!buildTimeline(score).valid(), "Malformed source rectangle must fail");
    score.notes.assign(7000, note(1));
    score.repeats = {{0, 7000, 16, -1}};
    check(!buildTimeline(score).valid(), "Expanded event count must remain bounded");
}

void seekBounds()
{
    using namespace singlilt;
    Score score;
    score.bpm = 120;
    score.notes = {note(1), note(2), note(0)};
    const auto timeline = buildTimeline(score);
    check(timeline.clampTick(-3) == 0 && timeline.clampTick(9999) == 1440, "Seek clamps to song bounds");
    check(timeline.tickAtSeconds(-1) == 0 && timeline.tickAtSeconds(200) == 1440, "Seconds seek bounds");
    check(timeline.tickAtSeconds(std::numeric_limits<double>::quiet_NaN()) == 0, "NaN seek is start");
    check(timeline.tickAtSeconds(std::numeric_limits<double>::infinity()) == 1440, "Infinite seek is end");
    check(timeline.tickAtSeconds(0.5) == 480, "Seconds map to exact boundary");
    check(timeline.eventIndexAtTick(0) == 0 && timeline.eventIndexAtTick(479) == 0 &&
              timeline.eventIndexAtTick(480) == 1,
          "Cursor switches at note boundary");
    check(!timeline.eventIndexAtTick(-1) && !timeline.eventIndexAtTick(1440), "No active note outside timeline");
    near(timeline.secondsAtTick(-1), 0, "Negative tick clamps");
    near(timeline.secondsAtTick(9999), 1.5, "Past-end tick clamps");
}

void verseLyricsAndMigration()
{
    using namespace singlilt;
    auto n = note(1);
    n.lyric = "legacy A\r\nlegacy B";
    check(lyricVerses(n) == std::vector<std::string>{"legacy A", "legacy B"}, "Migrate Windows newline verses");
    check(lyricForVerse(n, 1) == "legacy B", "Legacy B lyric must be selected");
    n.lyric = "/B/";
    check(lyricVerses(n) == std::vector<std::string>{"", "B", ""}, "Slash migration retains empty endpoints");
    n.lyric = "A/\nC";
    check(lyricVerses(n) == std::vector<std::string>{"A", "", "C"}, "Mixed delimiters retain blank B");
    n.verseLyrics = {"explicit A", ""};
    check(lyricForVerse(n, 0) == "explicit A" && lyricForVerse(n, 1).empty(), "Explicit blank B stays blank");
    check(lyricForVerse(n, 2).empty(), "Missing third verse must not repeat A");
    n.verseLyrics = {"", "explicit B"};
    check(lyricForVerse(n, 0).empty() && lyricForVerse(n, 1) == "explicit B", "Blank A does not shift B");
    n.verseLyrics = {"shared"};
    check(lyricForVerse(n, 0) == "shared" && lyricForVerse(n, 15) == "shared", "Singleton shared on every pass");
    n.verseLyrics = {""};
    check(lyricForVerse(n, 0).empty() && lyricForVerse(n, 1).empty(),
          "Explicit empty singleton hides legacy text");
    check(lyricForVerse(n, -1).empty(), "Negative verse lookup is empty");
    Score score;
    check(programForVerse(score, 0) == 0 && programForVerse(score, 1) == 4, "Default A/B programs");
    check(programForVerse(score, 15) == 4 && programForVerse(score, -1) == 0, "Program lookup stays bounded");
}

void repeatVersesAndSeeking()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1), note(2), note(3), note(4)};
    score.notes[0].verseLyrics = {"shared prefix"};
    score.notes[1].verseLyrics = {"A2", "B2"};
    score.notes[2].verseLyrics = {"A3", "B3"};
    score.notes[3].verseLyrics = {"tail A", "tail B"};
    score.notes[1].id = 42;
    score.notes[1].source = {123, 234, 15, 18};
    score.repeats = {{1, 3, 2, -1}};
    const auto timeline = buildTimeline(score);
    check(timeline.valid() && timeline.events.size() == 6 && timeline.durationTicks == 2880,
          "Verse annotation must not change repeated source order or duration");
    const auto &firstPass = timeline.events[1];
    const auto &secondPass = timeline.events[3];
    check(firstPass.sourceNoteIndex == secondPass.sourceNoteIndex && firstPass.midiPitch == secondPass.midiPitch &&
              firstPass.durationTicks == secondPass.durationTicks,
          "A/B events share the source, pitch and rhythm");
    check(score.notes[firstPass.sourceNoteIndex].id == 42 &&
              score.notes[secondPass.sourceNoteIndex].source.x == 123,
          "Both passes preserve original image anchor");
    check(firstPass.verseIndex == 0 && firstPass.program == 0 && firstPass.lyric == "A2", "First pass uses A");
    check(secondPass.verseIndex == 1 && secondPass.program == 4 && secondPass.lyric == "B2", "Second pass uses B");
    check(timeline.events.back().verseIndex == 1 && timeline.events.back().lyric == "tail B", "Tail retains B");
    check(timeline.events[*timeline.eventIndexAtTick(1439)].verseIndex == 0, "Before repeat boundary remains A");
    const auto boundary = timeline.eventIndexAtTick(1440);
    check(boundary && timeline.events[*boundary].verseIndex == 1 && timeline.events[*boundary].program == 4,
          "Seek at repeat boundary resolves B instrument");
    check(timeline.events[*timeline.eventIndexAtTick(1680)].lyric == "B2", "Seek inside B resolves B lyric");
    score.repeats.clear();
    const auto single = buildTimeline(score);
    for (const auto &event : single.events)
        check(event.verseIndex == 0 && event.program == 0, "No repeat remains A");
}

void verseEndingsAndCarry()
{
    using namespace singlilt;
    Score score;
    for (int i = 0; i < 8; ++i)
    {
        auto n = note(i % 7 + 1);
        n.verseLyrics = {"A" + std::to_string(i), "B" + std::to_string(i), "C" + std::to_string(i)};
        score.notes.push_back(n);
    }
    score.repeats = {{1, 4, 2, 3}, {5, 7, 3, -1}};
    const auto timeline = buildTimeline(score);
    const std::vector<std::size_t> sources{0, 1, 2, 3, 1, 2, 4, 5, 6, 5, 6, 5, 6, 7};
    const std::vector<int> verses{0, 0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 2, 2, 2};
    check(timeline.valid() && timeline.events.size() == sources.size(), "Multiple repeat verse layout valid");
    for (std::size_t i = 0; i < sources.size(); ++i)
    {
        const auto &event = timeline.events[i];
        check(event.sourceNoteIndex == sources[i] && event.verseIndex == verses[i],
              "Ending and next-repeat verse order");
        check(event.program == (verses[i] == 0 ? 0 : 4), "Third verse reuses final configured program");
        check(event.lyric == std::string(1, static_cast<char>('A' + verses[i])) + std::to_string(sources[i]),
              "Each ending and tail uses occurrence verse lyrics");
    }
    check(timeline.events[3].lyric == "A3" && timeline.events[6].lyric == "B4", "First ending A, second ending B");
    check(timeline.events[7].verseIndex == 0, "A new repeat resets its first pass to A");
    check(timeline.events.back().verseIndex == 2, "Final tail carries last repeat pass");
}

void verseTiesAndValidation()
{
    using namespace singlilt;
    Score score;
    score.versePrograms = {73, 24};
    score.notes = {note(3), note(3), note(4)};
    score.notes[0].verseLyrics = {"A", "B"};
    score.notes[1].tieToNext = true;
    score.repeats = {{0, 2, 2, -1}};
    auto timeline = buildTimeline(score);
    check(timeline.valid() && timeline.events.size() == 5, "Cross-pass tie score must be valid");
    check(!timeline.events[2].attack && timeline.events[2].verseIndex == 1 && timeline.events[2].program == 73 &&
              timeline.events[2].lyric == "B",
          "Tied B occurrence retains sounding A timbre but uses B lyric");
    check(timeline.events[3].attack && timeline.events[3].program == 24, "Next attack switches to B timbre");
    score.notes[0].degree = 0;
    timeline = buildTimeline(score);
    check(timeline.events[2].midiPitch == -1 && timeline.events[2].program == 24,
          "A B-pass rest must not inherit the previous sounding timbre");

    score.repeats.clear();
    score.notes = {note(1)};
    for (const auto &programs : std::vector<std::vector<int>>{{}, {-1}, {128}, std::vector<int>(17, 0)})
    {
        score.versePrograms = programs;
        const auto invalid = buildTimeline(score);
        check(!invalid.valid() && invalid.events.empty(), "Invalid program configuration rejected atomically");
    }
    score.versePrograms = {127};
    check(buildTimeline(score).valid(), "Last General MIDI program is valid");
    score.notes[0].verseLyrics.assign(17, "text");
    check(!buildTimeline(score).valid(), "Explicit lyrics limited to 16 slots");
    score.notes[0].verseLyrics.clear();
    score.notes[0].lyric.assign(16, '/');
    check(!buildTimeline(score).valid(), "Legacy lyric delimiters must also respect verse limit");
    score.notes[0].verseLyrics = {"A", ""};
    check(buildTimeline(score).valid(), "Authoritative explicit lyrics ignore stale legacy field");
}

void controllableVelocity()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1, 480), note(2, 240), note(3, 240), note(4, 480), note(0, 480)};
    const auto accented = buildTimeline(score);
    const std::vector<int> expected{96, 88, 84, 88, 0};
    check(accented.valid() && accented.durationTicks == 1920, "Velocity score retains exact bar duration");
    for (std::size_t i = 0; i < expected.size(); ++i)
        check(accented.events[i].velocity == expected[i], "Downbeat, beat, offbeat and rest velocity");
    score.accentBeats = false;
    const auto uniform = buildTimeline(score);
    for (std::size_t i = 0; i < uniform.events.size(); ++i)
    {
        const auto &event = uniform.events[i];
        check(event.velocity == (event.midiPitch < 0 ? 0 : 88), "Disabled accents produce uniform attacks");
        check(event.startTick == accented.events[i].startTick &&
                  event.durationTicks == accented.events[i].durationTicks &&
                  event.midiPitch == accented.events[i].midiPitch &&
                  event.sourceNoteIndex == accented.events[i].sourceNoteIndex &&
                  event.verseIndex == accented.events[i].verseIndex && event.lyric == accented.events[i].lyric,
              "Dynamics must not change pitches, timestamps, source anchors or verse text");
    }
    score.accentBeats = true;
    score.baseVelocity = 127;
    auto timeline = buildTimeline(score);
    check(timeline.events[0].velocity == 127 && timeline.events[2].velocity == 123, "Upper velocity clamp");
    score.baseVelocity = 1;
    timeline = buildTimeline(score);
    check(timeline.events[0].velocity == 9 && timeline.events[2].velocity == 1, "Lower velocity clamp");
    score.baseVelocity = 88;
    score.repeats = {{0, 5, 2, -1}};
    timeline = buildTimeline(score);
    check(timeline.durationTicks == 3840, "Dynamics preserve repeat timing");
    for (std::size_t i = 0; i < 5; ++i)
        check(timeline.events[i].velocity == timeline.events[i + 5].velocity,
              "Source accents repeat deterministically");

    score.repeats.clear();
    score.notes = {note(1, 240), note(1, 240), note(2, 480), note(3, 960)};
    score.notes[0].tieToNext = true;
    timeline = buildTimeline(score);
    check(timeline.events[0].velocity == 96 && !timeline.events[1].attack && timeline.events[1].velocity == 96,
          "An offbeat tied continuation keeps the original attack strength");

    score.notes = {note(1, 240), note(2, 240), note(3), note(4), note(5), note(6)};
    for (std::size_t i = 2; i < score.notes.size(); ++i)
        score.notes[i].measure = 1;
    timeline = buildTimeline(score);
    check(timeline.events[0].velocity == 88 && timeline.events[1].velocity == 84 &&
              timeline.events[2].velocity == 96,
          "Initial short pickup avoids a false downbeat accent");

    score.beatsPerBar = 6;
    score.beatUnit = 8;
    score.notes = {note(1, 720), note(2, 240), note(3, 240), note(4, 240)};
    timeline = buildTimeline(score);
    check(timeline.events[0].velocity == 96 && timeline.events[1].velocity == 88 &&
              timeline.events[2].velocity == 84,
          "Compound meter accents follow dotted-quarter beats");
    for (const auto invalidBase : {0, 128})
    {
        score.baseVelocity = invalidBase;
        const auto invalid = buildTimeline(score);
        check(!invalid.valid() && invalid.events.empty(), "Invalid base velocity rejected atomically");
    }
}

bool accompanimentErrors(const std::vector<singlilt::Diagnostic> &diagnostics)
{
    return std::any_of(diagnostics.begin(), diagnostics.end(), [](const singlilt::Diagnostic &diagnostic)
                       { return diagnostic.severity == singlilt::DiagnosticSeverity::Error; });
}

bool accompanimentDiagnostic(const std::vector<singlilt::Diagnostic> &diagnostics, const std::string &key)
{
    return std::any_of(diagnostics.begin(), diagnostics.end(),
                       [&key](const singlilt::Diagnostic &diagnostic) { return diagnostic.message == key; });
}

void accompanimentDeterminismAndPatterns()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1, 480), note(3, 480), note(5, 480), note(1, 480)};
    const auto originalTimeline = buildTimeline(score);
    const auto first = generateAccompaniment(score);
    const auto second = generateAccompaniment(score);
    check(first.valid() && first.chords.size() == 1, "One bar generates one harmonic suggestion");
    check(first.melodyFingerprint == second.melodyFingerprint && first.generatorVersion == 1,
          "Generation preserves a deterministic source fingerprint/version");
    check(first.chords[0].rootPitchClass == 0 && first.chords[0].quality == ChordQuality::Major,
          "C major triad melody suggests C major");
    check(first.chords[0].startTick == 0 && first.chords[0].endTick == 1920 &&
              first.chords[0].inversion == second.chords[0].inversion,
          "Generation is deterministic and half-open");
    check(!accompanimentErrors(validateAccompaniment(score, first)), "Generated arrangement validates");
    const auto block = buildAccompanimentPlan(score, originalTimeline, first);
    const auto repeated = buildAccompanimentPlan(score, originalTimeline, second);
    check(block.valid() && block.events.size() == 8 && block.durationTicks == 1920,
          "4/4 block pattern has two three-note chords and two bass attacks, not one attack per melody note");
    for (std::size_t i = 0; i < block.events.size(); ++i)
    {
        const auto &event = block.events[i];
        const auto &same = repeated.events[i];
        check(event.startTick == same.startTick && event.durationTicks == same.durationTicks &&
                  event.midiPitch == same.midiPitch && event.role == same.role && event.velocity == same.velocity,
              "Accompaniment event ordering and voicing are deterministic");
        check(event.midiPitch >= 36 && event.midiPitch <= 72 && event.durationTicks == 960,
              "Voicing leaves playback-transpose headroom and holds across short melody notes");
        check(event.velocity == (event.role == AccompanimentRole::Bass ? 68 : 62),
              "Roles keep separate velocities");
    }
    auto arpeggioArrangement = first;
    arpeggioArrangement.settings.pattern = AccompanimentPattern::Arpeggio;
    const auto arpeggio = buildAccompanimentPlan(score, originalTimeline, arpeggioArrangement);
    check(arpeggio.valid() && arpeggio.events.size() == 10 && arpeggio.durationTicks == block.durationTicks,
          "Arpeggio has eight subdivisions and two bass notes on the same melody clock");
    for (const auto &event : arpeggio.events)
    {
        if (event.role == AccompanimentRole::Chord)
            check(event.durationTicks == 240, "Arpeggio uses eighth-note subdivisions");
    }
    const auto unchanged = buildTimeline(score);
    check(unchanged.events.size() == originalTimeline.events.size() &&
              unchanged.durationTicks == originalTimeline.durationTicks,
          "Generation never adds notes to melody timeline");
    for (std::size_t i = 0; i < unchanged.events.size(); ++i)
        check(unchanged.events[i].midiPitch == originalTimeline.events[i].midiPitch &&
                  unchanged.events[i].startTick == originalTimeline.events[i].startTick,
              "Generation leaves source pitch and timing untouched");
}

void accompanimentMinorAndModulation()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(6, 480), note(1, 480), note(3, 480), note(6, 480)};
    auto arrangement = generateAccompaniment(score);
    check(arrangement.valid() && arrangement.chords[0].rootPitchClass == 9 &&
              arrangement.chords[0].quality == ChordQuality::Minor,
          "A-centered 6-1-3 melody analyzes relative A minor, not C minor");
    AccompanimentSettings settings;
    settings.mode = HarmonicMode::Minor;
    score.tonic = 2;
    arrangement = generateAccompaniment(score, settings);
    check(arrangement.chords[0].rootPitchClass == 11 && arrangement.chords[0].quality == ChordQuality::Minor,
          "1=D with implicit minor tonic means B minor");
    settings.harmonicTonic = 2;
    score.notes = {note(1, 960), note(1, 960)};
    score.notes[0].accidental = 0;
    score.notes[1].accidental = 0;
    arrangement = generateAccompaniment(score, settings);
    check(arrangement.chords[0].rootPitchClass == 2 && arrangement.chords[0].quality == ChordQuality::Minor,
          "Explicit harmonic tonic uses absolute D pitch class independent of numbered 1");
    score.tonic = 0;
    settings.mode = HarmonicMode::Major;
    settings.harmonicTonic = -1;
    score.notes = {note(1, 960), note(1, 960)};
    score.notes[1].keyOverride = 2;
    arrangement = generateAccompaniment(score, settings);
    check(arrangement.valid() && arrangement.chords.size() == 2 && arrangement.chords[0].endTick == 960 &&
              arrangement.chords[1].startTick == 960,
          "Midbar modulation splits source harmony without stretching the melody");
    check(arrangement.chords[0].rootPitchClass == 0 && arrangement.chords[1].rootPitchClass == 2,
          "Automatic source-key contexts keep C then D roots in absolute coordinates");
    const auto plan = buildAccompanimentPlan(score, buildTimeline(score, 2), arrangement);
    check(plan.valid() && std::any_of(plan.events.begin(), plan.events.end(), [](const AccompanimentEvent &event)
                                      { return event.startTick == 0 && event.midiPitch % 12 == 0; }),
          "Supplying a transposed melody timeline does not transpose accompaniment in the domain layer");
    score.notes[0].accidental = 1;
    arrangement = generateAccompaniment(score, settings);
    check(arrangement.valid() &&
              accompanimentDiagnostic(arrangement.diagnostics, "messages.accompaniment.chromatic_notes"),
          "Chromatic melody produces an explicit review suggestion, not a rewritten pitch");
}

void accompanimentPickupAndMeters()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(5, 240), note(1, 1920), note(3, 960)};
    score.notes[1].measure = 1;
    score.notes[2].measure = 2;
    auto arrangement = generateAccompaniment(score);
    check(arrangement.valid() && arrangement.chords.size() == 3 && arrangement.chords[0].startTick == 0 &&
              arrangement.chords[0].endTick == 240 && arrangement.chords[1].startTick == 240 &&
              arrangement.chords[1].endTick == 2160 && arrangement.chords[2].endTick == 3120,
          "Pickup/full/final partial source measures keep exact ticks");
    check(accompanimentDiagnostic(arrangement.diagnostics, "messages.accompaniment.pickup") &&
              accompanimentDiagnostic(arrangement.diagnostics, "messages.accompaniment.incomplete_final_measure"),
          "Pickup and final partial measures are diagnosed");
    score.notes[1].durationTicks = 960;
    arrangement = generateAccompaniment(score);
    check(arrangement.valid() &&
              accompanimentDiagnostic(arrangement.diagnostics, "messages.accompaniment.measure_alignment") &&
              arrangement.chords[0].endTick == 1920 && arrangement.chords.back().endTick == 2160,
          "Invalid middle measure is regrouped by cumulative ticks with a correction diagnostic");
    score.notes = {note(1, 960), note(3, 960), note(5, 960), note(1, 960)};
    arrangement = generateAccompaniment(score);
    check(arrangement.valid() && arrangement.chords.size() == 2,
          "A single unannotated OCR measure spanning bars falls back to cumulative ticks");
    for (const auto meter : {2, 3, 4})
    {
        score.beatsPerBar = meter;
        score.beatUnit = 4;
        score.notes = {note(1, meter * 480)};
        arrangement = generateAccompaniment(score);
        const auto plan = buildAccompanimentPlan(score, buildTimeline(score), arrangement);
        check(arrangement.valid() && plan.valid() && plan.durationTicks == meter * 480,
              "Supported simple meters preserve the source bar length");
    }
    score.beatsPerBar = 6;
    score.beatUnit = 8;
    score.bpm = 60;
    score.notes = {note(1, 1440)};
    arrangement = generateAccompaniment(score);
    const auto timeline = buildTimeline(score);
    const auto compound = buildAccompanimentPlan(score, timeline, arrangement);
    check(compound.valid() && compound.events.size() == 8, "6/8 has two dotted-quarter chord/bass groups");
    check(compound.events[0].durationTicks == 720 && compound.events[4].startTick == 720,
          "6/8 accompaniment follows compound grouping");
    near(timeline.durationSeconds(), 3, "6/8 BPM remains quarter notes per minute");
    for (const auto meter : {5, 7, 9, 12})
    {
        score.beatsPerBar = meter;
        arrangement = generateAccompaniment(score);
        check(!arrangement.valid() && arrangement.chords.empty() &&
                  accompanimentDiagnostic(arrangement.diagnostics, "messages.accompaniment.meter_unsupported"),
              "Unsupported P0 meters fail explicitly instead of silently acting like 4/4");
    }
}

void accompanimentRepeatsAndSourceRuns()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1, 240), note(2, 240), note(3, 240), note(4, 240), note(5, 240)};
    score.repeats = {{1, 4, 2, 3}};
    score.notes[1].verseLyrics = {"A", "B"};
    const auto timeline = buildTimeline(score);
    AccompanimentArrangement arrangement;
    arrangement.melodyFingerprint = accompanimentFingerprint(score);
    arrangement.chords = {{0, 1200, 0, ChordQuality::Major}};
    auto plan = buildAccompanimentPlan(score, timeline, arrangement);
    check(plan.valid() && plan.durationTicks == 1680, "Repeat/endings accompaniment follows the melody duration");
    check(plan.events.size() == 12,
          "Continuous short notes share sustained chords while each jump restores four voices");
    for (const auto &event : plan.events)
    {
        check(event.startTick + event.durationTicks <= plan.durationTicks, "No event crosses the song end");
        check(!(event.startTick < 960 && event.startTick + event.durationTicks > 960),
              "The repeat-back jump truncates old sustained harmony");
        check(!(event.startTick < 1440 && event.startTick + event.durationTicks > 1440),
              "The skipped first ending truncates harmony before the second ending");
    }
    check(timeline.events[4].verseIndex == 1 && timeline.events[4].lyric == "B",
          "Independent accompaniment plan never changes the melody verse cursor");
    arrangement.chords = {{0, 240, 0, ChordQuality::None},
                          {240, 720, 0, ChordQuality::Major},
                          {720, 960, 5, ChordQuality::Major},
                          {960, 1200, 7, ChordQuality::Major}};
    plan = buildAccompanimentPlan(score, timeline, arrangement);
    const auto hasRootAt = [&plan](std::int64_t tick, int pitchClass)
    {
        return std::any_of(plan.events.begin(), plan.events.end(),
                           [tick, pitchClass](const AccompanimentEvent &event)
                           {
                               return event.startTick == tick && event.role == AccompanimentRole::Bass &&
                                      event.midiPitch % 12 == pitchClass;
                           });
    };
    check(plan.valid() && hasRootAt(720, 5) && hasRootAt(1440, 7),
          "First and second endings use their own source harmony");
    check(!hasRootAt(1200, 5), "The first-ending chord never leaks into the later pass");
    score.repeats = {{0, 5, 3, -1}};
    arrangement.melodyFingerprint = accompanimentFingerprint(score);
    plan = buildAccompanimentPlan(score, buildTimeline(score), arrangement);
    check(plan.valid() && plan.durationTicks == 3600, "Multiple repeat passes expand the accepted arrangement");
    check(hasRootAt(240, 0) && hasRootAt(1440, 0) && hasRootAt(2640, 0),
          "Every occurrence preserves source chord timing");
}

void accompanimentFingerprintBoundaries()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1), note(3), note(5), note(1)};
    const auto original = accompanimentFingerprint(score);
    auto edited = score;
    edited.title = "New title";
    edited.imagePath = "new.png";
    edited.bpm = 140;
    edited.baseVelocity = 20;
    edited.accentBeats = false;
    edited.versePrograms = {73, 24};
    edited.notes[0].lyric = "new words";
    edited.notes[0].verseLyrics = {"A", "B"};
    edited.notes[0].confidence = 0.2;
    edited.notes[0].source = {10, 20, 30, 40};
    edited.notes[0].id = 99;
    edited.notes[0].line = 2;
    check(accompanimentFingerprint(edited) == original,
          "Lyrics, image anchors, title, tempo, dynamics and melody programs do not invalidate harmony");
    for (int field = 0; field < 9; ++field)
    {
        edited = score;
        switch (field)
        {
        case 0:
            edited.notes[0].degree = 2;
            break;
        case 1:
            edited.notes[0].octave = -1;
            break;
        case 2:
            edited.notes[0].accidental = 1;
            break;
        case 3:
            edited.notes[0].durationTicks = 240;
            break;
        case 4:
            edited.notes[0].keyOverride = 2;
            break;
        case 5:
            edited.notes[0].measure = 1;
            break;
        case 6:
            edited.notes[0].tieToNext = true;
            break;
        case 7:
            edited.tonic = 2;
            break;
        case 8:
            edited.beatsPerBar = 3;
            break;
        }
        check(accompanimentFingerprint(edited) != original,
              "Every harmony-relevant note/key/meter field invalidates");
    }
    edited = score;
    edited.repeats = {{0, 4, 2, 3}};
    const auto repeated = accompanimentFingerprint(edited);
    check(repeated != original, "Repeat path changes invalidate");
    edited.repeats[0].count = 3;
    check(accompanimentFingerprint(edited) != repeated, "Repeat occurrence count changes invalidate");
    edited = score;
    edited.beatUnit = 8;
    check(accompanimentFingerprint(edited) != original, "Meter denominator changes invalidate");
}

void accompanimentValidationAndUserCorrections()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1, 1920)};
    const auto timeline = buildTimeline(score);
    const auto generated = generateAccompaniment(score);
    check(generated.valid() && AccompanimentPlan{}.valid(), "Empty legacy audio plan is valid silence");
    auto arrangement = generated;
    arrangement.chords[0].rootPitchClass = 5;
    arrangement.chords[0].quality = ChordQuality::Minor;
    arrangement.chords[0].inversion = 2;
    arrangement.chords[0].userEdited = true;
    const auto corrected = buildAccompanimentPlan(score, timeline, arrangement);
    check(corrected.valid() && arrangement.chords[0].userEdited && corrected.events.front().midiPitch % 12 == 0,
          "Corrected F minor second inversion persists and changes voiced chord pitches");
    arrangement.settings.pattern = AccompanimentPattern::Arpeggio;
    check(buildAccompanimentPlan(score, timeline, arrangement).valid() &&
              arrangement.chords[0].rootPitchClass == 5 && arrangement.chords[0].inversion == 2,
          "Pattern changes preserve user-corrected roots, quality and inversion");
    arrangement.chords[0].quality = ChordQuality::None;
    arrangement.chords[0].inversion = 0;
    auto silent = buildAccompanimentPlan(score, timeline, arrangement);
    check(silent.valid() && silent.events.empty() && silent.durationTicks == 1920,
          "Explicit no-accompaniment intervals retain the complete logical duration");
    arrangement.chords.clear();
    silent = buildAccompanimentPlan(score, timeline, arrangement);
    check(silent.valid() && silent.events.empty(), "A valid empty accepted arrangement is silence");
    for (int field = 0; field < 12; ++field)
    {
        arrangement = generated;
        switch (field)
        {
        case 0:
            arrangement.chords[0].startTick = -1;
            break;
        case 1:
            arrangement.chords[0].endTick = 0;
            break;
        case 2:
            arrangement.chords[0].endTick = 1921;
            break;
        case 3:
            arrangement.chords.push_back(arrangement.chords[0]);
            break;
        case 4:
            arrangement.chords[0].rootPitchClass = 12;
            break;
        case 5:
            arrangement.chords[0].quality = static_cast<ChordQuality>(99);
            break;
        case 6:
            arrangement.chords[0].inversion = 3;
            break;
        case 7:
            arrangement.settings.chordProgram = 128;
            break;
        case 8:
            arrangement.settings.bassVelocity = 0;
            break;
        case 9:
            arrangement.settings.harmonicTonic = 12;
            break;
        case 10:
            arrangement.settings.pattern = static_cast<AccompanimentPattern>(99);
            break;
        case 11:
            arrangement.generatorVersion = 2;
            break;
        }
        const auto invalid = buildAccompanimentPlan(score, timeline, arrangement);
        check(!invalid.valid() && invalid.events.empty(),
              "Invalid arrangements fail atomically without partial audio");
    }
    arrangement = generated;
    score.notes[0].durationTicks = 960;
    auto invalid = buildAccompanimentPlan(score, buildTimeline(score), arrangement);
    check(!invalid.valid() && invalid.events.empty() &&
              accompanimentDiagnostic(invalid.diagnostics, "messages.accompaniment.stale"),
          "Source edits preserve old arrangement data but reject stale audio");
    score.notes[0].durationTicks = 1920;
    auto malformedTimeline = timeline;
    malformedTimeline.events[0].sourceNoteIndex = 100;
    invalid = buildAccompanimentPlan(score, malformedTimeline, generated);
    check(!invalid.valid() && invalid.events.empty(), "Malformed source mapping cannot index outside the score");
    malformedTimeline = timeline;
    malformedTimeline.events[0].durationTicks = 1919;
    check(!buildAccompanimentPlan(score, malformedTimeline, generated).valid(),
          "A stale timeline duration cannot silently shift accompaniment");
    score.notes = {note(0, 1920)};
    arrangement = generateAccompaniment(score);
    check(arrangement.valid() && arrangement.chords[0].quality == ChordQuality::None &&
              buildAccompanimentPlan(score, buildTimeline(score), arrangement).events.empty(),
          "All-rest passage stays silent instead of inventing a tonic attack");
    score.notes[0].durationTicks = 0;
    check(!generateAccompaniment(score).valid(), "Invalid source duration fails generation");
}

void accompanimentEventBounds()
{
    using namespace singlilt;
    Score score;
    score.notes.assign(1600, note(1, TicksPerQuarter * 256));
    auto arrangement = generateAccompaniment(score);
    check(!arrangement.valid() && arrangement.chords.empty() &&
              accompanimentDiagnostic(arrangement.diagnostics, "messages.accompaniment.event_limit"),
          "An enormous valid-tick source cannot allocate unbounded chord intervals");
    score.notes = {note(1, 1920)};
    arrangement = generateAccompaniment(score);
    arrangement.chords.resize(100001, arrangement.chords.front());
    const auto diagnostics = validateAccompaniment(score, arrangement);
    check(accompanimentErrors(diagnostics) && diagnostics.size() <= 2,
          "Oversized arrangement fails once before scanning all conflicting spans");
    score.notes.assign(400, note(1, TicksPerQuarter * 256));
    score.repeats = {{0, score.notes.size(), 2, -1}};
    AccompanimentSettings settings;
    settings.pattern = AccompanimentPattern::Arpeggio;
    arrangement = generateAccompaniment(score, settings);
    check(arrangement.valid(), "A bounded long source remains analyzable");
    const auto plan = buildAccompanimentPlan(score, buildTimeline(score), arrangement);
    check(!plan.valid() && plan.events.empty() &&
              accompanimentDiagnostic(plan.diagnostics, "messages.accompaniment.event_limit"),
          "Repeated expansion exceeds its event budget atomically rather than returning truncated audio");
}

void writtenMeasuresAndMetronome()
{
    using namespace singlilt;
    Score score;
    score.notes = {note(1, 480), note(2, 1440), note(3, 960), note(4, 1920)};
    score.notes[2].measure = 15;
    score.notes[2].pageIndex = 1;
    score.notes[3].measure = 35;
    score.notes[3].pageIndex = 2;
    score.writtenMeasures = {{0, 1920, 0, 4, 4, 0}, {1920, 960, 15, 2, 4, 1}, {2880, 1920, 35, 4, 4, 2}};
    score.repeats = {{2, 4, 2, -1}};
    const auto timeline = buildTimeline(score);
    check(timeline.valid() && timeline.durationTicks == 7680,
          "Written meter changes preserve source durations and repeated playback order");
    const std::vector<std::int64_t> beatPositions{0,    480,  960,  1440, 1920, 2400, 2880, 3360,
                                                  3840, 4320, 4800, 5280, 5760, 6240, 6720, 7200};
    const std::vector<std::int64_t> downbeats{0, 1920, 2880, 4800, 5760};
    check(timeline.metronomeBeats.size() == beatPositions.size(),
          "Each source beat expands exactly once per pass");
    for (std::size_t i = 0; i < beatPositions.size(); ++i)
    {
        check(timeline.metronomeBeats[i].startTick == beatPositions[i], "Expanded beat retains its source offset");
        check(timeline.metronomeBeats[i].downbeat ==
                  (std::find(downbeats.begin(), downbeats.end(), beatPositions[i]) != downbeats.end()),
              "Downbeats follow the local 4/4 and 2/4 written measure boundaries on every pass");
    }
    const auto ranges = sourceMeasureRanges(score);
    check(ranges.size() == 3 && ranges[0].measure == 0 && ranges[1].measure == 15 && ranges[2].measure == 35 &&
              ranges[1].startTick == 1920 && ranges[1].endTick == 2880,
          "Actual written labels and the short 2/4 span survive range extraction without fixed-meter padding");
    auto invalid = score;
    invalid.writtenMeasures[1].startTick = 1919;
    check(!buildTimeline(invalid).valid(), "Overlapping written measure spans are rejected");
    invalid = score;
    invalid.writtenMeasures.back().durationTicks -= 1;
    check(!buildTimeline(invalid).valid(), "Written measures must cover the complete source timeline");
    invalid = score;
    invalid.notes[2].pageIndex = 0;
    check(!buildTimeline(invalid).valid(), "A guide note cannot silently move to a different physical page");
    invalid = score;
    invalid.writtenMeasures[1].beatUnit = 3;
    check(!buildTimeline(invalid).valid(), "A malformed local meter is rejected");

    Score compound;
    compound.beatsPerBar = 6;
    compound.beatUnit = 8;
    compound.notes = {note(1, 1440)};
    compound.writtenMeasures = {{0, 1440, 0, 6, 8, 0}};
    const auto compoundTimeline = buildTimeline(compound);
    check(compoundTimeline.valid() && compoundTimeline.metronomeBeats.size() == 2 &&
              compoundTimeline.metronomeBeats[1].startTick == 720,
          "Written compound meter pulses on dotted quarters");
    Score pickup;
    pickup.notes = {note(1, 480), note(2, 1920)};
    pickup.notes[1].measure = 1;
    pickup.writtenMeasures = {{0, 480, 0, 4, 4, 0}, {480, 1920, 1, 4, 4, 0}};
    const auto pickupTimeline = buildTimeline(pickup);
    check(pickupTimeline.valid() && !pickupTimeline.metronomeBeats[0].downbeat &&
              pickupTimeline.metronomeBeats[1].startTick == 480 && pickupTimeline.metronomeBeats[1].downbeat,
          "A short initial pickup does not become a false strong downbeat");
    pickup.writtenMeasures.clear();
    check(buildTimeline(pickup).metronomeBeats.empty(),
          "Legacy scores keep the existing audio metronome fallback");
    pickup.pickupTicks = 480;
    const auto authored = buildTimeline(pickup);
    check(authored.valid() && authored.metronomeBeats.size() == 5 && !authored.metronomeBeats[0].downbeat &&
              authored.metronomeBeats[1].startTick == 480 && authored.metronomeBeats[1].downbeat &&
              !authored.metronomeBeats.back().downbeat,
          "The first authored downbeat follows the pickup");
    pickup.pickupTicks = 240;
    pickup.notes.front().durationTicks = 240;
    const auto shortOpening = compositionTimeline(pickup, {{{1, "Lead", pickup.notes}}, 2});
    check(shortOpening.valid() && shortOpening.metronomeBeats.size() == 5 &&
              !shortOpening.metronomeBeats.front().downbeat && shortOpening.metronomeBeats[1].startTick == 240 &&
              shortOpening.metronomeBeats[1].downbeat,
          "A fractional pickup resets the metronome grid for composition playback");
}

} // namespace

namespace
{
void outputGainAndLimiter()
{
    using singlilt::OutputLevel;
    OutputLevel level;
    float quiet[]{0.1f, -0.05f, 0.2f, -0.1f};
    check(level.process(quiet, quiet + 1, 2, 2, true), "Finite sampled output can be enhanced");
    check(std::abs(quiet[0] - 0.1f * OutputLevel::EnhancedGain) < 1e-6f &&
              std::abs(quiet[1] / quiet[0] + 0.5f) < 1e-6f,
          "+6 dB scales quiet samples without changing stereo balance");
    float loud[]{2.0f, -1.0f};
    check(level.process(loud, loud + 1, 1, 2, true) && std::abs(loud[0] - OutputLevel::PeakCeiling) < 1e-6f &&
              std::abs(loud[1] / loud[0] + 0.5f) < 1e-6f,
          "Dense peaks are stereo-linked and stay below PCM saturation");
    float plain[]{0.1f, -0.2f};
    check(level.process(plain, plain + 1, 1, 2, false) && plain[0] == 0.1f && plain[1] == -0.2f,
          "Disabling enhancement preserves the legacy output exactly");
    std::vector<float> whole(9600), split;
    for (std::size_t i = 0; i < whole.size(); i += 2)
    {
        whole[i] = i == 0 ? 2.0f : 0.1f;
        whole[i + 1] = whole[i] * -0.5f;
    }
    split = whole;
    OutputLevel contiguous, chunked;
    check(contiguous.process(whole.data(), whole.data() + 1, 4800, 2, true) &&
              chunked.process(split.data(), split.data() + 1, 17, 2, true) &&
              chunked.process(split.data() + 34, split.data() + 35, 4783, 2, true) && whole == split,
          "Limiter state is independent of audio-driver buffer boundaries");
    check(whole.back() < whole[3], "Limiter releases gradually after a loud peak");
    float left[]{0.1f, 0.2f}, right[]{-0.05f, -0.1f};
    level.reset();
    check(level.process(left, right, 2, 1, true) && left[1] == 0.2f * OutputLevel::EnhancedGain,
          "Realtime planar buffers use the same gain as offline interleaved buffers");
    float invalid[]{std::numeric_limits<float>::infinity(), 0.1f};
    check(!level.process(invalid, invalid + 1, 1, 2, true) && invalid[0] == 0 && invalid[1] == 0,
          "Non-finite input reports failure without sending non-finite audio");
    float mixed[]{std::numeric_limits<float>::quiet_NaN(), 0.1f, 0.2f, -0.1f};
    check(!level.process(mixed, mixed + 1, 2, 2, true) && mixed[0] == 0 && mixed[1] == 0 &&
              mixed[2] == 0.2f * OutputLevel::EnhancedGain && mixed[3] == -0.1f * OutputLevel::EnhancedGain,
          "Invalid stereo frames are muted without discarding valid frames in the same buffer");
    float recovered[]{0.1f, -0.05f};
    check(level.process(recovered, recovered + 1, 1, 2, true) &&
              recovered[0] == 0.1f * OutputLevel::EnhancedGain &&
              recovered[1] == -0.05f * OutputLevel::EnhancedGain,
          "Sampled output resumes normally in the buffer after a non-finite frame");
    float plainInvalid[]{std::numeric_limits<float>::infinity(), 0.1f, 0.2f, -0.1f};
    check(!level.process(plainInvalid, plainInvalid + 1, 2, 2, false) && plainInvalid[0] == 0 &&
              plainInvalid[1] == 0 && plainInvalid[2] == 0.2f && plainInvalid[3] == -0.1f,
          "Disabling enhancement still mutes invalid frames and preserves finite samples exactly");
    float extreme[]{std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    check(level.process(extreme, extreme + 1, 1, 2, true) && std::isfinite(extreme[0]) &&
              std::abs(extreme[0]) <= OutputLevel::PeakCeiling + 1e-6f,
          "Extreme finite samples do not overflow during enhancement");
    float silent[]{0.0f, 0.0f};
    check(level.process(silent, silent + 1, 1, 2, true) && silent[0] == 0 && silent[1] == 0,
          "Muted output remains silent");
}
} // namespace

int main()
{
    const std::vector<std::pair<const char *, void (*)()>> tests{
        {"sampled output gain and peak limiter", outputGainAndLimiter},
        {"braced numbered performance", numberedPerformanceTests},
        {"continuous singing pitch", singingPitchTests},
        {"singing assessment", singingAssessmentTests},
        {"ear-training generation", earTrainingTests},
        {"pitch and transposition", pitchAndTransposition},
        {"durations and compound meter", durationsAndMeter},
        {"repeats and endings", repeatsAndEndings},
        {"numbered range edits", numberedRangeEdits},
        {"repeat occurrences", repeatOccurrences},
        {"aligned voice chord", alignedVoiceChord},
        {"transposed speed bounds", transposedSpeedBounds},
        {"ties", ties},
        {"validation", validation},
        {"numbered editor structure", numberedEditing},
        {"numbered whole-measure rests", numberedMeasureRests},
        {"numbered rests and repeat boundaries", numberedRestRepeats},
        {"numbered deletion tie regression", numberedDeletionTies},
        {"structured numbered performance", structuredNumberedPerformance},
        {"numbered voices and sounding marks", numberedComposition},
        {"piano take melody", pianoTakeMelody},
        {"piano take chords", pianoTakeChords},
        {"piano take pitch range", pianoTakePitchRange},
        {"piano take rhythm", pianoTakeRhythm},
        {"piano take rounding and limits", pianoTakeRoundingAndLimits},
        {"piano live held notes", pianoHeldNotes},
        {"piano hand routing", pianoHandRouting},
        {"piano hand insertion", pianoHandInsertion},
        {"piano insertion across voices", pianoInsertVoices},
        {"piano insertion timing", pianoInsertTiming},
        {"piano insertion limits", pianoInsertLimits},
        {"seek bounds", seekBounds},
        {"verse lyrics and legacy migration", verseLyricsAndMigration},
        {"repeat verses and boundary seeking", repeatVersesAndSeeking},
        {"verse endings and tail carry", verseEndingsAndCarry},
        {"verse ties and validation", verseTiesAndValidation},
        {"controllable velocity", controllableVelocity},
        {"written measures, pages and expanded metronome", writtenMeasuresAndMetronome},
        {"accompaniment deterministic patterns", accompanimentDeterminismAndPatterns},
        {"accompaniment minor and modulation", accompanimentMinorAndModulation},
        {"accompaniment pickup and meters", accompanimentPickupAndMeters},
        {"accompaniment repeats and continuous source runs", accompanimentRepeatsAndSourceRuns},
        {"accompaniment fingerprint boundaries", accompanimentFingerprintBoundaries},
        {"accompaniment validation and corrections", accompanimentValidationAndUserCorrections},
        {"accompaniment event bounds", accompanimentEventBounds},
    };
    int failed = 0;
    for (const auto &[name, test] : tests)
    {
        try
        {
            test();
            std::cout << "PASS " << name << '\n';
        }
        catch (const std::exception &exception)
        {
            ++failed;
            std::cerr << "FAIL " << name << ": " << exception.what() << '\n';
        }
    }
    std::cout << "Core tests: " << tests.size() - failed << '/' << tests.size() << " passed\n";
    return failed == 0 ? 0 : 1;
}
