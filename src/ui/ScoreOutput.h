// Clean numbered score rendering and pagination for file export and printing.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once
#include <QImage>
#include <vector>

class QPagedPaintDevice;

namespace singlilt
{
struct Project;

struct ScoreOutput
{
    QImage image;
    std::vector<int> systemBreaks;
};

bool canOutputScore(const Project &project);
ScoreOutput renderScoreOutput(const Project &project);
bool printScoreOutput(QPagedPaintDevice &device, const ScoreOutput &output);
} // namespace singlilt
