#include "platform/RuntimePaths.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <stdexcept>
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace singlilt;
    if (runtimeResourceDirectory("/tmp/My App.app/Contents/MacOS") != "/tmp/My App.app/Contents/Resources")
        throw std::runtime_error("bundle resources");
    if (runtimeResourceDirectory("/tmp/fixture") != "/tmp/fixture")
        throw std::runtime_error("flat fixture");
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir fixture(runtimeModuleDirectory() + "/paths-XXXXXX");
    if (!fixture.isValid())
        throw std::runtime_error("writable module root");
    const auto relative = QDir(runtimeModuleDirectory()).relativeFilePath(fixture.filePath("tool"));
    const auto bundled = QDir(runtimeResourceDirectory()).absoluteFilePath(relative);
    if (resolveToolPath(relative) != bundled)
        throw std::runtime_error("default missing tool path");
    QFile local(fixture.filePath("tool"));
    if (!local.open(QIODevice::WriteOnly) || local.write("fixture") != 7)
        throw std::runtime_error("module fixture");
    local.close();
    if (resolveToolPath(relative) != local.fileName() || resolveCpuExecutable(relative) != bundled)
        throw std::runtime_error("module priority and unverified executable rejection");
    if (!local.remove() || resolveToolPath(relative) != bundled)
        throw std::runtime_error("removed module fallback");
#ifdef Q_OS_WIN
    if (helperExecutableName("engine") != "engine.exe")
        return 1;
#else
    if (helperExecutableName("engine") != "engine")
        return 1;
#endif
}
