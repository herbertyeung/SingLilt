// Shared-measure, stacked-voice numbered notation with stable hit identities.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT
#include "NotationRenderer.h"
#include "i18n/LanguageManager.h"
#include <QPainter>
#include <QFontMetricsF>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
namespace singlilt
{
namespace
{
std::vector<QString> measureLabels(const std::vector<NumberedMeasureSpan> &measures,
                                   const NumberedComposition &composition)
{
    std::vector<QString> labels(measures.size());
    for (std::size_t i = 0; i < measures.size(); ++i)
    {
        const auto &measure = measures[i];
        const auto *previous = i ? &measures[i - 1] : nullptr;
        QStringList changes;
        if (!previous || previous->beats != measure.beats || previous->unit != measure.unit)
            changes << QString("%1/%2").arg(measure.beats).arg(measure.unit);
        if (!previous || previous->bpm != measure.bpm)
            changes << QString("BPM %1").arg(measure.bpm);
        if (!previous || previous->tonic != measure.tonic)
            changes << trText(qPrintable(QString("ui.key.%1").arg(measure.tonic)));
        for (const auto &repeat : composition.structure.repeats)
        {
            if (measure.id == repeat.first)
                changes << "|:";
            if (repeat.firstEnding && measure.id == repeat.firstEnding)
                changes << "1.";
            if (measure.id == repeat.last)
                changes << QString(":| x%1").arg(repeat.count);
            if (previous && repeat.firstEnding && previous->id == repeat.last)
                changes << "2.";
        }
        labels[i] = changes.join("  ");
    }
    return labels;
}

struct CompositionLayout
{
    std::vector<Score> scores;
    std::vector<NumberedMeasureSpan> measures;
    std::vector<NumberedMeasureGrid> shared;
    std::vector<NumberedVoiceStyle> styles;
    std::vector<std::vector<std::size_t>> systems;
    double height;
};

CompositionLayout measureComposition(const Score &metadata, const NumberedComposition &composition)
{
    validateNumberedComposition(metadata, composition);
    std::vector<Score> scores;
    auto measures = numberedMeasures(metadata, composition);
    const auto *measureLayout = composition.structure.measures.empty() ? nullptr : &measures;
    const int bars = int(measures.size());
    std::vector<NumberedMeasureGrid> shared(std::size_t(bars), NumberedMeasureGrid{});
    std::vector<std::map<std::int64_t, NumberedSpacingPoint>> points(
        static_cast<std::size_t>(bars), std::map<std::int64_t, NumberedSpacingPoint>{});
    // Keep persistent voice IDs and ordering intact. Chord parts move only on the page.
    const auto &voices = composition.voices;
    std::vector<NumberedVoiceStyle> styles(voices.size(), NumberedVoiceStyle::Standard);
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < voices.size(); ++i)
    {
        if (styles[i] == NumberedVoiceStyle::ChordPart)
            continue;
        order.push_back(i);
        if (voices[i].hand == PianoHand::Unspecified)
            continue;
        for (std::size_t j = i + 1; j < voices.size(); ++j)
            if (voices[j].hand == voices[i].hand)
            {
                styles[i] = NumberedVoiceStyle::ChordLead;
                styles[j] = NumberedVoiceStyle::ChordPart;
                order.push_back(j);
            }
    }
    double header = 0;
    std::vector<double> heights;
    std::vector<std::vector<bool>> visible(voices.size(), std::vector<bool>(measures.size()));
    for (std::size_t voice = 0; voice < voices.size(); ++voice)
    {
        auto score = metadata;
        score.notes = voices[voice].notes;
        score.editorMinimumBars = bars;
        auto measured = layoutNumberedScore(score, measureLayout, styles[voice]);
        for (std::size_t i = 0; i < measures.size(); ++i)
        {
            visible[voice][i] = styles[voice] != NumberedVoiceStyle::ChordPart || !measured.grid[i].points.empty();
            for (const auto &point : measured.grid[i].points)
            {
                auto &merged = points[i][point.tick];
                merged.tick = point.tick;
                merged.left = std::max(merged.left, point.left);
                merged.right = std::max(merged.right, point.right);
            }
        }
        if (scores.empty())
            header = measured.systems.front().top();
        heights.push_back(measured.systems.front().height());
        scores.push_back(std::move(score));
    }
    for (int i = 0; i < bars; ++i)
    {
        auto &grid = shared[std::size_t(i)];
        double required = 40;
        for (const auto &[tick, point] : points[std::size_t(i)])
            required += point.left + point.right;
        grid.width = std::max(285.0, required);
        if (grid.width > 1308)
            throw std::runtime_error("messages.audio_import.notation_too_large");
        double used = 20;
        for (const auto &[tick, point] : points[std::size_t(i)])
        {
            auto positioned = point;
            positioned.position =
                used + point.left + (grid.width - required) * double(tick) / (measures[i].end - measures[i].start);
            grid.points.push_back(positioned);
            used += point.left + point.right;
        }
    }
    double height = header + 100;
    std::vector<std::vector<std::size_t>> systems;
    for (std::size_t first = 0; first < shared.size();)
    {
        std::size_t end = first + 1;
        double width = shared[first].width;
        while (end < shared.size() && end - first < 4 && width + shared[end].width <= 1308)
            width += shared[end++].width;
        auto &system = systems.emplace_back();
        for (const auto voice : order)
        {
            const auto &content = visible[voice];
            if (std::find(content.begin() + first, content.begin() + end, true) == content.begin() + end)
                continue;
            system.push_back(voice);
            height += heights[voice] + (styles[voice] == NumberedVoiceStyle::ChordPart ? 0 : 12);
        }
        first = end;
    }
    if (height > 16000)
        throw std::runtime_error("messages.audio_import.notation_too_large");
    for (double voiceHeight : heights)
        numberedScoreImageHeight(header + systems.size() * voiceHeight);
    return {std::move(scores), std::move(measures), std::move(shared),
            std::move(styles), std::move(systems),  height};
}
} // namespace

