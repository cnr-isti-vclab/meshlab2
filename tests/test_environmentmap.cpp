#include <QtTest/QtTest>

#include "environmentmap.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cmath>
#include <functional>

namespace {

// A flat (not run-length encoded) Radiance file, every pixel `value` in r, g and b.
bool writeHdr(const QString &path, int width, int height, float value)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    QByteArray bytes = QByteArrayLiteral("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n")
        + QStringLiteral("-Y %1 +X %2\n").arg(height).arg(width).toLatin1();
    int exponent = 0;
    const float mantissa = std::frexp(value, &exponent);
    const char m = char(int(mantissa * 256.0f));
    const char e = char(exponent + 128);
    for (int i = 0; i < width * height; ++i)
        bytes.append(m).append(m).append(m).append(e);
    return f.write(bytes) == bytes.size();
}

// The texel of an equirectangular image looking along `dir`, by the convention of
// environmentmap.h.
const float *texelTowards(const EnvironmentImage &img, float x, float y, float z)
{
    const float pi = 3.14159265358979f;
    const float u = 0.5f + std::atan2(x, -z) / (2.0f * pi);
    const float v = std::acos(std::clamp(y, -1.0f, 1.0f)) / pi;
    const int i = std::clamp(int(u * img.width), 0, img.width - 1);
    const int j = std::clamp(int(v * img.height), 0, img.height - 1);
    return &img.rgba[(size_t(j) * img.width + i) * 4];
}

} // namespace

class EnvironmentMapTests : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void angularMapOfAConstantIsConstant();
    void angularMapDirectionsLandWhereExpected();
    void equirectangularFileIsReadAsIs();
    void registryListsUserMapsAndReportsInvalidOnes();
    void unknownIdResolvesToAnInstalledMap();
    void addFileCopiesIntoTheUserFolder();
    void constantEnvironmentLightsEverywhereAlike();
    void upperHemisphereIrradianceIsTheCosineLobe();
    void cubeTexelsLookWhereTheEquirectangularMapDoes();
    void cubeRadianceReadsTheTexelEachDirectionLooksAt();

private:
    std::unique_ptr<QTemporaryDir> m_assets;
};

void EnvironmentMapTests::init()
{
    m_assets = std::make_unique<QTemporaryDir>();
    QVERIFY(m_assets->isValid());
    qputenv("MESHLAB2_ASSET_DIR", m_assets->path().toUtf8());
    QVERIFY(QDir(m_assets->path()).mkpath(QStringLiteral("environments")));
}

void EnvironmentMapTests::cleanup()
{
    qunsetenv("MESHLAB2_ASSET_DIR");
    m_assets.reset();
    EnvironmentRegistry::instance().reload();
}

void EnvironmentMapTests::angularMapOfAConstantIsConstant()
{
    EnvironmentImage angular;
    angular.width = angular.height = 16;
    angular.rgba.assign(size_t(16 * 16 * 4), 0.5f);
    const EnvironmentImage equirect = equirectangularFromAngularMap(angular, 8);
    QCOMPARE(equirect.width, 16);
    QCOMPARE(equirect.height, 8);
    for (float value : equirect.rgba)
        QCOMPARE(value, 0.5f);
}

