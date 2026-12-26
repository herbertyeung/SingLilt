// Score types, pitch conversion, and musical-range validation.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace singlilt
{

inline constexpr int TicksPerQuarter = 480;
inline constexpr double NumberedReviewThreshold = 0.75;
inline constexpr std::size_t MaximumScoreNotes = 100000;
inline constexpr double MinimumScoreBpm = 1.0;
inline constexpr double MaximumScoreBpm = 1000.0;
inline constexpr int MaximumNoteDurationTicks = TicksPerQuarter * 256;
inline constexpr int MaximumBeatsPerBar = 64;
inline constexpr int MaximumBeatUnit = 128;

struct SourceRect
{
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    bool operator==(const SourceRect &) const = default;
};

struct StaffSpelling
{
    char step = 'C';
    int alter = 0;
    int octave = 4;
    bool operator==(const StaffSpelling &) const = default;
};

struct WrittenMeasure
{
    std::int64_t startTick = 0;
    std::int64_t durationTicks = TicksPerQuarter * 4;
    int number = 0;
    int beatsPerBar = 4;
    int beatUnit = 4;
    int pageIndex = 0;
    bool operator==(const WrittenMeasure &) const = default;
};

struct KeyChange
{
    std::int64_t startTick = 0;
    int tonic = 0;
    int sourceNoteIndex = -1; // A guide-note onset, or -1 for an independently timed part.
    bool operator==(const KeyChange &) const = default;
};

inline bool needsReview(std::optional<double> confidence)
{
    return confidence.value_or(1.0) < NumberedReviewThreshold;
}

struct Note
{
    int id = 0;
    int degree = 1; // 0 is a rest, 1..7 are scale degrees.
    int octave = 0; // 0 places degree 1 at MIDI C4 (60), before key changes.
    int accidental = 0;
    int durationTicks = TicksPerQuarter;
    SourceRect source;
    int measure = 0;
    int line = 0;
    std::string lyric;
    std::optional<double> confidence;
    int keyOverride = -1; // -1 retains the previous key; 0..11 changes tonic.
    bool tieToNext = false;
    // Explicit verse slots are authoritative, including empty A/B entries.
    // Empty vector uses the legacy lyric string (newline or slash separated).
    std::vector<std::string> verseLyrics;
    // Preserve enharmonic spelling when the written pitch still matches the sound.
    std::optional<StaffSpelling> staffSpelling;
    int pageIndex = 0;
    bool hasImageAnchor = true;
    int dynamicLevel = 0; // 0 inherits; 1..6 are pp, p, mp, mf, f, ff.
    bool accent = false;
    bool staccato = false;
    bool openingParenthesis = false;
    bool closingParenthesis = false;
    bool operator==(const Note &) const = default;
};

// Half-open source-note interval. A first ending is played on the first pass
// only; later passes stop at firstEndingNote, then continue at endNote.
// The second ending, when present, starts at endNote in normal source order.
struct RepeatSection
{
    std::size_t firstNote = 0;
    std::size_t endNote = 0;
    int count = 2;
    int firstEndingNote = -1;
    bool operator==(const RepeatSection &) const = default;
};

struct Score
{
    std::string title;
    std::string subtitle;
    std::string lyricist;
    std::string composer;
    // Trailing empty bars are layout, not silent playback events. Zero keeps legacy auto-layout.
    int editorMinimumBars = 0;
    std::string imagePath;
    int tonic = 0;
    double bpm = 90.0; // Quarter notes per minute, including in compound meter.
    int beatsPerBar = 4;
    int beatUnit = 4;
    std::vector<Note> notes;
    std::vector<RepeatSection> repeats;
    std::vector<int> versePrograms{0, 4}; // General MIDI: piano A, electric piano B.
    int baseVelocity = 88;                // User-controlled attack strength, not recognized notation.
    // Written-measure downbeat +8, beat +0, subdivision -4; first short pickup +0.
    bool accentBeats = true;
    std::vector<WrittenMeasure> writtenMeasures;
    std::vector<KeyChange> keyChanges;
    int pickupTicks = -1; // Unspecified; zero explicitly uses a full opening bar.
    bool operator==(const Score &) const = default;
};

int midiPitch(const Note &note, int tonic, int transpose = 0);
int ticksPerBar(const Score &score);
int ticksPerBar(const WrittenMeasure &measure);
// Compound meters pulse on a dotted quarter, simple meters on the denominator.
int ticksPerMetronomeBeat(const Score &score);
int ticksPerMetronomeBeat(const WrittenMeasure &measure);
std::vector<std::string> lyricVerses(const Note &note);
// A singleton is shared; a missing/empty slot in multiple verses stays empty.
std::string lyricForVerse(const Note &note, int verseIndex);
// Higher verses retain the final configured instrument; negative index uses A.
int programForVerse(const Score &score, int verseIndex);

} // namespace singlilt
