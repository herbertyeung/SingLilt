// Snapshot history and save points for project edits.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "MaterialHistory.h"
#include <QUndoCommand>
#include <functional>

namespace singlilt
{
namespace
{
class MaterialEdit final : public QUndoCommand
{
  public:
    MaterialEdit(const QString &text, std::function<void()> undo, std::function<void()> redo)
        : QUndoCommand(text), undo_(std::move(undo)), redo_(std::move(redo))
    {
    }
    void undo() override
    {
        undo_();
    }
    void redo() override
    {
        // The material was already applied by the editor before push().
        if (firstRedo_)
            firstRedo_ = false;
        else
            redo_();
    }

  private:
    std::function<void()> undo_, redo_;
    bool firstRedo_ = true;
};
} // namespace

MaterialHistory::MaterialHistory(Project &project) : project_(project)
{
    stack_.setUndoLimit(100);
}

void MaterialHistory::reset(bool modified)
{
    stack_.clear();
    if (modified)
        markNonUndoable();
    else
        markSaved();
}

MaterialState MaterialHistory::snapshot(const MaterialSelection &selection) const
{
    MaterialState state{
        project_.score.notes,
        project_.score.repeats,
        project_.warnings,
        project_.audioSource ? project_.audioSource->lyricTimings : std::vector<AudioLyricTiming>{},
        selection.selected,
        selection.loopStart,
        selection.loopEnd,
        selection.loopRevision};
    if (project_.staffPerformance)
        state.staffProject = project_;
    state.selectedStaffNote = selection.selectedStaffNote;
    state.numberedComposition = project_.numberedComposition;
    state.activeVoice = selection.activeVoice;
    state.inputTick = selection.inputTick;
    return state;
}

void MaterialHistory::commit(const MaterialState &before, const MaterialSelection &selection, const QString &text,
                             bool anchorOnly)
{
    if (project_.numberedComposition)
        numberedVoice(*project_.numberedComposition, selection.activeVoice).notes = project_.score.notes;
    auto after = snapshot(selection);
    if (before.numberedScore)
        after.numberedScore = project_.score;
    stack_.push(new MaterialEdit(
        text, [this, before, anchorOnly] { restore(before, anchorOnly); },
        [this, after = std::move(after), anchorOnly] { restore(after, anchorOnly); }));
}

bool MaterialHistory::restoreAnchors(const MaterialState &state)
{
    if (!state.staffProject || !state.staffProject->staffPerformance || !project_.staffPerformance ||
        state.notes.size() != project_.score.notes.size() ||
        state.staffProject->staffPerformance->notes.size() != project_.staffPerformance->notes.size())
        return false;
    // Anchor undo leaves later instrument, tempo and playback choices intact.
    for (std::size_t index = 0; index < state.notes.size(); ++index)
    {
        project_.score.notes[index].source = state.notes[index].source;
        project_.score.notes[index].hasImageAnchor = state.notes[index].hasImageAnchor;
    }
    for (std::size_t index = 0; index < project_.staffPerformance->notes.size(); ++index)
    {
        const auto &stored = state.staffProject->staffPerformance->notes[index];
        project_.staffPerformance->notes[index].source = stored.source;
        project_.staffPerformance->notes[index].hasImageAnchor = stored.hasImageAnchor;
    }
    for (const auto *key : {"manualImageAnchors", "staffVisualEdits"})
        if (state.staffProject->processing.contains(key))
            project_.processing.insert(key, state.staffProject->processing.value(key));
        else
            project_.processing.remove(key);
    return true;
}

void MaterialHistory::restore(const MaterialState &state, bool anchorOnly)
{
    if (anchorOnly && restoreAnchors(state))
    {
        Q_EMIT restored(state, true);
        return;
    }
    Q_EMIT aboutToRestore();
    if (state.staffProject)
    {
        auto restored = *state.staffProject;
        // A later instrument/tempo/mix choice is not part of the note correction.
        restored.score.bpm = project_.score.bpm;
        restored.practiceMix = project_.practiceMix;
        restored.practiceSettings = project_.practiceSettings;
        if (restored.staffPerformance && project_.staffPerformance)
        {
            restored.staffPerformance->primaryProgram = project_.staffPerformance->primaryProgram;
            restored.staffPerformance->otherProgram = project_.staffPerformance->otherProgram;
        }
        for (const auto *key : {"tempoNeedsConfirmation", "tempoSource", "confirmedQuarterBpm"})
            if (project_.processing.contains(key))
                restored.processing.insert(key, project_.processing.value(key));
            else
                restored.processing.remove(key);
        project_ = std::move(restored);
    }
    project_.numberedComposition = state.numberedComposition;
    if (state.numberedScore)
    {
        // Instrument and dynamics controls are independent of notation undo.
        auto restored = *state.numberedScore;
        restored.versePrograms = project_.score.versePrograms;
        restored.baseVelocity = project_.score.baseVelocity;
        restored.accentBeats = project_.score.accentBeats;
        project_.score = std::move(restored);
    }
    else
    {
        project_.score.notes = state.notes;
        project_.score.repeats = state.repeats;
    }
    project_.warnings = state.warnings;
    if (project_.audioSource)
        project_.audioSource->lyricTimings = state.lyricTimings;
    Q_EMIT restored(state, false);
}
} // namespace singlilt
