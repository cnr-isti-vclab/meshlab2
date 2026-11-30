#include "environmentmap.h"

#include "assetfolders.h"
#include "renderingsettings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <utility>

#if defined(MESHLAB2_HAS_STB_IMAGE)
#include <stb_image.h>
#endif

namespace {

const QString kKind = QStringLiteral("environments");
const QString kCatalogueFile = QStringLiteral("environments.json");

enum class Mapping { Invalid, Equirectangular, Angular };

// Decided from the size alone: an equirectangular image is twice as wide as tall, an
// angular map square. Anything else (a cube cross, a cropped panorama) is refused rather
// than guessed at.
Mapping mappingForSize(int width, int height)
{
    if (width <= 0 || height <= 0)
        return Mapping::Invalid;
    if (width == 2 * height)
        return Mapping::Equirectangular;
    if (width == height)
        return Mapping::Angular;
    return Mapping::Invalid;
}

QString mappingError(int width, int height)
{
    return QObject::tr("%1 x %2 is neither an equirectangular map (twice as wide as tall) "
                       "nor an angular map (square)")
        .arg(width)
        .arg(height);
}

// Reads the header only: enough to refuse a file at scan time, before anyone selects it.
bool readHeader(const QString &path, int &width, int &height, QString &error)
{
#if defined(MESHLAB2_HAS_STB_IMAGE)
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = QObject::tr("cannot be opened");
        return false;
    }
    const QByteArray head = file.read(64 * 1024);
    const auto *bytes = reinterpret_cast<const stbi_uc *>(head.constData());
    int comp = 0;
    if (!stbi_is_hdr_from_memory(bytes, int(head.size()))
        || !stbi_info_from_memory(bytes, int(head.size()), &width, &height, &comp)) {
        error = QObject::tr("is not a Radiance HDR image");
        return false;
    }
    if (mappingForSize(width, height) == Mapping::Invalid) {
        error = mappingError(width, height);
        return false;
    }
    return true;
#else
    Q_UNUSED(path);
    Q_UNUSED(width);
    Q_UNUSED(height);
    error = QObject::tr("cannot be read: this build has no HDR image reader");
    return false;
#endif
}

void sampleBilinear(const EnvironmentImage &img, float x, float y, float *rgba)
{
    x = std::clamp(x - 0.5f, 0.0f, float(img.width - 1));
    y = std::clamp(y - 0.5f, 0.0f, float(img.height - 1));
    const int x0 = int(x), y0 = int(y);
    const int x1 = std::min(x0 + 1, img.width - 1), y1 = std::min(y0 + 1, img.height - 1);
    const float fx = x - float(x0), fy = y - float(y0);
    const auto texel = [&](int tx, int ty) { return &img.rgba[(size_t(ty) * img.width + tx) * 4]; };
    for (int c = 0; c < 4; ++c) {
        const float top = texel(x0, y0)[c] * (1 - fx) + texel(x1, y0)[c] * fx;
        const float bottom = texel(x0, y1)[c] * (1 - fx) + texel(x1, y1)[c] * fx;
        rgba[c] = top * (1 - fy) + bottom * fy;
    }
}

QString displayNameFromId(const QString &id)
{
    QString name = id;
    name.replace(QLatin1Char('_'), QLatin1Char(' '));
    if (!name.isEmpty())
        name[0] = name[0].toUpper();
    return name;
}

} // namespace

EnvironmentImage equirectangularFromAngularMap(const EnvironmentImage &angular, int outHeight)
{
    EnvironmentImage out;
    out.height = std::max(1, outHeight);
    out.width = 2 * out.height;
    out.rgba.resize(size_t(out.width) * out.height * 4);
    constexpr float pi = 3.14159265358979f;
    for (int j = 0; j < out.height; ++j) {
        const float theta = pi * (float(j) + 0.5f) / float(out.height);
        for (int i = 0; i < out.width; ++i) {
            const float phi = 2.0f * pi * ((float(i) + 0.5f) / float(out.width) - 0.5f);
            const float x = std::sin(theta) * std::sin(phi);
            const float y = std::cos(theta);
            const float z = -std::sin(theta) * std::cos(phi);
            // The radius grows with the angle from -Z: 0 at the centre, 1 on the rim (+Z).
            const float r = std::acos(std::clamp(-z, -1.0f, 1.0f)) / pi;
            const float planar = std::sqrt(x * x + y * y);
            const float u = planar > 1e-7f ? x / planar * r : 0.0f;
            const float v = planar > 1e-7f ? y / planar * r : 0.0f;
            sampleBilinear(angular,
                           (u + 1.0f) * 0.5f * float(angular.width),
                           (1.0f - v) * 0.5f * float(angular.height),
                           &out.rgba[(size_t(j) * out.width + i) * 4]);
        }
    }
    return out;
}

