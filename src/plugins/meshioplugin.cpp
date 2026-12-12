#include "meshioplugin.h"

#include <vcg/complex/algorithms/update/position.h>

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QUrl>

namespace {

// The files of a folder, listed once while the folder is unchanged: a mesh with many missing
// textures would otherwise list the same folders once per texture.
QStringList filesIn(const QString &dir)
{
    static QMutex mutex;
    static QHash<QString, std::pair<QDateTime, QStringList>> cache;
    const QDateTime modified = QFileInfo(dir).lastModified();
    const QMutexLocker lock(&mutex);
    const auto it = cache.constFind(dir);
    if (it != cache.constEnd() && it->first == modified)
        return it->second;
    if (cache.size() > 1024)
        cache.clear();
    const QStringList files = QDir(dir).entryList(QDir::Files);
    cache.insert(dir, { modified, files });
    return files;
}

} // namespace

MeshIOTextureSource textureSourceToSave(const MeshIOMaterialTextureRef &ref, int fallbackAsset,
    const VCGMesh &mesh, const MeshIOTextureContext *context)
{
    MeshIOTextureSource source;
    // The slot's own index stands in only for a reference that names nothing: one that names an
    // asset with no file must not take mesh.textures[slot], which leaves such assets out and so
    // may list another texture's file at that index.
    if (ref.isValid())
        fallbackAsset = -1;
    const int index = ref.assetIndex >= 0 ? ref.assetIndex : fallbackAsset;
    if (context && context->textureAssets && index >= 0 && index < int(context->textureAssets->size())) {
        source.asset = &context->textureAssets->at(size_t(index));
        source.assetIndex = index;
    }
    QString path = source.asset ? source.asset->sourcePath.trimmed() : ref.filePath.trimmed();
    if (path.isEmpty() && fallbackAsset >= 0 && fallbackAsset < int(mesh.textures.size()))
        path = QString::fromStdString(mesh.textures[size_t(fallbackAsset)]);
    if (QFileInfo(path).isFile())
        source.filePath = path;
    return source;
}

QString findTextureFile(const QString &meshFilePath, const QString &stated, bool *guessed)
{
    if (guessed)
        *guessed = false;
    QString name = stated.trimmed();
    if (name.startsWith(QLatin1String("file:"), Qt::CaseInsensitive))
        name = QUrl(name).toLocalFile();
    // A path written on Windows, whatever the platform reading it (fromNativeSeparators changes
    // only the platform's own separator).
    name.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (name.isEmpty())
        return {};
    const QDir meshDir = QFileInfo(meshFilePath).absoluteDir();
    const auto fileAt = [](const QDir &dir, const QString &path) {
        const QFileInfo info(QFileInfo(path).isAbsolute() ? path : dir.filePath(path));
        return info.isFile() ? info.absoluteFilePath() : QString();
    };
    if (const QString path = fileAt(meshDir, name); !path.isEmpty())
        return path;
    if (guessed)
        *guessed = true;

    std::vector<QDir> roots { meshDir };
    if (QDir parent = meshDir; parent.cdUp())
        roots.push_back(parent);
    const QStringList parts = name.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return {};
    for (qsizetype first = 0; first < parts.size(); ++first) {
        const QString tail = parts.mid(first).join(QLatin1Char('/'));
        for (size_t r = first == 0 ? 1 : 0; r < roots.size(); ++r)
            if (const QString path = fileAt(roots[r], tail); !path.isEmpty())
                return path;
    }

    QStringList dirs;
    for (const QDir &root : roots) {
        dirs << root.absolutePath();
        for (const QString &sub : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            dirs << root.absoluteFilePath(sub);
    }
    dirs.removeDuplicates();
    const QString fileName = parts.last();
    const QString baseName = QFileInfo(fileName).completeBaseName();
    QSet<QString> imageSuffixes;
    for (const QByteArray &format : QImageReader::supportedImageFormats())
        imageSuffixes.insert(QString::fromLatin1(format).toLower());
    for (const bool anyExtension : { false, true }) {
        for (const QString &dir : std::as_const(dirs)) {
            for (const QString &file : filesIn(dir)) {
                const bool match = anyExtension
                    ? QFileInfo(file).completeBaseName().compare(baseName, Qt::CaseInsensitive) == 0
                        && imageSuffixes.contains(QFileInfo(file).suffix().toLower())
                    : file.compare(fileName, Qt::CaseInsensitive) == 0;
                if (match)
                    return QDir(dir).absoluteFilePath(file);
            }
        }
    }
    return {};
}

namespace UpAxisOption {

MeshFilterParameterDescriptor descriptor()
{
    MeshFilterParameterDescriptor rotate;
    rotate.id = QString::fromLatin1(kId);
    rotate.label = QObject::tr("Rotate Y-up to Z-up");
    rotate.helpMarkdown = QObject::tr(
        "The file says its up direction is +Y. MeshLab keeps a file's own frame, so by default "
        "its coordinates are read as they are, and in MeshLab's default view, whose up is +Y too, "
        "it stands as the file means. On, the coordinates are rotated by +90 degrees about X, so "
        "that +Y becomes +Z, as tools whose up is +Z expect. Saving writes the rotated "
        "coordinates. Nothing is done to a file that is not Y-up.");
    rotate.type = MeshFilterParameterType::Bool;
    rotate.defaultValue = false;
    return rotate;
}

bool requested(const MeshIOLoadContext &context)
{
    return context.options.value(QString::fromLatin1(kId), false).toBool();
}

void apply(VCGMesh &mesh, bool fileIsYUp, MeshIOLoadContext &context)
{
    if (!fileIsYUp)
        return;
    if (!requested(context)) {
        context.messages << QObject::tr("the file is Y-up; its coordinates are kept as they are "
                                        "(the Rotate Y-up to Z-up load option turns it Z-up).");
        return;
    }
    vcg::Matrix44f up;
    up.SetRotateDeg(90.0f, vcg::Point3f(1, 0, 0));
    vcg::tri::UpdatePosition<VCGMesh>::Matrix(mesh, up, true);
    context.messages << QObject::tr("the file is Y-up and was rotated by +90 degrees about X to Z-up, "
                                    "as the Rotate Y-up to Z-up load option asks: its coordinates "
                                    "are not the file's.");
}

void apply(std::vector<MeshIOSceneLayer> &layers, bool fileIsYUp, MeshIOLoadContext &context)
{
    if (!fileIsYUp)
        return;
    if (!requested(context)) {
        context.messages << QObject::tr("the file is Y-up; its coordinates are kept as they are "
                                        "(the Rotate Y-up to Z-up load option turns it Z-up).");
        return;
    }
    QMatrix4x4 up;
    up.rotate(90.0f, 1.0f, 0.0f, 0.0f);
    for (MeshIOSceneLayer &layer : layers)
        layer.transform = up * layer.transform;
    context.messages << QObject::tr("the file is Y-up and was rotated by +90 degrees about X to Z-up "
                                    "in every layer matrix, as the Rotate Y-up to Z-up load option asks.");
}

}
