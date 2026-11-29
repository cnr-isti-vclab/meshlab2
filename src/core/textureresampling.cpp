#include "textureresampling.h"

#include "pushpull.h"
#include "textureassociationutils.h"

#include <vcg/complex/algorithms/update/flag.h>
#include <vcg/complex/algorithms/update/topology.h>
#include <wrap/io_trimesh/io_mask.h>

#include <QFileInfo>
#include <QHash>
#include <QObject>
#include <QSet>

#include <array>
#include <cmath>
#include <map>
#include <set>

namespace TextureResampling {
namespace {

using Resampler = vcg::tri::TextureResampling<VCGMesh>;
constexpr int kRoleCount = 6;
const MeshIOTextureRole kRoles[kRoleCount] = { MeshIOTextureRole::BaseColor, MeshIOTextureRole::Normal,
    MeshIOTextureRole::Occlusion, MeshIOTextureRole::Roughness, MeshIOTextureRole::Metallic,
    MeshIOTextureRole::Emissive };
// What an uncovered texel holds until push-pull fills it: a value a texture is unlikely to hold
// (exact copies of a texel that happens to hold it would be filled over).
const QRgb kUnfilled = qRgba(255, 0, 255, 1);

// What a map holds where the old material had none: the value that changes nothing.
QRgb neutral(MeshIOTextureRole role)
{
    switch (role) {
    case MeshIOTextureRole::Normal: return qRgba(128, 128, 255, 255);
    case MeshIOTextureRole::Emissive: return qRgba(0, 0, 0, 255);
    default: return qRgba(255, 255, 255, 255);
    }
}

QString roleName(MeshIOTextureRole role)
{
    switch (role) {
    case MeshIOTextureRole::BaseColor: return QStringLiteral("basecolor");
    case MeshIOTextureRole::Normal: return QStringLiteral("normal");
    case MeshIOTextureRole::Occlusion: return QStringLiteral("occlusion");
    case MeshIOTextureRole::Roughness: return QStringLiteral("roughness");
    case MeshIOTextureRole::Metallic: return QStringLiteral("metallic");
    case MeshIOTextureRole::Emissive: return QStringLiteral("emissive");
    }
    return QString();
}

template<class Slot>
auto &refOf(Slot &slot, MeshIOTextureRole role)
{
    decltype(&slot.baseColorTexture) out = &slot.baseColorTexture;
    forEachTextureRef(slot, [&](MeshIOTextureRole r, auto &ref) {
        if (r == role)
            out = &ref;
    });
    return *out;
}

// The image a reference names, by asset, else by file; key says which image it is, so that
// references to one image read it once.
bool readRef(const Document::MeshEntry &entry, const MeshIOMaterialTextureRef &ref, QImage &image, QString &key,
             QString &error)
{
    QString path = ref.filePath.trimmed();
    if (ref.assetIndex >= 0 && ref.assetIndex < int(entry.textureAssets.size())) {
        const MeshIOTextureAsset &asset = entry.textureAssets[size_t(ref.assetIndex)];
        key = QStringLiteral("asset:%1").arg(ref.assetIndex);
        if (asset.hasImage()) {
            image = asset.image;
            return true;
        }
        if (!asset.sourcePath.trimmed().isEmpty())
            path = asset.sourcePath.trimmed();
    } else {
        key = QStringLiteral("file:") + QFileInfo(path).absoluteFilePath();
    }
    if (path.isEmpty()) {
        error = QObject::tr("Texture '%1' has no image and no file.").arg(ref.fileName);
        return false;
    }
    return TextureAssociationUtils::readImageFile(path, image, error);
}

// The texel of an image at texel coordinates (texel centres at whole numbers, rows from the
// bottom), the texture repeating.
QRgb texelAt(const QImage &image, int x, int y)
{
    const int w = image.width(), h = image.height();
    x = ((x % w) + w) % w;
    y = ((y % h) + h) % h;
    return reinterpret_cast<const QRgb *>(image.constScanLine(h - 1 - y))[x];
}

QRgb bilinear(const QImage &image, double x, double y)
{
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const double fx = x - x0, fy = y - y0;
    const QRgb p00 = texelAt(image, x0, y0), p10 = texelAt(image, x0 + 1, y0);
    const QRgb p01 = texelAt(image, x0, y0 + 1), p11 = texelAt(image, x0 + 1, y0 + 1);
    const auto mix = [&](int (*channel)(QRgb)) {
        return int(std::lround((channel(p00) * (1 - fx) + channel(p10) * fx) * (1 - fy)
                               + (channel(p01) * (1 - fx) + channel(p11) * fx) * fy));
    };
    return qRgba(mix(qRed), mix(qGreen), mix(qBlue), mix(qAlpha));
}

// A tangent-space normal's component turned by a texel-grid symmetry, on the stored byte: a
// component that changes sign is 255 - c, exactly.
int symmetricComponent(QRgb p, const vcg::Point2i &axis)
{
    const int c = axis[0] != 0 ? qRed(p) : qGreen(p);
    return (axis[0] + axis[1]) > 0 ? c : 255 - c;
}

// The texels around each chart, kDilation deep, take the value of a covered neighbour, as a
// baked texture's padding does: mipmaps then average a chart with itself, not with the next one,
// which push-pull's averages would blend in. Push-pull fills what lies further.
constexpr int kDilation = 4;
void dilate(QImage &image)
{
    const int w = image.width(), h = image.height();
    for (int pass = 0; pass < kDilation; ++pass) {
        const QImage before = image.copy();
        bool grew = false;
        for (int y = 0; y < h; ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < w; ++x) {
                if (line[x] != kUnfilled)
                    continue;
                for (const auto [dx, dy] : { std::pair(-1, 0), std::pair(1, 0), std::pair(0, -1), std::pair(0, 1),
                                             std::pair(-1, -1), std::pair(1, -1), std::pair(-1, 1), std::pair(1, 1) }) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                        continue;
                    const QRgb n = reinterpret_cast<const QRgb *>(before.constScanLine(ny))[nx];
                    if (n != kUnfilled) {
                        line[x] = n;
                        grew = true;
                        break;
                    }
                }
            }
        }
        if (!grew)
            break;
    }
}

