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
#include <thread>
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

constexpr float kPi = 3.14159265358979f;

void directionToEquirect(const float *d, float &u, float &v)
{
    u = 0.5f + std::atan2(d[0], -d[2]) / (2.0f * kPi);
    v = std::acos(std::clamp(d[1], -1.0f, 1.0f)) / kPi;
}

// Bilinear, wrapping around the horizon and clamped at the poles.
void sampleEquirect(const EnvironmentImage &img, float u, float v, float *rgb)
{
    const float x = u * float(img.width) - 0.5f;
    const float y = std::clamp(v * float(img.height) - 0.5f, 0.0f, float(img.height - 1));
    const int x0 = int(std::floor(x));
    const int y0 = int(y);
    const float fx = x - float(x0), fy = y - float(y0);
    const int y1 = std::min(y0 + 1, img.height - 1);
    const auto wrap = [&](int tx) { return ((tx % img.width) + img.width) % img.width; };
    const float *t00 = &img.rgba[(size_t(y0) * img.width + wrap(x0)) * 4];
    const float *t10 = &img.rgba[(size_t(y0) * img.width + wrap(x0 + 1)) * 4];
    const float *t01 = &img.rgba[(size_t(y1) * img.width + wrap(x0)) * 4];
    const float *t11 = &img.rgba[(size_t(y1) * img.width + wrap(x0 + 1)) * 4];
    for (int c = 0; c < 3; ++c) {
        const float top = t00[c] * (1 - fx) + t10[c] * fx;
        const float bottom = t01[c] * (1 - fx) + t11[c] * fx;
        rgb[c] = top * (1 - fy) + bottom * fy;
    }
}

// The map halved again and again (2 x 2 box), for filtered lookups: a lookup that stands for a
// wide cone reads a level whose texels are that wide, instead of aliasing on the full map.
std::vector<EnvironmentImage> equirectPyramid(const EnvironmentImage &image)
{
    std::vector<EnvironmentImage> levels { image };
    while (levels.back().width > 8 && levels.back().height > 4) {
        const EnvironmentImage &src = levels.back();
        EnvironmentImage dst;
        dst.width = src.width / 2;
        dst.height = src.height / 2;
        dst.rgba.resize(size_t(dst.width) * dst.height * 4);
        for (int j = 0; j < dst.height; ++j) {
            for (int i = 0; i < dst.width; ++i) {
                for (int c = 0; c < 4; ++c) {
                    float sum = 0.0f;
                    for (int dj = 0; dj < 2; ++dj)
                        for (int di = 0; di < 2; ++di)
                            sum += src.rgba[(size_t(2 * j + dj) * src.width + 2 * i + di) * 4 + c];
                    dst.rgba[(size_t(j) * dst.width + i) * 4 + c] = 0.25f * sum;
                }
            }
        }
        levels.push_back(std::move(dst));
    }
    return levels;
}

void samplePyramid(const std::vector<EnvironmentImage> &pyramid, const float *dir, float lod, float *rgb)
{
    float u = 0.0f, v = 0.0f;
    directionToEquirect(dir, u, v);
    lod = std::clamp(lod, 0.0f, float(pyramid.size() - 1));
    const int l0 = int(lod);
    const int l1 = std::min(l0 + 1, int(pyramid.size()) - 1);
    const float f = lod - float(l0);
    float a[3], b[3];
    sampleEquirect(pyramid[size_t(l0)], u, v, a);
    sampleEquirect(pyramid[size_t(l1)], u, v, b);
    for (int c = 0; c < 3; ++c)
        rgb[c] = a[c] * (1.0f - f) + b[c] * f;
}

std::array<float, 3> normalized(float x, float y, float z)
{
    const float len = std::sqrt(x * x + y * y + z * z);
    return { x / len, y / len, z / len };
}

float radicalInverse(unsigned bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10f;
}

