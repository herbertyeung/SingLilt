// Render only the latest columns of a quantized take, sharing onsets between voices.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT

#include "PianoTakeView.h"
#include "domain/NumberedEditing.h"
#include "i18n/LanguageManager.h"
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QWheelEvent>
#include <algorithm>
#include <array>
#include <iterator>
#include <stdexcept>

namespace singlilt
{
namespace
{
constexpr int HeaderHeight = 45;
constexpr int RowHeight = 68;
constexpr int LeftMargin = 42;
constexpr int ColumnWidth = 44;
} // namespace

PianoTakeView::PianoTakeView(QWidget *parent) : QWidget(parent), scroll_(new QScrollBar(Qt::Vertical, this))
{
    setObjectName("pianoTakeView");
    setAccessibleName(trText("ui.piano.preview"));
    setMinimumHeight(HeaderHeight + RowHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    scroll_->hide();
    connect(scroll_, &QScrollBar::valueChanged, this, [this] { update(); });
}

QSize PianoTakeView::sizeHint() const
{
    return {720, HeaderHeight + 2 * RowHeight};
}

PianoHand PianoTakeView::rowHand(int row) const
{
    return row >= 0 && row < rowCount() ? rows_[std::size_t(row)].hand : PianoHand::Unspecified;
}

int PianoTakeView::rowDepth(int row) const
{
    return row >= 0 && row < rowCount() ? rows_[std::size_t(row)].depth : 0;
}

int PianoTakeView::Symbol::above() const
{
    return 16 + std::max(0, octave) * 4;
}

int PianoTakeView::Symbol::below() const
{
    return 16 + lines * 3 + std::max(0, -octave) * 4;
}

void PianoTakeView::clear()
{
    columns_.clear();
    rows_.clear();
    noteCount_ = voiceCount_ = heldCount_ = 0;
    error_.clear();
    signature_.clear();
    setAccessibleDescription(trText("ui.piano.waiting"));
    updateScrollRange();
    update();
}

void PianoTakeView::setTake(std::span<const PianoRecordedNote> notes, const Score &metadata, int gridTicks,
                            std::int64_t startTick)
{
    if (notes.empty())
    {
        clear();
        return;
    }
    try
    {
        barTicks_ = ticksPerBar(metadata);
        if (barTicks_ <= 0 || startTick < 0 || startTick > std::int64_t(MaximumEditorBars) * barTicks_)
            throw std::invalid_argument("ui.editor.piano_invalid_take");
        beatTicks_ = barTicks_ / metadata.beatsPerBar;
        pickup_ = numberedPickupTicks(metadata);
        std::vector<PianoHeldNote> held;
        const auto take = transcribePianoTake(notes, metadata, gridTicks, &held);
        const int previousRows = rowCount();
        voiceCount_ = int(take.voices.size());
        noteCount_ = int(notes.size());
        heldCount_ = int(held.size());
        error_.clear();
        columns_.clear();
        rows_.clear();
        const auto tonicKey = QString("ui.key.%1").arg(metadata.tonic).toUtf8();
        signature_ = QString("1 = %1    %2/%3    ♩ = %4")
                         .arg(trText(tonicKey.constData()))
                         .arg(metadata.beatsPerBar)
                         .arg(metadata.beatUnit)
                         .arg(metadata.bpm);
        // One entry per simultaneous onset, including each quarter of an extension dash.
        const auto cutoff = startTick + compositionDuration(take) - 64 * TicksPerQuarter;
        for (int lane = 0; lane < voiceCount_; ++lane)
        {
            const auto &voice = take.voices[std::size_t(lane)];
            // The first voice of each hand owns its rests. Extra voices only supply chord tones.
            const auto hand =
                std::find_if(rows_.begin(), rows_.end(), [&](const Row &row)
                             { return voice.hand != PianoHand::Unspecified && row.hand == voice.hand; });
            const bool auxiliary = hand != rows_.end();
            const int row = int(hand - rows_.begin());
            if (!auxiliary)
                rows_.push_back({voice.hand});
            const auto down = std::find_if(held.begin(), held.end(),
                                           [&](const PianoHeldNote &key) { return key.voiceId == voice.id; });
            std::int64_t tick = startTick;
            for (const auto &note : voice.notes)
            {
                const auto end = tick + note.durationTicks;
                if (end <= cutoff || (auxiliary && note.degree == 0))
                {
                    tick = end;
                    continue;
                }
                const auto relative = tick - startTick;
                const bool active = down != held.end() && down->startTick <= relative && relative < down->endTick;
                // A take inserted mid-measure can cross a different barline from a standalone recording.
                while (tick < end)
                {
                    const int room =
                        tick < pickup_ ? pickup_ - int(tick) : barTicks_ - int((tick - pickup_) % barTicks_);
                    const int duration = pianoWrittenDuration(std::min(int(end - tick), room));
                    const bool tie = note.degree != 0 && (tick + duration < end || note.tieToNext);
                    const bool dotted =
                        duration == 720 || duration == 360 || duration == 180 || duration == 90 || duration == 45;
                    const int base = dotted ? duration * 2 / 3 : duration;
                    int lines = 0;
                    for (int ticks = TicksPerQuarter; ticks > base && ticks > 15; ticks /= 2)
                        ++lines;
                    const int quarters = std::max(1, duration / TicksPerQuarter);
                    for (int part = 0; part < quarters; ++part)
                    {
                        const auto onset = tick + part * TicksPerQuarter;
                        if (onset < cutoff)
                            continue;
                        auto &symbols = columns_[onset];
                        if (auxiliary)
                            std::erase_if(symbols, [row](const Symbol &s) { return s.row == row && s.pitch < 0; });
                        symbols.push_back({row, lane, midiPitch(note, metadata.tonic),
                                           part == 0 ? note.degree : -1, note.accidental,
                                           part == 0 ? note.octave : 0, lines, dotted, active,
                                           tie && part == quarters - 1});
                    }
                    tick += duration;
                }
            }
        }
        for (auto &column : columns_)
        {
            auto &symbols = column.second;
            std::sort(symbols.begin(), symbols.end(), [](const Symbol &a, const Symbol &b)
                      { return a.pitch == b.pitch ? a.voice < b.voice : a.pitch > b.pitch; });
            std::array<int, MaximumNumberedVoices> depths{};
            for (const auto &symbol : symbols)
            {
                const auto row = std::size_t(symbol.row);
                rows_[row].depth = std::max(rows_[row].depth, ++depths[row]);
            }
        }
        setAccessibleDescription(trText("ui.piano.preview_count").arg(noteCount_).arg(voiceCount_));
        updateScrollRange();
        if (rowCount() > previousRows)
            scroll_->setValue(scroll_->maximum());
    }
    catch (const std::exception &error)
    {
        clear();
        error_ = localizeMessage(QString::fromUtf8(error.what()));
        setAccessibleDescription(error_);
    }
    update();
}

void PianoTakeView::updateScrollRange()
{
    const int available = height() - HeaderHeight;
    int content = 0;
    for (auto &row : rows_)
    {
        row.height = std::max(48, row.depth * 22);
        content += row.height;
    }
    const int extra = std::max(0, available - content) / std::max(1, rowCount());
    content = 0;
    for (auto &row : rows_)
    {
        row.top = content;
        row.height = std::min(row.height + extra, std::max(RowHeight, row.depth * 40));
        content += row.height;
    }
    if (content < available)
        for (auto &row : rows_)
            row.top += (available - content) / 2;
    scroll_->setRange(0, std::max(0, content - available));
    scroll_->setPageStep(available);
    scroll_->setSingleStep(RowHeight);
    const int scrollWidth = scroll_->sizeHint().width();
    scroll_->setGeometry(width() - scrollWidth, HeaderHeight, scrollWidth, available);
    scroll_->setVisible(scroll_->maximum() > 0);
}

void PianoTakeView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateScrollRange();
}

void PianoTakeView::wheelEvent(QWheelEvent *event)
{
    if (scroll_->isVisible())
    {
        scroll_->setValue(scroll_->value() - event->angleDelta().y() * RowHeight / 120);
        event->accept();
    }
    else
        QWidget::wheelEvent(event);
}

void PianoTakeView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(palette().mid().color());
    painter.setBrush(palette().base());
    painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 7, 7);
    painter.setPen(palette().text().color());
    if (columns_.empty())
    {
        painter.drawText(rect().adjusted(18, 4, -18, -4), Qt::AlignCenter | Qt::TextWordWrap,
                         error_.isEmpty() ? trText("ui.piano.waiting") : error_);
        return;
    }

    const int right = width() - (scroll_->isVisible() ? scroll_->width() : 0) - 10;
    const int visible = std::clamp((right - LeftMargin) / ColumnWidth, 1, int(columns_.size()));
    const auto first = std::prev(columns_.end(), visible);
    const auto bar = [this](std::int64_t tick)
    { return tick < pickup_ ? 1 : 1 + int(pickup_ > 0) + int((tick - pickup_) / barTicks_); };
    const auto start = columns_.rbegin()->first;
    const int offset = start < pickup_ ? int(start) : int((start - pickup_) % barTicks_);
    const auto position =
        trText("ui.piano.preview_position").arg(bar(start)).arg(1.0 + double(offset) / beatTicks_);
    const auto count = trText("ui.piano.preview_count").arg(noteCount_).arg(voiceCount_);
    const QRect heading(12, 4, width() - 24, 22);
    const int countWidth = fontMetrics().horizontalAdvance(count);
    const int positionWidth = fontMetrics().horizontalAdvance(position);
    painter.drawText(heading, Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(position, Qt::ElideRight, heading.width() - countWidth - 10));
    painter.drawText(heading, Qt::AlignRight | Qt::AlignVCenter, count);
    if (heading.width() >
        2 * std::max(positionWidth, countWidth) + fontMetrics().horizontalAdvance(signature_) + 32)
        painter.drawText(heading, Qt::AlignCenter, signature_);

    painter.setBrush(Qt::NoBrush);
    const int y = HeaderHeight - scroll_->value();
    painter.save();
    painter.setClipRect(1, HeaderHeight, right, height() - HeaderHeight - 1);
    for (int index = 0; index < rowCount(); ++index)
    {
        const auto &row = rows_[std::size_t(index)];
        const int top = y + row.top;
        const QString label = row.hand == PianoHand::Right  ? trText("ui.piano.right_hand")
                              : row.hand == PianoHand::Left ? trText("ui.piano.left_hand")
                                                            : QString("V%1").arg(index + 1);
        painter.drawText(QRect(4, top, LeftMargin - 8, row.height), Qt::AlignCenter, label);
    }
    painter.restore();
    std::array<QPointF, MaximumNumberedVoices> next{};
    auto column = columns_.end();
    for (int index = visible - 1; index >= 0; --index)
    {
        --column;
        const int left = LeftMargin + index * ColumnWidth;
        const double x = left + ColumnWidth * .5;
        if (column == first || bar(column->first) != bar(std::prev(column)->first))
        {
            painter.setPen(palette().mid().color());
            painter.drawLine(left, HeaderHeight, left, height() - 6);
            painter.setPen(palette().text().color());
            painter.drawText(QRect(left, 26, ColumnWidth, 19), Qt::AlignCenter,
                             QString::number(bar(column->first)));
        }
        painter.save();
        painter.setClipRect(1, HeaderHeight, right, height() - HeaderHeight - 1);
        // The vertical space includes each note's octave dots and duration lines.
        std::array<int, MaximumNumberedVoices> heights{};
        for (const auto &symbol : column->second)
            heights[std::size_t(symbol.row)] += symbol.above() + symbol.below();
        std::array<int, MaximumNumberedVoices> used{};
        for (const auto &symbol : column->second)
        {
            const auto rowIndex = std::size_t(symbol.row);
            const auto &row = rows_[rowIndex];
            const double scale = std::min(1.0, double(row.height) / heights[rowIndex]);
            const double top = y + row.top + (row.height - heights[rowIndex] * scale) / 2;
            const bool centered = heights[rowIndex] == symbol.above() + symbol.below() &&
                                  2 * std::max(symbol.above(), symbol.below()) <= row.height;
            const double baseline =
                centered ? y + row.top + row.height * .5 : top + (used[rowIndex] + symbol.above()) * scale;
            const QPointF center(x, baseline);
            auto &nextNote = next[std::size_t(symbol.voice)];
            drawSymbol(painter, symbol, center, scale, nextNote);
            nextNote = center - QPointF(5, (symbol.above() - 2) * scale);
            used[rowIndex] += symbol.above() + symbol.below();
        }
        painter.restore();
    }
}

