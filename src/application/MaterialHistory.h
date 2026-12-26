// Snapshot history and save points for project edits.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once
#include "storage/ProjectStore.h"
#include <QUndoStack>

namespace singlilt
{
struct MaterialSelection
{
    int selected, selectedStaffNote, activeVoice;
    std::int64_t inputTick, loopStart, loopEnd;
    std::uint64_t loopRevision;
};

struct MaterialState
{
    std::vector<Note> notes;
    std::vector<RepeatSection> repeats;
    QStringList warnings;
    std::vector<AudioLyricTiming> lyricTimings;
    int selected = -1;
    std::int64_t loopStart = 0, loopEnd = 0;
    std::uint64_t loopRevision = 0;
    std::optional<Project> staffProject;
    int selectedStaffNote = -1;
    std::optional<Score> numberedScore;
    std::optional<NumberedComposition> numberedComposition;
    int activeVoice = 1;
    std::int64_t inputTick = 0;
};

class MaterialHistory final : public QObject
{
    Q_OBJECT
  public:
    explicit MaterialHistory(Project &project);
    MaterialState snapshot(const MaterialSelection &selection) const;
    void commit(const MaterialState &before, const MaterialSelection &selection, const QString &text,
                bool anchorOnly);
    void reset(bool modified);
    void markSaved()
    {
        stack_.setClean();
    }
    // Practice, mix, instrument and other non-snapshot changes cannot be undone.
    // Invalidate the save point so undo cannot report these changes as saved.
    void markNonUndoable()
    {
        stack_.resetClean();
    }
    const QUndoStack &stack() const
    {
        return stack_;
    }
    void undo()
    {
        stack_.undo();
    }
    void redo()
    {
        stack_.redo();
    }

  Q_SIGNALS:
    void aboutToRestore();
    void restored(const MaterialState &state, bool anchorOnly);

  private:
    void restore(const MaterialState &state, bool anchorOnly);
    bool restoreAnchors(const MaterialState &state);
    Project &project_;
    QUndoStack stack_;
};
} // namespace singlilt
