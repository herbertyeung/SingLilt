// SPDX-License-Identifier: MIT
#pragma once
#include <QString>

namespace singlilt
{
enum class GpuBackend
{
    None,
    Vulkan,
    Cuda
};

struct GpuProbe
{
    QString adapters;
    GpuBackend backend = GpuBackend::None;
};

GpuProbe probeGpuBackend(bool cudaAvailable);
} // namespace singlilt
