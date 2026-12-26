// Named controls shared by the numbered editor diagnostics.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once
#include <QObject>
#include <stdexcept>

namespace singlilt
{
template <typename T> T *editorControl(QObject &window, const char *name)
{
    // Custom widgets may inherit their Qt meta-object from QWidget.
    auto *control = dynamic_cast<T *>(window.findChild<QObject *>(name));
    if (!control)
        throw std::runtime_error(std::string("Missing editor control: ") + name);
    return control;
}
} // namespace singlilt