vcg::Point3d decodeNormal(QRgb p)
{
    return vcg::Point3d(qRed(p) / 127.5 - 1.0, qGreen(p) / 127.5 - 1.0, qBlue(p) / 127.5 - 1.0);
}

QRgb encodeNormal(vcg::Point3d n, int alpha)
{
    n.Normalize();
    const auto byte = [](double v) { return int(std::lround(std::clamp((v + 1.0) * 127.5, 0.0, 255.0))); };
    return qRgba(byte(n[0]), byte(n[1]), byte(n[2]), alpha);
}

} // namespace

std::vector<OldWedges> captureParametrization(const VCGMesh &mesh)
{
    std::vector<OldWedges> old(mesh.face.size());
    if (!mesh.face.IsWedgeTexCoordEnabled())
        return old;
    for (size_t i = 0; i < mesh.face.size(); ++i) {
        const VCGFace &f = mesh.face[i];
        if (f.IsD())
            continue;
        for (int k = 0; k < 3; ++k)
            old[i].uv[k] = f.cWT(k).P();
        old[i].n = f.cWT(0).N();
    }
    return old;
}

bool resampleMaterials(Document::MeshEntry &entry, const std::vector<OldWedges> &old,
                       const std::function<QSize(int)> &newBaseSize, Report &report, QString &error,
                       const Document::MeshEntry *source)
{
    const Document::MeshEntry &from = source ? *source : entry;
    VCGMesh &mesh = entry.mesh;
    if (!mesh.face.IsWedgeTexCoordEnabled() || old.size() != mesh.face.size()) {
        error = QObject::tr("The layer has no texture coordinates to resample onto.");
        return false;
    }

    // The old materials: the layer's, or, for a layer with none, one per image.
    std::vector<MeshIOMaterialSlot> oldSlots = from.materialSet.entries;
    if (oldSlots.empty()) {
        for (int i = 0; i < Document::meshImageCount(from); ++i) {
            MeshIOMaterialSlot slot;
            slot.name = QObject::tr("Material %1").arg(i + 1);
            slot.baseColorTexture.fileName = Document::meshTextureDisplayName(from, i);
            slot.baseColorTexture.filePath = Document::meshTextureSourcePath(from, i);
            slot.baseColorTexture.assetIndex = i < int(from.textureAssets.size()) ? i : -1;
            oldSlots.push_back(slot);
        }
    }
    // Their images, each read once, in a form whose texels can be addressed directly.
    QHash<QString, QImage> images;
    std::vector<std::array<const QImage *, kRoleCount>> oldImages(oldSlots.size());
    std::vector<std::array<QString, kRoleCount>> oldKeys(oldSlots.size());
    for (size_t i = 0; i < oldSlots.size(); ++i) {
        for (int r = 0; r < kRoleCount; ++r) {
            oldImages[i][size_t(r)] = nullptr;
            const MeshIOMaterialTextureRef &ref = refOf(oldSlots[i], kRoles[r]);
            if (!ref.isValid())
                continue;
            QImage image;
            QString key;
            if (!readRef(from, ref, image, key, error))
                return false;
            if (!images.contains(key))
                images.insert(key, image.convertToFormat(QImage::Format_ARGB32));
            oldImages[i][size_t(r)] = &images[key];
            oldKeys[i][size_t(r)] = key;
        }
    }

    // The new slots: one per texture index the faces now use, made from the old materials of
    // their faces, the most common one giving its name and factors.
    int newCount = 0;
    for (const VCGFace &f : mesh.face)
        if (!f.IsD())
            newCount = std::max(newCount, int(f.cWT(0).N()) + 1);
    std::vector<std::map<int, int>> votes(static_cast<size_t>(newCount));
    for (size_t i = 0; i < mesh.face.size(); ++i) {
        const VCGFace &f = mesh.face[i];
        if (!f.IsD() && f.cWT(0).N() >= 0 && old[i].n >= 0 && old[i].n < int(oldSlots.size()))
            ++votes[size_t(f.cWT(0).N())][old[i].n];
    }
    std::vector<int> dominant(size_t(newCount), -1);
    for (int j = 0; j < newCount; ++j) {
        int best = 0;
        for (const auto &[slot, count] : votes[size_t(j)])
            if (count > best) {
                best = count;
                dominant[size_t(j)] = slot;
            }
        if (votes[size_t(j)].size() > 1) {
            QStringList names;
            for (const auto &vote : votes[size_t(j)])
                names << oldSlots[size_t(vote.first)].name;
            report.notes << QObject::tr("materials %1 now share one texture; %2's name and factors are kept.")
                                .arg(names.join(QStringLiteral(", ")), oldSlots[size_t(dominant[size_t(j)])].name);
        }
    }

    // The new images: for each new slot, one per kind of map any of its old materials had,
    // except that maps which read one image in every old material (glTF's metallic-roughness)
    // share one new image too. The base color first, as Document::meshImageCount wants.
    struct NewImage
    {
        QImage image;
        std::vector<float> coverage;   // the edge distance a texel was written at, -1 for none
        MeshIOTextureRole role;
        QString name;
    };
    std::vector<NewImage> newImages;
    std::vector<std::array<int, kRoleCount>> imageOf(static_cast<size_t>(newCount));
    std::vector<std::array<bool, kRoleCount>> writes(static_cast<size_t>(newCount));
    for (int j = 0; j < newCount; ++j) {
        imageOf[size_t(j)].fill(-1);
        writes[size_t(j)].fill(false);
        const int d = dominant[size_t(j)];
        if (d < 0)
            continue;
        const QImage *oldBase = oldImages[size_t(d)][0];
        QSize baseSize = newBaseSize ? newBaseSize(j) : QSize();
        if (!baseSize.isValid())
            baseSize = oldBase ? oldBase->size() : QSize(1024, 1024);
        std::map<QStringList, int> bySignature;
        for (int r = 0; r < kRoleCount; ++r) {
            QStringList signature;
            bool any = false;
            for (const auto &vote : votes[size_t(j)]) {
                signature << oldKeys[size_t(vote.first)][size_t(r)];
                any |= oldImages[size_t(vote.first)][size_t(r)] != nullptr;
            }
            if (!any && r != 0)
                continue;
            if (any && kRoles[r] != MeshIOTextureRole::Normal && bySignature.count(signature)) {
                imageOf[size_t(j)][size_t(r)] = bySignature[signature];
                continue;
            }
            QSize size = baseSize;
            if (const QImage *own = oldImages[size_t(d)][size_t(r)]; own && oldBase && r != 0)
                size = QSize(std::max(1, int(std::lround(double(baseSize.width()) * own->width() / oldBase->width()))),
                             std::max(1, int(std::lround(double(baseSize.height()) * own->height() / oldBase->height()))));
            NewImage image;
            image.image = QImage(size, QImage::Format_ARGB32);
            image.image.fill(kUnfilled);
            image.coverage.assign(size_t(size.width()) * size_t(size.height()), -1.0f);
            image.role = kRoles[r];
            image.name = QStringLiteral("%1_%2.png").arg(oldSlots[size_t(d)].name.trimmed(), roleName(kRoles[r]));
            imageOf[size_t(j)][size_t(r)] = int(newImages.size());
            writes[size_t(j)][size_t(r)] = true;
            bySignature[signature] = int(newImages.size());
            newImages.push_back(std::move(image));
        }
    }

    // The texture-space borders, for the band just outside each chart; the faces' own flags and
    // adjacency are put back afterwards.
    std::vector<int> flags;
    flags.reserve(mesh.face.size());
    for (const VCGFace &f : mesh.face)
        flags.push_back(f.cFlags());
    const bool hadFF = mesh.face.IsFFAdjacencyEnabled();
    if (!hadFF)
        mesh.face.EnableFFAdjacency();
    vcg::tri::UpdateTopology<VCGMesh>::FaceFaceFromTexCoord(mesh);
    vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(mesh);

    bool neutralFilled = false;
    for (int r = 0; r < kRoleCount; ++r) {
        const MeshIOTextureRole role = kRoles[r];
        const VCGFace *framedFace = nullptr;
        vcg::Point3d tangents[4];   // old tangent, old bitangent, new tangent, new bitangent
        bool framed = false;
        vcg::Point3d faceNormal;
        Resampler::Resample(
            mesh, old,
            [&](int j) {
                const int k = j < newCount && writes[size_t(j)][size_t(r)] ? imageOf[size_t(j)][size_t(r)] : -1;
                return k < 0 ? vcg::Point2i(0, 0)
                             : vcg::Point2i(newImages[size_t(k)].image.width(), newImages[size_t(k)].image.height());
            },
            [&](int i) {
                const QImage *image = i < int(oldSlots.size()) ? oldImages[size_t(i)][size_t(r)] : nullptr;
                return image ? vcg::Point2i(image->width(), image->height()) : vcg::Point2i(1, 1);
            },
            [&](const Resampler::Texel &t) {
                NewImage &dst = newImages[size_t(imageOf[size_t(t.newIndex)][size_t(r)])];
                const int w = dst.image.width(), h = dst.image.height();
                const int x = t.newTexel[0], y = h - 1 - t.newTexel[1];
                if (x < 0 || y < 0 || x >= w || y >= h)
                    return;
                float &covered = dst.coverage[size_t(y) * size_t(w) + size_t(x)];
                if (covered >= 0 && (t.edgeDist > 0 && covered <= float(t.edgeDist)))
                    return;
                const QImage *src = t.oldIndex < int(oldSlots.size()) ? oldImages[size_t(t.oldIndex)][size_t(r)] : nullptr;
                QRgb value;
                if (!src) {
                    value = neutral(role);
                    neutralFilled = true;
                } else if (t.exact) {
                    const QRgb p = texelAt(*src, int(t.oldTexel[0]), int(t.oldTexel[1]));
                    value = role != MeshIOTextureRole::Normal ? p
                        : qRgba(symmetricComponent(p, t.axis[0]), symmetricComponent(p, t.axis[1]), qBlue(p), qAlpha(p));
                    ++report.exactTexels;
                } else {
                    value = bilinear(*src, t.oldTexel[0], t.oldTexel[1]);
                    ++report.sampledTexels;
                    if (role == MeshIOTextureRole::Normal) {
                        // Decoded in the face's old tangent frame, encoded in its new one.
                        if (framedFace != t.face) {
                            framedFace = t.face;
                            faceNormal = vcg::Point3d::Construct(vcg::NormalizedTriangleNormal(*t.face));
                            const size_t fi = size_t(vcg::tri::Index(mesh, t.face));
                            vcg::Point2d oldUv[3], newUv[3];
                            for (int k = 0; k < 3; ++k) {
                                oldUv[k] = vcg::Point2d::Construct(old[fi].uv[k]);
                                newUv[k] = vcg::Point2d::Construct(t.face->cWT(k).P());
                            }
                            vcg::Point3f n = vcg::Point3f::Construct(faceNormal), ot, ob, nt, nb;
                            vcg::Point2f ou[3], nu[3];
                            for (int k = 0; k < 3; ++k) {
                                ou[k] = vcg::Point2f::Construct(oldUv[k]);
                                nu[k] = vcg::Point2f::Construct(newUv[k]);
                            }
                            framed = Resampler::TangentFrame(*t.face, ou, n, ot, ob)
                                && Resampler::TangentFrame(*t.face, nu, n, nt, nb);
                            tangents[0] = vcg::Point3d::Construct(ot);
                            tangents[1] = vcg::Point3d::Construct(ob);
                            tangents[2] = vcg::Point3d::Construct(nt);
                            tangents[3] = vcg::Point3d::Construct(nb);
                        }
                        if (framed) {
                            const vcg::Point3d m = decodeNormal(value);
                            const vcg::Point3d object = tangents[0] * m[0] + tangents[1] * m[1] + faceNormal * m[2];
                            value = encodeNormal(
                                vcg::Point3d(object * tangents[2], object * tangents[3], object * faceNormal), qAlpha(value));
                        }
                    }
                }
                reinterpret_cast<QRgb *>(dst.image.scanLine(y))[x] = value;
                covered = float(t.edgeDist);
            });
    }

    for (size_t i = 0; i < mesh.face.size(); ++i)
        mesh.face[i].Flags() = flags[i];
    if (hadFF)
        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
    else
        mesh.face.DisableFFAdjacency();
    if (neutralFilled)
        report.notes << QObject::tr("faces whose material lacked a map share one with materials that have it: "
                                    "theirs is neutral there.");

    // The new materials and images: base colors first, in slot order, then the other maps.
    std::vector<int> assetIndex(newImages.size(), -1);
    std::vector<MeshIOTextureAsset> assets;
    QSet<QString> takenNames;
    const auto place = [&](int k) {
        if (assetIndex[size_t(k)] >= 0)
            return;
        NewImage &image = newImages[size_t(k)];
        dilate(image.image);
        vcg::PullPush(image.image, kUnfilled);
        QString name = image.name;
        for (int n = 1; takenNames.contains(name); ++n)
            name = QStringLiteral("%1_%2.png").arg(QFileInfo(image.name).completeBaseName()).arg(n);
        takenNames.insert(name);
        assetIndex[size_t(k)] = int(assets.size());
        assets.push_back(TextureAssociationUtils::makeTextureAssetFromImage(image.image, name));
    };
    for (int j = 0; j < newCount; ++j)
        if (imageOf[size_t(j)][0] >= 0)
            place(imageOf[size_t(j)][0]);
    for (int j = 0; j < newCount; ++j)
        for (int r = 1; r < kRoleCount; ++r)
            if (imageOf[size_t(j)][size_t(r)] >= 0)
                place(imageOf[size_t(j)][size_t(r)]);

    std::vector<MeshIOMaterialSlot> newSlots(static_cast<size_t>(newCount));
    for (int j = 0; j < newCount; ++j) {
        const int d = dominant[size_t(j)];
        MeshIOMaterialSlot &slot = newSlots[size_t(j)];
        if (d >= 0)
            slot = oldSlots[size_t(d)];
        forEachTextureRef(slot, [&](MeshIOTextureRole, MeshIOMaterialTextureRef &ref) { ref = MeshIOMaterialTextureRef(); });
        for (int r = 0; r < kRoleCount; ++r) {
            const int k = imageOf[size_t(j)][size_t(r)];
            if (k < 0)
                continue;
            MeshIOMaterialTextureRef &ref = refOf(slot, kRoles[r]);
            ref.assetIndex = assetIndex[size_t(k)];
            ref.fileName = assets[size_t(ref.assetIndex)].name;
            ref.channel = d >= 0 ? refOf(oldSlots[size_t(d)], kRoles[r]).channel : MeshIOTextureChannel::RGB;
        }
    }
    entry.textureAssets = std::move(assets);
    entry.materialSet.entries = std::move(newSlots);
    entry.materialSet.textureAssets.clear();
    TextureAssociationUtils::rebuildLegacyTextureAssociation(entry);
    return true;
}