// Each texel of the probe holds its own position on the disk, (u, v) in [-1, 1], v up. A
// direction at angle a from -Z must find the texel at radius a / pi, towards its own x, y.
void EnvironmentMapTests::angularMapDirectionsLandWhereExpected()
{
    const int size = 201;
    EnvironmentImage angular;
    angular.width = angular.height = size;
    angular.rgba.resize(size_t(size) * size * 4);
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            float *t = &angular.rgba[(size_t(j) * size + i) * 4];
            t[0] = 2.0f * (float(i) + 0.5f) / float(size) - 1.0f;
            t[1] = 1.0f - 2.0f * (float(j) + 0.5f) / float(size);
            t[2] = t[3] = 0.0f;
        }
    }
    const EnvironmentImage equirect = equirectangularFromAngularMap(angular, 200);
    const auto check = [&](float x, float y, float z, float wantU, float wantV) {
        const float *t = texelTowards(equirect, x, y, z);
        QVERIFY2(std::abs(t[0] - wantU) < 0.03f && std::abs(t[1] - wantV) < 0.03f,
                 qPrintable(QStringLiteral("(%1, %2, %3) read (%4, %5), want (%6, %7)")
                                .arg(x).arg(y).arg(z).arg(t[0]).arg(t[1]).arg(wantU).arg(wantV)));
    };
    check(0, 0, -1, 0.0f, 0.0f);   // straight ahead: the centre
    check(1, 0, 0, 0.5f, 0.0f);    // right, 90 degrees off: half way to the rim
    check(0, 1, 0, 0.0f, 0.5f);    // up
    check(-1, 0, 0, -0.5f, 0.0f);  // left
    check(0, -1, 0, 0.0f, -0.5f);  // down
}

void EnvironmentMapTests::equirectangularFileIsReadAsIs()
{
    const QString path = QDir(m_assets->path()).filePath(QStringLiteral("flat.hdr"));
    QVERIFY(writeHdr(path, 16, 8, 2.0f));
    EnvironmentImage image;
    QString error;
    QVERIFY2(loadEnvironmentImage(path, image, &error), qPrintable(error));
    QCOMPARE(image.width, 16);
    QCOMPARE(image.height, 8);
    QCOMPARE(image.rgba[0], 2.0f);
    QCOMPARE(image.rgba[4 * 77 + 2], 2.0f);
}

void EnvironmentMapTests::registryListsUserMapsAndReportsInvalidOnes()
{
    const QDir dir(QDir(m_assets->path()).filePath(QStringLiteral("environments")));
    QVERIFY(writeHdr(dir.filePath(QStringLiteral("my_sky.hdr")), 16, 8, 1.0f));
    QVERIFY(writeHdr(dir.filePath(QStringLiteral("probe.hdr")), 8, 8, 1.0f));
    QVERIFY(writeHdr(dir.filePath(QStringLiteral("cross.hdr")), 12, 16, 1.0f));
    QFile junk(dir.filePath(QStringLiteral("junk.hdr")));
    QVERIFY(junk.open(QIODevice::WriteOnly));
    junk.write("not an image");
    junk.close();

    EnvironmentRegistry &registry = EnvironmentRegistry::instance();
    registry.reload();
    const QStringList ids = registry.ids();
    QVERIFY(ids.contains(QStringLiteral("my_sky")));
    QVERIFY(ids.contains(QStringLiteral("probe")));
    QVERIFY(!ids.contains(QStringLiteral("cross")));
    QVERIFY(!ids.contains(QStringLiteral("junk")));
    QCOMPARE(registry.info(QStringLiteral("my_sky"))->name, QStringLiteral("My sky"));
    QVERIFY(!registry.info(QStringLiteral("my_sky"))->shipped);

    const QVector<EnvironmentLoadIssue> issues = registry.takeLoadIssues();
    QCOMPARE(issues.size(), 2);
    for (const EnvironmentLoadIssue &issue : issues)
        QVERIFY(!issue.shipped);
    QVERIFY(registry.takeLoadIssues().isEmpty());
}

void EnvironmentMapTests::unknownIdResolvesToAnInstalledMap()
{
    const QDir dir(QDir(m_assets->path()).filePath(QStringLiteral("environments")));
    QVERIFY(writeHdr(dir.filePath(QStringLiteral("only.hdr")), 16, 8, 1.0f));
    EnvironmentRegistry &registry = EnvironmentRegistry::instance();
    registry.reload();
    QCOMPARE(registry.resolve(QStringLiteral("only")), QStringLiteral("only"));
    const QString fallback = registry.resolve(QStringLiteral("not_installed"));
    QVERIFY(registry.info(fallback) != nullptr);
}

