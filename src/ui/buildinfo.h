#pragma once

#include <QString>

// What names this build: the commit it was configured at and the version or day it goes by.
// These change at every commit and every day, so they live in one source file that CMake
// generates (buildinfo.cpp.in) and rewrites only when a value changes, rather than in
// compile definitions, which would recompile every file of the executable at each commit.
namespace MeshLab2BuildInfo {

// Short commit hash, or "unversioned" when built outside a git checkout.
QString buildId();
// YYYY.MM (YYYY.MM.N for a hotfix) for a release build, otherwise the day it was configured,
// YYYY.MM.DD in UTC.
QString displayVersion();
// The day it was configured, YYYY-MM-DD in UTC.
QString buildDate();

} // namespace MeshLab2BuildInfo
