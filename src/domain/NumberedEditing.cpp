// Uniform-meter melody structure and bounded note entry.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "NumberedEditing.h"
#include <algorithm>
#include <limits>
#include <numeric>

namespace singlilt
{
std::int64_t numberedDuration(const Score &score)
{
    return std::accumulate(score.notes.begin(), score.notes.end(), std::int64_t{0},
                           [](std::int64_t ticks, const Note &note) { return ticks + note.durationTicks; });
}

int numberedBarCount(const Score &score)
{
    const int ticks = ticksPerBar(score);
    if (ticks <= 0)
        return 0;
    const auto firstBar = numberedPickupTicks(score);
    const auto remaining = std::max<std::int64_t>(0, numberedDuration(score) - firstBar);
    return std::max({1, score.editorMinimumBars, (firstBar > 0 ? 1 : 0) + int((remaining + ticks - 1) / ticks)});
}

int numberedPickupTicks(const Score &score)
{
    return score.writtenMeasures.empty() && score.pickupTicks > 0 && score.pickupTicks < ticksPerBar(score)
               ? score.pickupTicks
               : 0;
}

std::int64_t numberedTickLimit(const Score &score)
{
    const int bar = ticksPerBar(score);
    const int pickup = numberedPickupTicks(score);
    return std::int64_t(MaximumEditorBars - 1) * bar + (pickup ? pickup : bar);
}

int inferredNumberedPickupTicks(const Score &score)
{
    if (score.notes.size() < 2 || !score.writtenMeasures.empty())
        return 0;
    const auto &first = score.notes.front();
    int ticks = 0;
    const auto bar = ticksPerBar(score);
    for (const auto &note : score.notes)
    {
        if (!note.hasImageAnchor || note.source.width <= 0)
            return 0;
        if (note.measure != first.measure)
            return ticks < bar ? ticks : 0;
        ticks += note.durationTicks;
        if (ticks >= bar)
            return 0;
    }
    return 0;
}

void clearNumberedRestTextAndTies(Score &score, std::size_t index)
{
    auto &rest = score.notes[index];
    if (rest.degree != 0)
        return;
    rest.lyric.clear();
    rest.verseLyrics.clear();
    rest.tieToNext = false;
    if (index > 0)
        score.notes[index - 1].tieToNext = false;
}

namespace
{
bool hasUniformMeterAndKey(const Score &score)
{
    return ticksPerBar(score) > 0 && score.writtenMeasures.empty() && score.keyChanges.empty() &&
           std::none_of(score.notes.begin(), score.notes.end(),
                        [](const Note &note) { return note.keyOverride >= 0; });
}
} // namespace

bool canRestructureNumberedScore(const Score &score)
{
    return score.repeats.empty() && hasUniformMeterAndKey(score);
}

bool appendNumberedNote(Score &score, std::int64_t tick, Note note, std::int64_t limit)
{
    const auto end = numberedDuration(score);
    const int barTicks = ticksPerBar(score);
    if (!canRestructureNumberedScore(score) || tick < end || note.durationTicks <= 0 ||
        note.durationTicks > MaximumNoteDurationTicks ||
        tick > (limit ? limit : numberedTickLimit(score)) - note.durationTicks)
        return false;
    const auto gap = tick - end;
    const auto rests = (gap + barTicks - 1) / barTicks;
    if (score.notes.size() + rests + 1 > MaximumScoreNotes)
        return false;
    for (auto remaining = gap; remaining > 0;)
    {
        Note rest;
        rest.degree = 0;
        rest.durationTicks = int(std::min<std::int64_t>(remaining, barTicks));
        rest.hasImageAnchor = false;
        score.notes.push_back(rest);
        remaining -= rest.durationTicks;
    }
    note.hasImageAnchor = false;
    score.notes.push_back(std::move(note));
    return true;
}

bool insertNumberedBar(Score &score, int bar)
{
    const int count = numberedBarCount(score);
    if (!canRestructureNumberedScore(score) || numberedPickupTicks(score) > 0 || bar < 0 || bar > count ||
        count >= MaximumEditorBars)
        return false;
    const int length = ticksPerBar(score);
    if (!insertNumberedTime(score, std::int64_t(bar) * length, length))
        return false;
    score.editorMinimumBars = count + 1;
    return true;
}

bool insertNumberedTime(Score &score, std::int64_t boundary, int length)
{
    std::int64_t tick = 0;
    for (std::size_t i = 0; i < score.notes.size(); ++i)
    {
        const auto end = tick + score.notes[i].durationTicks;
        if (boundary < end)
        {
            const bool split = boundary > tick;
            if (score.notes.size() + (split ? 2 : 1) > MaximumScoreNotes)
                return false;
            if (split)
            {
                auto tail = score.notes[i];
                tail.durationTicks = int(end - boundary);
                tail.lyric.clear();
                tail.verseLyrics.clear();
                tail.keyOverride = -1;
                tail.dynamicLevel = 0;
                tail.accent = false;
                tail.staccato = false;
                tail.openingParenthesis = false;
                score.notes[i].durationTicks = int(boundary - tick);
                score.notes[i].tieToNext = false;
                score.notes[i].closingParenthesis = false;
                ++i;
                score.notes.insert(score.notes.begin() + i, tail);
            }
            Note rest;
            rest.degree = 0;
            rest.durationTicks = length;
            rest.hasImageAnchor = false;
            if (i > 0)
                score.notes[i - 1].tieToNext = false;
            score.notes.insert(score.notes.begin() + i, rest);
            break;
        }
        tick = end;
    }
    return true;
}

bool replaceNumberedBarWithRest(Score &score, int bar)
{
    if (!hasUniformMeterAndKey(score) || numberedPickupTicks(score) > 0 || bar < 0 ||
        bar >= numberedBarCount(score))
        return false;
    const int barTicks = ticksPerBar(score);
    return replaceNumberedTimeWithRest(score, std::int64_t(bar) * barTicks, barTicks);
}

bool replaceNumberedTimeWithRest(Score &score, std::int64_t first, int barTicks)
{
    if (first < 0 || barTicks <= 0 || barTicks > MaximumNoteDurationTicks ||
        first > std::numeric_limits<std::int64_t>::max() - barTicks || !score.keyChanges.empty())
        return false;
    const auto last = first + barTicks;
    Note rest;
    rest.degree = 0;
    rest.durationTicks = barTicks;
    rest.hasImageAnchor = false;
    std::int64_t tick = 0;
    std::size_t lastUnchangedBoundary = 0;
    std::size_t firstShiftedBoundary = score.notes.size() + 1;
    for (std::size_t i = 0; i < score.notes.size(); ++i)
    {
        const auto &note = score.notes[i];
        if (tick >= first && tick < last && note.keyOverride >= 0)
            return false;
        if (tick == first && note.degree == 0 && note.durationTicks == barTicks)
            return true;
        // Keep the inherited dynamic after the replaced, now-silent interval.
        if (tick >= first && tick < last && note.dynamicLevel)
            rest.dynamicLevel = note.dynamicLevel;
        tick += note.durationTicks;
        if (tick <= first)
            lastUnchangedBoundary = i + 1;
        if (tick >= last)
        {
            firstShiftedBoundary = i + 1;
            break;
        }
    }
    if (tick <= first)
    {
        // Padding after the last note cannot affect an existing repeat.
        auto candidate = score;
        candidate.repeats.clear();
        if (!candidate.notes.empty())
            candidate.notes.back().tieToNext = false;
        if (!appendNumberedNote(candidate, first, rest, first + barTicks))
            return false;
        score.notes = std::move(candidate.notes);
        return true;
    }
    std::vector<Note> notes;
    bool inserted = false;
    tick = 0;
    for (const auto &note : score.notes)
    {
        const auto end = tick + note.durationTicks;
        if (end <= first)
        {
            auto prefix = note;
            if (end == first)
                prefix.tieToNext = false;
            notes.push_back(std::move(prefix));
        }
        else
        {
            if (tick < first)
            {
                auto prefix = note;
                prefix.durationTicks = int(first - tick);
                prefix.tieToNext = false;
                notes.push_back(std::move(prefix));
            }
            if (!inserted)
            {
                notes.push_back(rest);
                inserted = true;
            }
            if (tick >= last)
                notes.push_back(note);
            else if (end > last)
            {
                auto suffix = note;
                suffix.durationTicks = int(end - last);
                suffix.lyric.clear();
                suffix.verseLyrics.clear();
                suffix.dynamicLevel = 0;
                suffix.accent = suffix.staccato = false;
                notes.push_back(std::move(suffix));
            }
        }
        tick = end;
    }
    if (notes.size() > MaximumScoreNotes)
        return false;

    // A single rest cannot represent a repeat boundary strictly inside it.
    // Later boundaries keep the same distance from the end, even when a held note splits.
    const auto remapBoundary = [&](std::size_t &index)
    {
        if (index <= lastUnchangedBoundary)
            return true;
        if (index < firstShiftedBoundary || index > score.notes.size())
            return false;
        index = notes.size() - (score.notes.size() - index);
        return true;
    };
    auto repeats = score.repeats;
    for (auto &repeat : repeats)
    {
        if (!remapBoundary(repeat.firstNote) || !remapBoundary(repeat.endNote))
            return false;
        if (repeat.firstEndingNote >= 0)
        {
            std::size_t ending = std::size_t(repeat.firstEndingNote);
            if (!remapBoundary(ending))
                return false;
            repeat.firstEndingNote = int(ending);
        }
    }
    score.repeats = std::move(repeats);
    score.notes = std::move(notes);
    return true;
}

bool removeNumberedBar(Score &score, int bar)
{
    const int count = numberedBarCount(score);
    if (!canRestructureNumberedScore(score) || numberedPickupTicks(score) > 0 || bar < 0 || bar >= count)
        return false;
    const int length = ticksPerBar(score);
    removeNumberedTime(score, std::int64_t(bar) * length, length);
    score.editorMinimumBars = std::max(1, count - 1);
    return true;
}

void removeNumberedTime(Score &score, std::int64_t first, int length)
{
    const auto last = first + length;
    std::vector<Note> retained;
    std::vector<std::size_t> originalIndices;
    std::size_t index = 0;
    std::int64_t tick = 0;
    for (auto note : score.notes)
    {
        const auto end = tick + note.durationTicks;
        const auto overlap = std::max<std::int64_t>(0, std::min(end, last) - std::max(tick, first));
        note.durationTicks -= int(overlap);
        if (tick >= first && tick < last && end > last)
        {
            note.lyric.clear();
            note.verseLyrics.clear();
        }
        if (note.durationTicks > 0)
        {
            retained.push_back(std::move(note));
            originalIndices.push_back(index);
        }
        ++index;
        tick = end;
    }
    for (std::size_t i = 0; i < retained.size(); ++i)
        if (i + 1 == retained.size() || originalIndices[i + 1] != originalIndices[i] + 1)
            retained[i].tieToNext = false;
    score.notes = std::move(retained);
}
} // namespace singlilt