void validateNumberedCompositionLayout(const Score &metadata, const NumberedComposition &composition)
{
    measureComposition(metadata, composition);
}

QImage renderNumberedComposition(Score &metadata, NumberedComposition &composition, int activeVoice,
                                 NumberedScoreLayout &layout)
{
    const auto activeHand = numberedVoice(composition, activeVoice).hand;
    auto [scores, measures, shared, styles, systems, totalHeight] = measureComposition(metadata, composition);
    const bool structured = !composition.structure.measures.empty();
    const auto *measureLayout = structured ? &measures : nullptr;
    const auto labels = structured ? measureLabels(measures, composition) : std::vector<QString>{};
    std::vector<NumberedScoreLayout> layouts(scores.size());
    std::vector<QImage> images;
    for (std::size_t i = 0; i < scores.size(); ++i)
        images.push_back(renderNumberedScore(scores[i], &layouts[i], &shared, measureLayout,
                                             structured && i == 0 ? &labels : nullptr, styles[i]));
    const int header = int(layouts.front().systems.front().top());
    recordNumberedRasterization();
    QImage result(1440, std::max(1900, int(std::ceil(totalHeight))), QImage::Format_RGB32);
    if (result.isNull())
        throw std::runtime_error("messages.audio_import.notation_layout_failed");
    result.fill(Qt::white);
    QPainter painter(&result);
    painter.drawImage(QPointF(0, 0), images.front(), QRectF(0, 0, 1440, header));
    QFont font("Microsoft YaHei UI");
    font.setPixelSize(16);
    painter.setFont(font);
    NumberedScoreLayout combined;
    double y = header;
    for (std::size_t row = 0; row < systems.size(); ++row)
    {
        const double systemTop = y;
        for (const auto voice : systems[row])
        {
            const bool chordPart = styles[voice] == NumberedVoiceStyle::ChordPart;
            if (!chordPart && y != systemTop)
                y += 12;
            const auto source = layouts[voice].systems[row];
            const double offset = y - source.top();
            painter.drawImage(QPointF(0, y), images[voice], source);
            const auto &part = composition.voices[voice];
            const int id = part.id;
            if (!chordPart)
            {
                const auto name = part.hand == PianoHand::Right  ? trText("ui.piano.right_hand")
                                  : part.hand == PianoHand::Left ? trText("ui.piano.left_hand")
                                                                 : QString::fromStdString(part.name);
                painter.setPen(QColor("#526477"));
                combined.voiceLabels.push_back({QRectF(3, y + 4, 60, 26), id});
                painter.drawText(QRectF(3, y + 4, 60, 26), Qt::AlignLeft,
                                 QFontMetricsF(font).elidedText(name, Qt::ElideRight, 60));
            }
            for (std::size_t note = 0; note < scores[voice].notes.size(); ++note)
            {
                auto &entry = scores[voice].notes[note];
                if (entry.line != int(row) || !entry.hasImageAnchor)
                    continue;
                entry.source.y += offset;
                combined.notes.push_back(
                    {QRectF(entry.source.x, entry.source.y, entry.source.width, entry.source.height), id,
                     int(note)});
            }
            for (auto slot : layouts[voice].slots)
                if (source.contains(slot.bounds.center()))
                {
                    slot.bounds.translate(0, offset);
                    slot.voiceId = id;
                    combined.slots.push_back(slot);
                }
            if (!chordPart &&
                (id == activeVoice || (part.hand != PianoHand::Unspecified && part.hand == activeHand)))
                for (auto measure : layouts[voice].measures)
                    if (source.contains(measure.center()))
                    {
                        measure.translate(0, offset);
                        combined.measures.push_back(measure);
                    }
            y += source.height();
        }
        y += 12;
        combined.systems.emplace_back(0, systemTop, result.width(), y - systemTop);
    }
    combined.addBars = QRectF(66, y + 12, 1308, 48);
    painter.end();
    for (std::size_t i = 0; i < scores.size(); ++i)
        composition.voices[i].notes = std::move(scores[i].notes);
    metadata.notes = numberedVoice(composition, activeVoice).notes;
    layout = std::move(combined);
    return result;
}
} // namespace singlilt