// One texel of a pre-filtered level: the map seen through the GGX lobe of `alpha` (the
// squared perceptual roughness) about n, with the view along n. Importance-sampled, each
// sample read from the pyramid level as wide as the solid angle it stands for (Colbert and
// Krivanek, GPU Gems 3, ch. 20), which keeps 64 samples free of sparkles.
void prefilterTexel(const std::vector<EnvironmentImage> &pyramid, const std::array<float, 3> &n,
                    float alpha, float sourceTexelSolidAngle, float *rgb)
{
    constexpr unsigned kSamples = 64;
    // A tangent frame about n
    const std::array<float, 3> up = std::abs(n[1]) < 0.999f ? std::array<float, 3> { 0, 1, 0 }
                                                             : std::array<float, 3> { 1, 0, 0 };
    const std::array<float, 3> t = normalized(up[1] * n[2] - up[2] * n[1],
                                              up[2] * n[0] - up[0] * n[2],
                                              up[0] * n[1] - up[1] * n[0]);
    const std::array<float, 3> b { n[1] * t[2] - n[2] * t[1], n[2] * t[0] - n[0] * t[2],
                                   n[0] * t[1] - n[1] * t[0] };
    const float a2 = alpha * alpha;
    float sum[3] = { 0, 0, 0 };
    float weight = 0.0f;
    for (unsigned s = 0; s < kSamples; ++s) {
        const float xi1 = (float(s) + 0.5f) / float(kSamples);
        const float xi2 = radicalInverse(s);
        const float phi = 2.0f * kPi * xi1;
        const float cosTheta = std::sqrt((1.0f - xi2) / (1.0f + (a2 - 1.0f) * xi2));
        const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
        float h[3];
        for (int c = 0; c < 3; ++c)
            h[c] = t[c] * (sinTheta * std::cos(phi)) + b[c] * (sinTheta * std::sin(phi)) + n[c] * cosTheta;
        // The reflection of the view (n) about h
        const float nDotH = cosTheta;
        float l[3];
        for (int c = 0; c < 3; ++c)
            l[c] = 2.0f * nDotH * h[c] - n[c];
        const float nDotL = n[0] * l[0] + n[1] * l[1] + n[2] * l[2];
        if (nDotL <= 0.0f)
            continue;
        // pdf of l: D(h) (n.h) / (4 v.h), and v = n
        const float denom = nDotH * nDotH * (a2 - 1.0f) + 1.0f;
        const float d = a2 / (kPi * denom * denom);
        const float pdf = std::max(d * 0.25f, 1e-6f);
        const float sampleSolidAngle = 1.0f / (float(kSamples) * pdf);
        const float lod = 0.5f * std::log2(sampleSolidAngle / sourceTexelSolidAngle) + 1.0f;
        float c3[3];
        samplePyramid(pyramid, l, lod, c3);
        for (int c = 0; c < 3; ++c)
            sum[c] += c3[c] * nDotL;
        weight += nDotL;
    }
    for (int c = 0; c < 3; ++c)
        rgb[c] = weight > 0.0f ? sum[c] / weight : 0.0f;
}

} // namespace

EnvironmentSampler::EnvironmentSampler(const EnvironmentImage &image)
    : m_pyramid(equirectPyramid(image))
    , m_texelSolidAngle(4.0f * kPi / float(std::max(1, image.width * image.height)))
{
}

std::array<float, 3> EnvironmentSampler::radiance(const std::array<float, 3> &direction, float solidAngle) const
{
    std::array<float, 3> rgb {};
    const float lod = std::max(0.0f, 0.5f * std::log2(solidAngle / m_texelSolidAngle));
    samplePyramid(m_pyramid, direction.data(), lod, rgb.data());
    return rgb;
}

float linearToDisplay(float x)
{
    x = std::max(x, 0.0f);
    x = std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
    return std::pow(x, 1.0f / 2.2f);
}