void PianoTakeView::drawSymbol(QPainter &painter, const Symbol &symbol, QPointF center, double scale,
                               QPointF next) const
{
    const QColor blue = palette().base().color().lightness() < 128 ? QColor("#80BDFF") : QColor("#135FC5");
    const auto ink = symbol.held ? blue : palette().text().color();
    painter.save();
    painter.setPen(QPen(ink, 1.5));
    if (symbol.tie && next.x() > center.x())
    {
        const QPointF from = center + QPointF(5, (2 - symbol.above()) * scale);
        QPainterPath arc(from);
        arc.quadTo((from + next) / 2 - QPointF(0, 8 * scale), next);
        painter.drawPath(arc);
    }
    painter.translate(center);
    painter.scale(scale, scale);
    if (symbol.held)
    {
        QColor background = ink;
        background.setAlpha(30);
        painter.fillRect(QRectF(-18, -symbol.above(), 36, symbol.above() + symbol.below()), background);
    }
    if (symbol.degree < 0)
        painter.drawLine(QPointF(-7, 0), QPointF(7, 0));
    else
    {
        QFont number("Times New Roman");
        number.setPixelSize(25);
        number.setBold(true);
        painter.setFont(number);
        painter.drawText(QRectF(-12, -17, 24, 34), Qt::AlignCenter, QString::number(symbol.degree));
        if (symbol.accidental)
        {
            painter.setFont(font());
            painter.drawText(QPointF(-17, -4),
                             QString(std::abs(symbol.accidental), QChar(symbol.accidental > 0 ? 0x266f : 0x266d)));
        }
        for (int line = 0; line < symbol.lines; ++line)
        {
            const double lineY = 11 + line * 3;
            painter.drawLine(QPointF(-8, lineY), QPointF(8, lineY));
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(ink);
        if (symbol.dotted)
            painter.drawEllipse(QPointF(11, 0), 1.8, 1.8);
        for (int i = 0; i < std::abs(symbol.octave); ++i)
        {
            const double dotY = symbol.octave > 0 ? -13 - 4 * i : 13 + 3 * symbol.lines + 4 * i;
            painter.drawEllipse(QPointF(0, dotY), 1.5, 1.5);
        }
    }
    painter.restore();
}
} // namespace singlilt
