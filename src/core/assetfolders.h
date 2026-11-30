#pragma once

#include <QString>

// Where MeshLab keeps files that are neither part of a document nor compiled in: assets of
// one kind (environment maps, and later other downloadable files), each kind in a folder
// of its own, once in the installation and once per user.
namespace AssetFolders {

// The files of `kind` that ship with MeshLab: beside the executable, or in the macOS
// bundle's Resources. Read-only; it may not exist (the Python wheel ships none).
QString shippedDir(const QString &kind);

// The user's own files of `kind`: added by hand or downloaded. Under the platform's
// per-user application data folder, or under MESHLAB2_ASSET_DIR when that is set, for tests
// and portable installations. Not created here.
QString userDir(const QString &kind);

} // namespace AssetFolders