std::array<float, 9> shIrradianceBasis(float x, float y, float z)
{
    return { 0.282095f,
             0.488603f * y, 0.488603f * z, 0.488603f * x,
             1.092548f * x * y, 1.092548f * y * z, 0.315392f * (3.0f * z * z - 1.0f),
             1.092548f * x * z, 0.546274f * (x * x - y * y) };
}

std::array<float, 3> cubeTexelDirection(int face, float i, float j, int size)
{
    // The face coordinates, -1 to 1, of the texel's centre; the table is the one every GPU
    // API shares (sc, tc against the major axis).
    const float sc = 2.0f * (i + 0.5f) / float(size) - 1.0f;
    const float tc = 2.0f * (j + 0.5f) / float(size) - 1.0f;
    switch (face) {
    case 0: return normalized(1.0f, -tc, -sc);   // +X
    case 1: return normalized(-1.0f, -tc, sc);   // -X
    case 2: return normalized(sc, 1.0f, tc);     // +Y
    case 3: return normalized(sc, -1.0f, -tc);   // -Y
    case 4: return normalized(sc, -tc, 1.0f);    // +Z
    default: return normalized(-sc, -tc, -1.0f); // -Z
    }
}

std::array<float, 3> cubeRadiance(const EnvironmentLighting &lighting, int level,
                                  const std::array<float, 3> &d)
{
    level = std::clamp(level, 0, lighting.levels - 1);
    const int size = lighting.faceSize >> level;
    if (lighting.levels <= 0 || size <= 0)
        return { 0.0f, 0.0f, 0.0f };
    // The major axis picks the face; sc, tc as in cubeTexelDirection's table.
    const float ax = std::abs(d[0]), ay = std::abs(d[1]), az = std::abs(d[2]);
    int face;
    float sc, tc, ma;
    if (ax >= ay && ax >= az) {
        face = d[0] > 0.0f ? 0 : 1;
        ma = ax;
        sc = d[0] > 0.0f ? -d[2] : d[2];
        tc = -d[1];
    } else if (ay >= az) {
        face = d[1] > 0.0f ? 2 : 3;
        ma = ay;
        sc = d[0];
        tc = d[1] > 0.0f ? d[2] : -d[2];
    } else {
        face = d[2] > 0.0f ? 4 : 5;
        ma = az;
        sc = d[2] > 0.0f ? d[0] : -d[0];
        tc = -d[1];
    }
    // Texel coordinates whose integer values are texel centres
    const float x = std::clamp((sc / ma + 1.0f) * 0.5f * float(size) - 0.5f, 0.0f, float(size - 1));
    const float y = std::clamp((tc / ma + 1.0f) * 0.5f * float(size) - 0.5f, 0.0f, float(size - 1));
    const int x0 = int(x), y0 = int(y);
    const int x1 = std::min(x0 + 1, size - 1), y1 = std::min(y0 + 1, size - 1);
    const float fx = x - float(x0), fy = y - float(y0);
    const std::vector<float> &texels = lighting.faces[size_t(level) * 6 + size_t(face)];
    const auto at = [&](int i, int j, int c) { return texels[(size_t(j) * size + i) * 4 + c]; };
    std::array<float, 3> out {};
    for (int c = 0; c < 3; ++c) {
        out[size_t(c)] = (1.0f - fy) * ((1.0f - fx) * at(x0, y0, c) + fx * at(x1, y0, c))
                       + fy * ((1.0f - fx) * at(x0, y1, c) + fx * at(x1, y1, c));
    }
    return out;
}