ParametrizationChange beginParametrizationChange(const Document::MeshEntry &entry, bool resampleWanted)
{
    ParametrizationChange change;
    change.hadTextures = (entry.ioMask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD) && entry.mesh.face.IsWedgeTexCoordEnabled()
        && Document::meshImageCount(entry) > 0;
    change.resample = change.hadTextures && resampleWanted;
    if (change.resample)
        change.old = captureParametrization(entry.mesh);
    return change;
}

bool finishParametrizationChange(Document::MeshEntry &entry, const ParametrizationChange &change,
                                 const std::function<QSize(int)> &newBaseSize, QStringList &info, QString &error)
{
    if (!change.hadTextures)
        return true;
    ++entry.materialRevision;
    if (!change.resample) {
        const QString dropped = TextureAssociationUtils::resetTextureAssociations(entry, {});
        info << QObject::tr("Removed the textures, which the new coordinates no longer fit%1.")
                    .arg(dropped.isEmpty() ? QString() : QStringLiteral("; ") + dropped);
        return true;
    }
    Report report;
    if (!resampleMaterials(entry, change.old, newBaseSize, report, error))
        return false;
    info << QObject::tr("Resampled the textures onto the new coordinates: %1 texels copied exactly, %2 sampled.")
                .arg(report.exactTexels).arg(report.sampledTexels);
    info << report.notes;
    return true;
}

} // namespace TextureResampling
