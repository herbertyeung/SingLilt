// Bundled tool layout; persisted settings can still specify explicit paths.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once

#include <QtGlobal>
#include <QString>

namespace singlilt
{
#ifdef Q_OS_WIN
inline constexpr char NativeExecutableSuffix[] = ".exe";
inline constexpr char SeparatorPythonPath[] = "/tools/separation/python/python.exe";
#else
inline constexpr char NativeExecutableSuffix[] = "";
inline constexpr char SeparatorPythonPath[] = "/tools/separation/python/bin/python3";
#endif

QString runtimeResourceDirectory(const QString &executableDirectory);
QString runtimeResourceDirectory();
QString runtimeModuleDirectory();
QString resolveToolPath(const QString &relativePath);
// CPU tools have no downloadable variants. Only accept a verified mirror of the installed runtime.
QString resolveCpuExecutable(const QString &relativePath);
QString helperExecutableName(const QString &baseName);
} // namespace singlilt