EnvironmentLighting computeEnvironmentLighting(const EnvironmentImage &image, int faceSize, int levels)
{
    EnvironmentLighting out;
    if (image.width <= 0 || image.height <= 0)
        return out;

    // Diffuse: project the radiance on the basis, each texel weighted by its solid angle,
    // then convolve with the clamped cosine (pi, 2pi/3, pi/4 per band) and divide by pi.
    std::array<std::array<double, 3>, 9> projected {};
    const double texelArea = (2.0 * double(kPi) / image.width) * (double(kPi) / image.height);
    for (int j = 0; j < image.height; ++j) {
        const float theta = kPi * (float(j) + 0.5f) / float(image.height);
        const double solidAngle = texelArea * std::sin(theta);
        for (int i = 0; i < image.width; ++i) {
            const float phi = 2.0f * kPi * ((float(i) + 0.5f) / float(image.width) - 0.5f);
            const float x = std::sin(theta) * std::sin(phi);
            const float y = std::cos(theta);
            const float z = -std::sin(theta) * std::cos(phi);
            const std::array<float, 9> basis = shIrradianceBasis(x, y, z);
            const float *t = &image.rgba[(size_t(j) * image.width + i) * 4];
            for (int k = 0; k < 9; ++k)
                for (int c = 0; c < 3; ++c)
                    projected[k][c] += double(t[c]) * basis[k] * solidAngle;
        }
    }
    const float band[9] = { 1.0f, 2.0f / 3.0f, 2.0f / 3.0f, 2.0f / 3.0f,
                            0.25f, 0.25f, 0.25f, 0.25f, 0.25f };
    for (int k = 0; k < 9; ++k)
        for (int c = 0; c < 3; ++c)
            out.sh[k][c] = float(projected[k][c]) * band[k];

    // Specular
    out.faceSize = faceSize;
    out.levels = std::max(1, levels);
    out.faces.resize(size_t(out.levels) * 6);
    const std::vector<EnvironmentImage> pyramid = equirectPyramid(image);
    const float sourceTexelSolidAngle = 4.0f * kPi / float(image.width * image.height);
    std::vector<std::thread> workers;
    for (int face = 0; face < 6; ++face) {
        workers.emplace_back([&, face] {
            for (int level = 0; level < out.levels; ++level) {
                const int size = std::max(1, faceSize >> level);
                const float roughness = out.levels > 1 ? float(level) / float(out.levels - 1) : 0.0f;
                std::vector<float> &texels = out.faces[size_t(level) * 6 + face];
                texels.resize(size_t(size) * size * 4);
                const float faceTexelSolidAngle = 4.0f * kPi / (6.0f * float(size * size));
                for (int j = 0; j < size; ++j) {
                    for (int i = 0; i < size; ++i) {
                        const std::array<float, 3> n = cubeTexelDirection(face, float(i), float(j), size);
                        float *rgba = &texels[(size_t(j) * size + i) * 4];
                        if (level == 0) {
                            samplePyramid(pyramid, n.data(),
                                          std::max(0.0f, 0.5f * std::log2(faceTexelSolidAngle / sourceTexelSolidAngle)),
                                          rgba);
                        } else {
                            prefilterTexel(pyramid, n, roughness * roughness, sourceTexelSolidAngle, rgba);
                        }
                        rgba[3] = 1.0f;
                    }
                }
            }
        });
    }
    for (std::thread &worker : workers)
        worker.join();
    return out;
}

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
    // A file of the same name replaced: its lighting is computed again
    m_lighting.remove(QFileInfo(target).absoluteFilePath());
    reload();
    return QFileInfo(target).completeBaseName();
}

std::shared_ptr<const EnvironmentLighting> EnvironmentRegistry::lighting(const QString &id, QString *error)
{
    const EnvironmentMapInfo *map = info(id);
    if (!map) {
        if (error)
            *error = QObject::tr("is not installed");
        return {};
    }
    auto cached = m_lighting.constFind(map->path);
    if (cached != m_lighting.constEnd())
        return *cached;
    EnvironmentImage image;
    if (!loadEnvironmentImage(map->path, image, error))
        return {};
    auto computed = std::make_shared<const EnvironmentLighting>(computeEnvironmentLighting(image));
    m_lighting.insert(map->path, computed);
    return computed;
}

QVector<EnvironmentLoadIssue> EnvironmentRegistry::takeLoadIssues()
{
    ensureLoaded();
    return std::exchange(m_loadIssues, {});
}
