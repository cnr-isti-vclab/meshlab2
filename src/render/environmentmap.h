#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <array>
#include <memory>
#include <vector>

// An environment map: a high-dynamic-range picture of everything around the scene, drawn
// behind it and lighting the PBR material. Files are Radiance .hdr images, either
// equirectangular (latitude-longitude, twice as wide as tall) or angular maps (Debevec's
// light-probe format, square), which are converted on load.
//
// Direction convention of the equirectangular image, the one every consumer samples by: the
// top row is +Y (up), the bottom row -Y; the middle column looks along -Z, and the column
// grows towards +X, so u = 0.5 + atan2(x, -z) / 2pi and v = acos(y) / pi.

struct EnvironmentMapInfo {
    QString id;       // the file name without its extension
    QString name;     // for display
    QString path;
    bool shipped = false;
    QString attribution; // shipped maps only, from the catalogue
};

// Linear radiance, RGBA, rows from the top, equirectangular.
struct EnvironmentImage {
    int width = 0;
    int height = 0;
    std::vector<float> rgba;
};

struct EnvironmentLoadIssue {
    QString message;
    // A shipped map failing means a broken installation, not a bad file of the user's.
    bool shipped = false;
};

// Reads an environment file and returns it equirectangular. False, with `error` set, when the
// file cannot be read or is neither equirectangular nor an angular map.
bool loadEnvironmentImage(const QString &path, EnvironmentImage &out, QString *error = nullptr);

// The angular map (Debevec's light-probe mapping: the image centre looks along -Z, the rim
// along +Z, the radius proportional to the angle from -Z) resampled to an equirectangular
// image `outHeight` rows tall. Exposed for its test.
EnvironmentImage equirectangularFromAngularMap(const EnvironmentImage &angular, int outHeight);

// What the PBR material is lit with, computed once per map (computeEnvironmentLighting):
//
// - Diffuse: the irradiance as 9 spherical-harmonic coefficients (bands 0 to 2), already
//   convolved with the clamped cosine and divided by pi, so that sum_k sh[k] * Y_k(n) is the
//   radiance a white Lambertian surface facing n sends back. Y_k are the real basis functions
//   in the order 1, y, z, x, xy, yz, 3z^2 - 1, xz, x^2 - y^2 with their usual constants
//   (shIrradianceBasis), in the map's own frame.
// - Specular: a cubemap whose mip level m is the map pre-filtered with the GGX lobe of
//   perceptual roughness m / (levels - 1), with the normal, the view and the reflection taken
//   equal (the split-sum approximation). Level 0 is the map itself, resampled.
//
// Faces are in QRhi's layer order +X, -X, +Y, -Y, +Z, -Z, each RGBA, rows from the top, laid
// out as a GPU samples a cube map (cubeTexelDirection).
struct EnvironmentLighting {
    std::array<std::array<float, 3>, 9> sh {};
    int faceSize = 0;
    int levels = 0;
    // faces[level * 6 + face], (faceSize >> level)^2 texels each.
    std::vector<std::vector<float>> faces;
};

// The 9 basis functions of EnvironmentLighting::sh at the unit direction (x, y, z).
std::array<float, 9> shIrradianceBasis(float x, float y, float z);

// The direction a cube map's texel (i, j) of `face` looks along, (i, j) counted from the
// top-left of the face in texels of a face `size` wide. Exposed for its test.
std::array<float, 3> cubeTexelDirection(int face, float i, float j, int size);

// The radiance of `lighting`'s cube map level `level` in the unit direction `d` (the map's
// frame), bilinear within the face it falls on; the inverse of cubeTexelDirection. Black when
// the lighting is empty.
std::array<float, 3> cubeRadiance(const EnvironmentLighting &lighting, int level,
                                  const std::array<float, 3> &d);

// The radiance of a map in any direction, averaged over a cone of a given solid angle: a
// lookup that stands for many directions (one of a few dozen rays, say) reads a level of a
// box-filtered pyramid whose texels are that wide, instead of the one texel the direction hits.
class EnvironmentSampler
{
public:
    explicit EnvironmentSampler(const EnvironmentImage &image);
    // `direction` is a unit vector in the map's frame; `solidAngle` in steradians.
    std::array<float, 3> radiance(const std::array<float, 3> &direction, float solidAngle) const;

private:
    std::vector<EnvironmentImage> m_pyramid;
    float m_texelSolidAngle = 0.0f;
};

// Linear radiance to an 8-bit display value, as the view shows it: Narkowicz's ACES fit, then
// the 1/2.2 power (shaders/pbr_environment.glsl, linearToDisplay).
float linearToDisplay(float linear);

EnvironmentLighting computeEnvironmentLighting(
    const EnvironmentImage &image, int faceSize = 128, int levels = 6);

// The maps MeshLab knows about: the shipped ones (AssetFolders::shippedDir("environments"),
// named by the catalogue environments.json beside them), then the user's
// (AssetFolders::userDir("environments")), which replace a shipped map of the same id.
// Folders are scanned lazily and again on reload(); only the file headers are read.
class EnvironmentRegistry
{
public:
    static EnvironmentRegistry &instance();

    void reload();

    QStringList ids() const;
    const EnvironmentMapInfo *info(const QString &id) const;
    // `id` itself when known; otherwise the default map's id, or empty when there is none.
    QString resolve(const QString &id) const;

    // Copies `sourcePath` into the user folder, rescans and returns the new map's id; empty,
    // with `error` set, when the file is not a usable environment or cannot be copied.
    QString addFile(const QString &sourcePath, QString *error = nullptr);

    // Diagnostics from scanning, drained by whoever can show them (see ColorMapRegistry).
    QVector<EnvironmentLoadIssue> takeLoadIssues();

    // The lighting of map `id`, computed on first use and kept, so that every view and every
    // capture shares it; null, with `error` set, when the file cannot be read.
    std::shared_ptr<const EnvironmentLighting> lighting(const QString &id, QString *error = nullptr);

private:
    EnvironmentRegistry() = default;
    void ensureLoaded() const;
    void scanFolder(const QString &dirPath, bool shipped);

    mutable bool m_loaded = false;
    QVector<EnvironmentMapInfo> m_maps;
    // By file path: an id names another file once the user adds one of the same name.
    QHash<QString, std::shared_ptr<const EnvironmentLighting>> m_lighting;
    QVector<EnvironmentLoadIssue> m_loadIssues;
};
