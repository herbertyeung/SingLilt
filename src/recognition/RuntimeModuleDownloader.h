// SPDX-License-Identifier: MIT
#pragma once
#include "platform/GpuBackendProbe.h"
#include <atomic>
#include <functional>

namespace singlilt
{
struct RuntimeModuleStatus
{
    QString adapters;
    QString backend;
    qint64 bytes = 0;
    bool installed = false;
    bool failed = false;
};

RuntimeModuleStatus runtimeModuleStatus();
QString verifiedWhisperGpuPath();

// Run on a worker thread. A manually supplied, pinned ZIP takes precedence over HTTPS.
bool downloadRuntimeModule(const std::atomic_bool &cancelled, const std::function<void(int)> &progress);
} // namespace singlilt