bool loadEnvironmentImage(const QString &path, EnvironmentImage &out, QString *error)
{
    const auto fail = [&](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
#if defined(MESHLAB2_HAS_STB_IMAGE)
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(QObject::tr("cannot be opened"));
    const QByteArray bytes = file.readAll();
    int width = 0, height = 0, comp = 0;
    float *pixels = stbi_loadf_from_memory(reinterpret_cast<const stbi_uc *>(bytes.constData()),
                                           int(bytes.size()), &width, &height, &comp, 4);
    if (!pixels)
        return fail(QObject::tr("is not a readable HDR image: %1")
                        .arg(QString::fromLatin1(stbi_failure_reason())));
    EnvironmentImage image;
    image.width = width;
    image.height = height;
    image.rgba.assign(pixels, pixels + size_t(width) * height * 4);
    stbi_image_free(pixels);

    switch (mappingForSize(width, height)) {
    case Mapping::Equirectangular:
        out = std::move(image);
        return true;
    case Mapping::Angular:
        // As many rows as the probe has pixels across its diameter keeps its resolution
        // along the equator.
        out = equirectangularFromAngularMap(image, height);
        return true;
    case Mapping::Invalid:
        break;
    }
    return fail(mappingError(width, height));
#else
    Q_UNUSED(path);
    Q_UNUSED(out);
    return fail(QObject::tr("cannot be read: this build has no HDR image reader"));
#endif
}

EnvironmentRegistry &EnvironmentRegistry::instance()
{
    static EnvironmentRegistry registry;
    return registry;
}

void EnvironmentRegistry::reload()
{
    m_maps.clear();
    m_loadIssues.clear();
    scanFolder(AssetFolders::shippedDir(kKind), true);
    scanFolder(AssetFolders::userDir(kKind), false);
    m_loaded = true;
}

void EnvironmentRegistry::ensureLoaded() const
{
    if (!m_loaded)
        const_cast<EnvironmentRegistry *>(this)->reload();
}

void EnvironmentRegistry::scanFolder(const QString &dirPath, bool shipped)
{
    const QDir dir(dirPath);
    if (!dir.exists())
        return;

    // The shipped maps' names and credits. The user's folder has no catalogue: a file's
    // name is all it says about itself.
    QJsonObject catalogue;
    if (shipped) {
        QFile file(dir.absoluteFilePath(kCatalogueFile));
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonArray entries = QJsonDocument::fromJson(file.readAll()).object()
                                           .value(QStringLiteral("environments")).toArray();
            for (const QJsonValue &entry : entries)
                catalogue.insert(entry.toObject().value(QStringLiteral("id")).toString(), entry);
        }
    }

    const QStringList files = dir.entryList({ QStringLiteral("*.hdr") }, QDir::Files, QDir::Name);
    for (const QString &fileName : files) {
        const QString path = dir.absoluteFilePath(fileName);
        int width = 0, height = 0;
        QString error;
        if (!readHeader(path, width, height, error)) {
            const QString message = QObject::tr("Environment map '%1' %2 and was ignored.").arg(path, error);
            qWarning("EnvironmentRegistry: %s", qPrintable(message));
            m_loadIssues.push_back({ message, shipped });
            continue;
        }
        EnvironmentMapInfo map;
        map.id = QFileInfo(fileName).completeBaseName();
        map.path = path;
        map.shipped = shipped;
        const QJsonObject entry = catalogue.value(map.id).toObject();
        map.name = entry.value(QStringLiteral("name")).toString();
        if (map.name.isEmpty())
            map.name = displayNameFromId(map.id);
        map.attribution = entry.value(QStringLiteral("attribution")).toString();

        const auto existing = std::find_if(m_maps.begin(), m_maps.end(),
                                           [&](const EnvironmentMapInfo &m) { return m.id == map.id; });
        if (existing != m_maps.end())
            *existing = std::move(map);
        else
            m_maps.push_back(std::move(map));
    }
}

QStringList EnvironmentRegistry::ids() const
{
    ensureLoaded();
    QStringList result;
    for (const EnvironmentMapInfo &map : m_maps)
        result.push_back(map.id);
    return result;
}

const EnvironmentMapInfo *EnvironmentRegistry::info(const QString &id) const
{
    ensureLoaded();
    for (const EnvironmentMapInfo &map : m_maps) {
        if (map.id == id)
            return &map;
    }
    return nullptr;
}

QString EnvironmentRegistry::resolve(const QString &id) const
{
    if (info(id))
        return id;
    const QString preferred = GlobalRenderSettings{}.environmentId;
    if (info(preferred))
        return preferred;
    return m_maps.isEmpty() ? QString() : m_maps.front().id;
}

QString EnvironmentRegistry::addFile(const QString &sourcePath, QString *error)
{
    const auto fail = [&](const QString &message) {
        if (error)
            *error = message;
        return QString();
    };
    int width = 0, height = 0;
    QString headerError;
    if (!readHeader(sourcePath, width, height, headerError))
        return fail(QObject::tr("'%1' %2.").arg(QFileInfo(sourcePath).fileName(), headerError));

    const QString dirPath = AssetFolders::userDir(kKind);
    if (!QDir().mkpath(dirPath))
        return fail(QObject::tr("The folder '%1' cannot be created.").arg(dirPath));
    const QString target = QDir(dirPath).absoluteFilePath(QFileInfo(sourcePath).fileName());
    if (QFileInfo(target).absoluteFilePath() != QFileInfo(sourcePath).absoluteFilePath()) {
        QFile::remove(target);
        if (!QFile::copy(sourcePath, target))
            return fail(QObject::tr("'%1' cannot be copied to '%2'.").arg(sourcePath, dirPath));
    }
    reload();
    return QFileInfo(target).completeBaseName();
}

QVector<EnvironmentLoadIssue> EnvironmentRegistry::takeLoadIssues()
{
    ensureLoaded();
    return std::exchange(m_loadIssues, {});
}
