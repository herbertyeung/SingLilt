// Clean numbered score rendering and pagination for file export and printing.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT

#include "ScoreOutput.h"
#include "NotationRenderer.h"
#include "storage/ProjectStore.h"
#include <QPagedPaintDevice>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace singlilt
{
bool canOutputScore(const Project &project)
{
    if (project.notationStyle != NotationStyle::Numbered || project.staffPerformance || project.staffImagePlayback)
        return false;
    return project.numberedComposition ? compositionDuration(*project.numberedComposition) > 0
                                       : !project.score.notes.empty();
}

ScoreOutput renderScoreOutput(const Project &project)
{
    if (!canOutputScore(project))
        throw std::invalid_argument("ui.score_output.unavailable");

    auto score = project.score;
    score.editorMinimumBars = 0;
    NumberedScoreLayout layout;
    ScoreOutput output;
    if (project.numberedComposition)
    {
        auto composition = *project.numberedComposition;
        output.image = renderNumberedComposition(score, composition, composition.voices.front().id, layout);
    }
    else
    {
        std::vector<NumberedMeasureSpan> measures;
        auto key = score.keyChanges.begin();
        int tonic = score.tonic;
        for (const auto &measure : score.writtenMeasures)
        {
            while (key != score.keyChanges.end() && key->startTick <= measure.startTick)
                tonic = (key++)->tonic;
            measures.push_back({measure.number, measure.startTick, measure.startTick + measure.durationTicks,
                                measure.beatsPerBar, measure.beatUnit, tonic, score.bpm});
        }
        output.image = renderNumberedScore(score, &layout, nullptr, measures.empty() ? nullptr : &measures);
    }

    if (!layout.systems.empty())
    {
        for (std::size_t index = 1; index < layout.systems.size(); ++index)
            output.systemBreaks.push_back(int(std::floor(layout.systems[index].top())));
        const int contentHeight =
            std::min(output.image.height(), int(std::ceil(layout.systems.back().bottom())) + 24);
        if (contentHeight < output.image.height())
            output.image = output.image.copy(0, 0, output.image.width(), contentHeight);
    }
    return output;
}

bool printScoreOutput(QPagedPaintDevice &device, const ScoreOutput &output)
{
    QPainter painter;
    if (output.image.isNull() || !painter.begin(&device))
        return false;
    const QRect page = painter.viewport();
    if (page.isEmpty())
        return false;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto &image = output.image;
    const double widthScale = double(page.width()) / image.width();
    const double heightInScorePixels = page.height() / widthScale;
    auto ends = output.systemBreaks;
    ends.push_back(image.height());
    int top = 0;
    for (std::size_t first = 0; first < ends.size();)
    {
        std::size_t last = first;
        while (last + 1 < ends.size() && ends[last + 1] - top <= heightInScorePixels)
            ++last;
        if (first != 0 && !device.newPage())
            return false;
        const int height = ends[last] - top;
        const double scale = std::min(widthScale, double(page.height()) / height);
        const double width = image.width() * scale;
        painter.drawImage(QRectF(page.x() + (page.width() - width) / 2, page.y(), width, height * scale), image,
                          QRectF(0, top, image.width(), height));
        top = ends[last];
        first = last + 1;
    }
    return painter.end();
}
} // namespace singlilt