void EnvironmentMapTests::addFileCopiesIntoTheUserFolder()
{
    QTemporaryDir elsewhere;
    QVERIFY(elsewhere.isValid());
    const QString source = QDir(elsewhere.path()).filePath(QStringLiteral("added_map.hdr"));
    QVERIFY(writeHdr(source, 16, 8, 1.0f));

    EnvironmentRegistry &registry = EnvironmentRegistry::instance();
    QString error;
    QCOMPARE(registry.addFile(source, &error), QStringLiteral("added_map"));
    QVERIFY(QFile::exists(QDir(m_assets->path()).filePath(QStringLiteral("environments/added_map.hdr"))));
    QVERIFY(registry.ids().contains(QStringLiteral("added_map")));

    const QString bad = QDir(elsewhere.path()).filePath(QStringLiteral("wide.hdr"));
    QVERIFY(writeHdr(bad, 24, 8, 1.0f));
    QVERIFY(registry.addFile(bad, &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("24 x 8")));
    QVERIFY(!QFile::exists(QDir(m_assets->path()).filePath(QStringLiteral("environments/wide.hdr"))));
}

namespace {

EnvironmentImage imageFrom(int width, int height, const std::function<void(float, float, float, float *)> &radiance)
{
    EnvironmentImage img;
    img.width = width;
    img.height = height;
    img.rgba.resize(size_t(width) * height * 4);
    const float pi = 3.14159265358979f;
    for (int j = 0; j < height; ++j) {
        const float theta = pi * (float(j) + 0.5f) / float(height);
        for (int i = 0; i < width; ++i) {
            const float phi = 2.0f * pi * ((float(i) + 0.5f) / float(width) - 0.5f);
            float *t = &img.rgba[(size_t(j) * width + i) * 4];
            radiance(std::sin(theta) * std::sin(phi), std::cos(theta), -std::sin(theta) * std::cos(phi), t);
            t[3] = 1.0f;
        }
    }
    return img;
}

float irradiance(const EnvironmentLighting &lighting, float x, float y, float z, int channel = 0)
{
    const std::array<float, 9> basis = shIrradianceBasis(x, y, z);
    float sum = 0.0f;
    for (int k = 0; k < 9; ++k)
        sum += lighting.sh[k][channel] * basis[k];
    return sum;
}

} // namespace

// The furnace: under a uniform environment of radiance 1, a white diffuse surface sends back
// 1 whichever way it faces, and every pre-filtered level is 1 too.
void EnvironmentMapTests::constantEnvironmentLightsEverywhereAlike()
{
    const EnvironmentImage img = imageFrom(128, 64, [](float, float, float, float *t) {
        t[0] = t[1] = t[2] = 1.0f;
    });
    const EnvironmentLighting lighting = computeEnvironmentLighting(img, 16, 4);
    for (const auto &d : { std::array<float, 3> { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0.6f, -0.8f, 0 } })
        QVERIFY(std::abs(irradiance(lighting, d[0], d[1], d[2]) - 1.0f) < 0.01f);
    QCOMPARE(lighting.faces.size(), size_t(4 * 6));
    for (size_t f = 0; f < lighting.faces.size(); ++f) {
        for (size_t k = 0; k < lighting.faces[f].size(); k += 4)
            QVERIFY2(std::abs(lighting.faces[f][k] - 1.0f) < 0.01f,
                     qPrintable(QStringLiteral("level %1 face %2: %3").arg(f / 6).arg(f % 6).arg(lighting.faces[f][k])));
    }
}

