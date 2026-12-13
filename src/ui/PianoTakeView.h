// A scrolling excerpt of the current piano take.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT
#pragma once

#include "application/PianoTranscription.h"
#include <QWidget>
#include <map>

class QScrollBar;

namespace singlilt
{
class PianoTakeView final : public QWidget
{
  public:
    explicit PianoTakeView(QWidget *parent = nullptr);
    void setTake(std::span<const PianoRecordedNote> notes, const Score &metadata, int gridTicks,
                 std::int64_t startTick = 0);
    void clear();
    int noteCount() const
    {
        return noteCount_;
    }
    int voiceCount() const
    {
        return voiceCount_;
    }
    int rowCount() const
    {
        return int(rows_.size());
    }
    PianoHand rowHand(int row) const;
    int rowDepth(int row) const;
    int heldCount() const
    {
        return heldCount_;
    }
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

  private:
    struct Row
    {
        PianoHand hand;
        int depth = 0;
        int top = 0;
        int height = 0;
    };

    struct Symbol
    {
        int row, voice, pitch;
        int degree; // -1 extends a previous quarter, 0 is a rest.
        int accidental, octave, lines;
        bool dotted, held, tie;

        int above() const;
        int below() const;
    };

    void updateScrollRange();
    void drawSymbol(QPainter &painter, const Symbol &symbol, QPointF center, double scale, QPointF next) const;
    QScrollBar *scroll_ = nullptr;
    std::vector<Row> rows_;
    std::map<std::int64_t, std::vector<Symbol>> columns_;
    int noteCount_ = 0;
    int voiceCount_ = 0;
    int heldCount_ = 0;
    int barTicks_ = 0;
    int beatTicks_ = 0;
    int pickup_ = 0;
    QString signature_;
    QString error_;
};
} // namespace singlilt
