// Quantize piano note starts and holds into authored numbered-notation voices.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "PianoTranscription.h"
#include "NumberedCompositionEditing.h"
#include "domain/NumberedEditing.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace singlilt
{
Note spellPianoPitch(int midi, int tonic)
{
    constexpr std::array scale{0, 2, 4, 5, 7, 9, 11};
    // Match the .jpp pitch bounds, including at the lowest and highest keys.
    for (int accidental : {0, 1, -1, 2, -2})
    {
        for (std::size_t degree = 0; degree < scale.size(); ++degree)
        {
            const int relative = midi - 60 - tonic - scale[degree] - accidental;
            if (relative % 12 == 0 && relative / 12 >= -4 && relative / 12 <= 4)
            {
                Note note;
                note.degree = int(degree) + 1;
                note.octave = relative / 12;
                note.accidental = accidental;
                return note;
            }
        }
    }
    throw std::invalid_argument("ui.editor.piano_invalid_take");
}

int pianoWrittenDuration(int ticks)
{
    // Use fragments the existing renderer can display without a fractional fallback.
    if (ticks == 720)
        return ticks;
    if (ticks >= TicksPerQuarter)
        return (ticks / TicksPerQuarter) * TicksPerQuarter;
    for (int duration : {360, 240, 180, 120, 90, 60, 45, 30})
        if (ticks >= duration)
            return duration;
    return ticks;
}

namespace
{
constexpr double CaptureSampleRate = 48000.0;

struct QuantizedNote
{
    std::uint64_t releaseFrame;
    std::int64_t startTick, endTick;
    int midi;
    bool held;
};

struct PianoLane
{
    PianoHand hand;
    std::vector<QuantizedNote> notes;
};

void appendVoice(NumberedComposition &composition, const NumberedVoice &source)
{
    if (composition.voices.size() >= MaximumNumberedVoices)
        throw std::length_error("ui.editor.piano_too_many_voices");
    addNumberedVoice(composition, source.name);
    composition.voices.back().hand = source.hand;
}

// A previous right-hand chord can already occupy the second voice. Keep its ID and notes
// together when opening the left-hand row in front of it.
void reserveHand(NumberedComposition &composition, const NumberedVoice &source, std::size_t row)
{
    auto &voices = composition.voices;
    const auto found = std::find_if(voices.begin(), voices.end(),
                                    [&](const NumberedVoice &voice) { return voice.hand == source.hand; });
    if (found == voices.end() && row < voices.size() && voices[row].hand == PianoHand::Unspecified)
    {
        voices[row].hand = source.hand;
        return;
    }
    const auto index = std::size_t(found - voices.begin());
    if (found == voices.end())
        appendVoice(composition, source);
    if (index > row)
        std::rotate(voices.begin() + row, voices.begin() + index, voices.begin() + index + 1);
}

void writeSpan(NumberedVoice &voice, Note note, std::int64_t &tick, std::int64_t end, int barTicks,
               std::size_t &totalNotes, int pickup = 0)
{
    note.hasImageAnchor = false;
    note.source = {};
    const bool continues = note.tieToNext;
    while (tick < end)
    {
        if (totalNotes >= MaximumScoreNotes)
            throw std::length_error("ui.editor.piano_take_too_long");
        const int spaceInBar = tick < pickup ? pickup - int(tick) : barTicks - int((tick - pickup) % barTicks);
        note.durationTicks = pianoWrittenDuration(int(std::min<std::int64_t>(end - tick, spaceInBar)));
        tick += note.durationTicks;
        note.tieToNext = note.degree != 0 && (tick < end || continues);
        voice.notes.push_back(note);
        ++totalNotes;
    }
}

void insertLane(const Score &metadata, NumberedVoice &voice, std::span<const Note> lane, std::int64_t tick,
                int length, std::size_t &totalNotes)
{
    // Use the editor's split rules for lyrics, ties and attack markings at the insertion point.
    Score track;
    track.notes = std::move(voice.notes);
    if (!insertNumberedTime(track, tick, length))
        throw std::length_error("ui.editor.piano_take_too_long");
    std::int64_t cursor = 0;
    auto boundary = track.notes.begin();
    while (boundary != track.notes.end() && cursor < tick)
    {
        cursor += boundary->durationTicks;
        ++boundary;
    }
    // The editor inserts a placeholder only when there is music after the cursor.
    if (boundary != track.notes.end())
        boundary = track.notes.erase(boundary);
    if (boundary != track.notes.begin())
        (boundary - 1)->tieToNext = false;
    totalNotes += track.notes.size();

    const int barTicks = ticksPerBar(metadata);
    const int pickup = numberedPickupTicks(metadata);
    Note rest;
    rest.degree = 0;
    NumberedVoice inserted;
    writeSpan(inserted, rest, cursor, tick, barTicks, totalNotes, pickup);
    for (const auto &note : lane)
        writeSpan(inserted, note, cursor, cursor + note.durationTicks, barTicks, totalNotes, pickup);
    writeSpan(inserted, rest, cursor, tick + length, barTicks, totalNotes, pickup);
    inserted.notes.back().tieToNext = false;
    track.notes.insert(boundary, inserted.notes.begin(), inserted.notes.end());
    voice.notes = std::move(track.notes);
}
} // namespace

NumberedComposition transcribePianoTake(std::span<const PianoRecordedNote> notes, const Score &metadata,
                                        int gridTicks, std::vector<PianoHeldNote> *held)
{
    if (held)
        held->clear();
    constexpr std::array grids{15, 30, 60, 120, 240, 480};
    const int barTicks = ticksPerBar(metadata);
    if (notes.empty() || barTicks == 0 || metadata.editorMinimumBars < 0 || metadata.tonic < 0 ||
        metadata.tonic > 11 || !std::isfinite(metadata.bpm) || metadata.bpm < MinimumScoreBpm ||
        metadata.bpm > MaximumScoreBpm || std::find(grids.begin(), grids.end(), gridTicks) == grids.end())
        throw std::invalid_argument("ui.editor.piano_invalid_take");
    if (notes.size() > MaximumScoreNotes || metadata.editorMinimumBars > MaximumEditorBars)
        throw std::length_error("ui.editor.piano_take_too_long");

    std::vector<PianoRecordedNote> ordered(notes.begin(), notes.end());
    for (const auto &note : ordered)
        if (note.midi < 0 || note.midi > 127 || note.endFrame < note.startFrame)
            throw std::invalid_argument("ui.editor.piano_invalid_take");
    const auto firstFrame = std::ranges::min_element(ordered, {}, &PianoRecordedNote::startFrame)->startFrame;
    const int pickup = numberedPickupTicks(metadata);
    const auto tickLimit = std::int64_t(MaximumEditorBars - 1) * barTicks + (pickup ? pickup : barTicks);
    const double framesPerGrid = CaptureSampleRate * 60.0 * gridTicks / (metadata.bpm * TicksPerQuarter);
    const auto quantize = [gridTicks, tickLimit, framesPerGrid](std::uint64_t frames)
    {
        const double gridSteps = std::round(double(frames) / framesPerGrid);
        if (gridSteps > double(tickLimit / gridTicks))
            throw std::length_error("ui.editor.piano_take_too_long");
        return std::int64_t(gridSteps) * gridTicks;
    };

    const bool split = std::any_of(ordered.begin(), ordered.end(),
                                   [](const auto &note) { return note.hand != PianoHand::Unspecified; });
    // Match the preview's top-to-bottom ordering for chord tones on the same grid line.
    std::ranges::sort(ordered, {},
                      [&](const PianoRecordedNote &note)
                      {
                          const auto onset =
                              split ? std::uint64_t(quantize(note.startFrame - firstFrame)) : note.startFrame;
                          return std::tuple{onset, -note.midi, note.startFrame, note.endFrame, note.held};
                      });
    std::vector<PianoLane> lanes;
    if (split)
    {
        lanes.push_back({PianoHand::Right, {}});
        if (std::any_of(ordered.begin(), ordered.end(),
                        [](const auto &note) { return note.hand == PianoHand::Left; }))
            lanes.push_back({PianoHand::Left, {}});
    }
    for (const auto &note : ordered)
    {
        const auto start = quantize(note.startFrame - firstFrame);
        const auto length = std::max<std::int64_t>(gridTicks, quantize(note.endFrame - note.startFrame));
        if (start + length > tickLimit)
            throw std::length_error("ui.editor.piano_take_too_long");

        const auto hand = split && note.hand == PianoHand::Unspecified ? PianoHand::Right : note.hand;
        auto lane = std::find_if(lanes.begin(), lanes.end(),
                                 [&](const PianoLane &candidate)
                                 {
                                     if (candidate.hand != hand)
                                         return false;
                                     if (candidate.notes.empty())
                                         return true;
                                     const auto &previous = candidate.notes.back();
                                     // Fingers may overlap slightly even when the quantized notes are consecutive.
                                     return !previous.held && previous.startTick < start &&
                                            (previous.releaseFrame <= note.startFrame ||
                                             (split && previous.endTick <= start));
                                 });
        if (lane == lanes.end())
        {
            if (lanes.size() == MaximumNumberedVoices)
                throw std::length_error("ui.editor.piano_too_many_voices");
            lanes.push_back({hand, {}});
            lane = std::prev(lanes.end());
        }
        if (!lane->notes.empty())
            lane->notes.back().endTick = std::min(lane->notes.back().endTick, start);
        lane->notes.push_back({note.endFrame, start, start + length, note.midi, note.held});
    }

    NumberedComposition composition;
    std::size_t totalNotes = 0;
    for (const auto &lane : lanes)
    {
        const int voiceId = int(composition.voices.size()) + 1;
        auto &voice = composition.voices.emplace_back(
            NumberedVoice{voiceId, "Piano " + std::to_string(voiceId), {}, lane.hand});
        std::int64_t tick = 0;
        Note rest;
        rest.degree = 0;
        for (const auto &note : lane.notes)
        {
            writeSpan(voice, rest, tick, note.startTick, barTicks, totalNotes, pickup);
            writeSpan(voice, spellPianoPitch(note.midi, metadata.tonic), tick, note.endTick, barTicks, totalNotes,
                      pickup);
            if (held && note.held)
                held->push_back({voiceId, note.startTick, note.endTick, note.midi});
        }
    }
    composition.nextId = int(composition.voices.size()) + 1;
    return composition;
}

bool canInsertPianoTake(const Score &metadata, const NumberedComposition &original)
{
    if (!canRestructureNumberedScore(metadata) || !original.structure.measures.empty() ||
        !original.structure.repeats.empty() || original.voices.empty() ||
        metadata.pickupTicks >= ticksPerBar(metadata))
        return false;
    for (const auto &voice : original.voices)
        for (const auto &note : voice.notes)
            if (note.keyOverride >= 0)
                return false;
    return true;
}

NumberedComposition insertPianoTake(const Score &metadata, const NumberedComposition &original, int activeVoiceId,
                                    std::int64_t tick, const NumberedComposition &take)
{
    if (tick < 0 || take.voices.empty() || compositionDuration(take) <= 0)
        throw std::invalid_argument("ui.editor.piano_invalid_take");
    if (!canInsertPianoTake(metadata, original) || !canInsertPianoTake(metadata, take))
        throw std::invalid_argument("ui.editor.structure_unavailable");

    const auto barTicks = ticksPerBar(metadata);
    const auto pickup = numberedPickupTicks(metadata);
    const auto limit = std::int64_t(MaximumEditorBars - 1) * barTicks + (pickup ? pickup : barTicks);
    const auto length = compositionDuration(take);
    if (metadata.editorMinimumBars > MaximumEditorBars ||
        std::max(tick, compositionDuration(original)) > limit - length)
        throw std::length_error("ui.editor.piano_take_too_long");
    validateNumberedComposition(metadata, original);
    validateNumberedComposition(metadata, take);
    numberedVoice(original, activeVoiceId);

    auto result = original;
    const bool split = take.voices.front().hand != PianoHand::Unspecified;
    if (split)
    {
        reserveHand(result, take.voices.front(), 0);
        if (take.voices.size() > 1 && take.voices[1].hand == PianoHand::Left)
            reserveHand(result, take.voices[1], 1);
    }
    std::array<const NumberedVoice *, MaximumNumberedVoices> assigned{};
    for (const auto &source : take.voices)
    {
        std::size_t row = 0;
        for (; row < result.voices.size(); ++row)
        {
            const auto &destination = result.voices[row];
            const bool matches = split ? destination.hand == source.hand : destination.id == activeVoiceId;
            if (matches && !assigned[row])
                break;
        }
        if (row == result.voices.size())
            appendVoice(result, source);
        assigned[row] = &source;
    }
    std::size_t totalNotes = 0;
    for (std::size_t i = 0; i < result.voices.size(); ++i)
    {
        std::span<const Note> notes;
        if (assigned[i])
            notes = assigned[i]->notes;
        insertLane(metadata, result.voices[i], notes, tick, int(length), totalNotes);
    }
    return result;
}
} // namespace singlilt