// Radiance 1 from above, 0 from below: the irradiance of a white surface is 0.5 + 0.5 cos of
// its angle from up, which bands 0 and 1 hold exactly.
void EnvironmentMapTests::upperHemisphereIrradianceIsTheCosineLobe()
{
    const EnvironmentImage img = imageFrom(256, 128, [](float, float y, float, float *t) {
        t[0] = t[1] = t[2] = y > 0.0f ? 1.0f : 0.0f;
    });
    const EnvironmentLighting lighting = computeEnvironmentLighting(img, 4, 1);
    QVERIFY(std::abs(irradiance(lighting, 0, 1, 0) - 1.0f) < 0.01f);
    QVERIFY(std::abs(irradiance(lighting, 0, -1, 0)) < 0.01f);
    QVERIFY(std::abs(irradiance(lighting, 1, 0, 0) - 0.5f) < 0.01f);
    QVERIFY(std::abs(irradiance(lighting, 0, 0.5f, 0.866f) - 0.75f) < 0.01f);
}

// Each channel of the map holds a coordinate of the direction it is seen from, so a texel of
// the unfiltered level must read back its own direction.
void EnvironmentMapTests::cubeTexelsLookWhereTheEquirectangularMapDoes()
{
    const EnvironmentImage img = imageFrom(512, 256, [](float x, float y, float z, float *t) {
        t[0] = x + 2.0f;
        t[1] = y + 2.0f;
        t[2] = z + 2.0f;
    });
    const int size = 8;
    const EnvironmentLighting lighting = computeEnvironmentLighting(img, size, 1);
    for (int face = 0; face < 6; ++face) {
        for (int j = 0; j < size; ++j) {
            for (int i = 0; i < size; ++i) {
                const std::array<float, 3> d = cubeTexelDirection(face, float(i), float(j), size);
                const float *t = &lighting.faces[size_t(face)][(size_t(j) * size + i) * 4];
                for (int c = 0; c < 3; ++c)
                    QVERIFY2(std::abs(t[c] - 2.0f - d[c]) < 0.03f,
                             qPrintable(QStringLiteral("face %1 texel %2,%3 channel %4: %5 for %6")
                                            .arg(face).arg(i).arg(j).arg(c).arg(t[c] - 2.0f).arg(d[c])));
            }
        }
    }
    // The face table itself: each face's centre looks along its own axis
    const std::array<std::array<float, 3>, 6> axes { { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 },
                                                       { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } } };
    for (int face = 0; face < 6; ++face) {
        const std::array<float, 3> d = cubeTexelDirection(face, 3.5f, 3.5f, 8);
        for (int c = 0; c < 3; ++c)
            QVERIFY(std::abs(d[c] - axes[size_t(face)][c]) < 1e-5f);
    }
}

// The light gizmo's mirror ball samples the cube map on the CPU; a lookup off by a face or a
// flip would show a different sky from the view's.
void EnvironmentMapTests::cubeRadianceReadsTheTexelEachDirectionLooksAt()
{
    const int size = 8;
    EnvironmentLighting lighting;
    lighting.faceSize = size;
    lighting.levels = 1;
    for (int face = 0; face < 6; ++face) {
        std::vector<float> texels(size_t(size) * size * 4);
        for (int k = 0; k < size * size; ++k) {
            texels[size_t(k) * 4 + 0] = float(face);
            texels[size_t(k) * 4 + 1] = float(k % size);
            texels[size_t(k) * 4 + 2] = float(k / size);
        }
        lighting.faces.push_back(std::move(texels));
    }
    for (int face = 0; face < 6; ++face) {
        for (int j = 0; j < size; ++j) {
            for (int i = 0; i < size; ++i) {
                const std::array<float, 3> got =
                    cubeRadiance(lighting, 0, cubeTexelDirection(face, float(i), float(j), size));
                QVERIFY2(std::abs(got[0] - face) < 1e-3f && std::abs(got[1] - i) < 1e-3f
                             && std::abs(got[2] - j) < 1e-3f,
                         qPrintable(QStringLiteral("face %1 texel %2,%3 read %4 %5,%6")
                                        .arg(face).arg(i).arg(j)
                                        .arg(got[0]).arg(got[1]).arg(got[2])));
            }
        }
    }
}

QTEST_GUILESS_MAIN(EnvironmentMapTests)
#include "test_environmentmap.moc"
