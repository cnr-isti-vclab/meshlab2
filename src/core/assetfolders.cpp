#include "assetfolders.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

namespace AssetFolders {

QString shippedDir(const QString &kind)
{
    QDir dir(QCoreApplication::applicationDirPath());
#if defined(Q_OS_MACOS)
    // Contents/MacOS/MeshLab -> Contents/Resources/<kind>
    if (dir.dirName() == QLatin1String("MacOS") && dir.cdUp() && dir.exists(QStringLiteral("Resources")))
        dir.cd(QStringLiteral("Resources"));
#endif
    return dir.absoluteFilePath(kind);
}

QString userDir(const QString &kind)
{
    QString root = qEnvironmentVariable("MESHLAB2_ASSET_DIR");
    if (root.isEmpty())
        root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(root).absoluteFilePath(kind);
}

} // namespace AssetFolders
