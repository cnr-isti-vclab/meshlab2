#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <vector>

// An environment map: a high-dynamic-range picture of everything around the scene, drawn
// behind it and (later) lighting it. Files are Radiance .hdr images, either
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

private:
    EnvironmentRegistry() = default;
    void ensureLoaded() const;
    void scanFolder(const QString &dirPath, bool shipped);

    mutable bool m_loaded = false;
    QVector<EnvironmentMapInfo> m_maps;
    QVector<EnvironmentLoadIssue> m_loadIssues;
};
