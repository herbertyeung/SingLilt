// SPDX-License-Identifier: MIT
#include "GpuBackendProbe.h"
#include <QStringList>
#ifdef Q_OS_WIN
#include <dxgi.h>
#include <windows.h>
#include <wrl/client.h>
#endif

namespace singlilt
{
GpuProbe probeGpuBackend(bool cudaAvailable)
{
#ifdef Q_OS_WIN
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))))
        return {};
    QStringList names;
    bool nvidia = false;
    for (UINT index = 0;; ++index)
    {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(index, adapter.GetAddressOf())))
            break;
        DXGI_ADAPTER_DESC1 description{};
        if (FAILED(adapter->GetDesc1(&description)) || (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            continue;
        const auto vendor = description.VendorId;
        if (vendor != 0x10DE && vendor != 0x1002 && vendor != 0x8086)
            continue;
        nvidia |= vendor == 0x10DE;
        names.append(QString::fromWCharArray(description.Description));
    }
    GpuProbe result{names.join(", ")};
    if (names.isEmpty())
        return result;
    if (HMODULE vulkan = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
    {
        result.backend = GpuBackend::Vulkan;
        FreeLibrary(vulkan);
    }
    if (nvidia && cudaAvailable)
        result.backend = GpuBackend::Cuda;
    return result;
#else
    Q_UNUSED(cudaAvailable);
    return {};
#endif
}
} // namespace singlilt
