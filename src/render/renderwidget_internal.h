#pragma once

#include "meshgpuresourcecache.h"
#include "renderingsettings.h"
#include "vcgmesh.h"
#include <QFile>
#include <QMatrix3x3>
#include <QMatrix4x4>
#include <QRect>
#include <QSize>
#include <QtGlobal>
#include <algorithm>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

#include <QDir>

namespace RenderWidgetInternal {

// The eight corners of a layer's bounding box, carried through the layer matrix.
inline std::array<QVector3D, 8> worldBoxCorners(const vcg::Box3f &box, const QMatrix4x4 &transform)
{
    std::array<QVector3D, 8> corners;
    for (int i = 0; i < 8; ++i) {
        const vcg::Point3f p = box.P(i);
        const QVector4D t = transform * QVector4D(p[0], p[1], p[2], 1.0f);
        corners[size_t(i)] = std::abs(t.w()) > 1e-8f ? t.toVector3DAffine() : t.toVector3D();
    }
    return corners;
}

inline QString normalizeTexturePath(const QString &path)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed())).toLower();
}

inline QShader loadShader(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        qWarning("Failed to open shader: %s", qPrintable(path));
        return {};
    }
    return QShader::fromSerialized(f.readAll());
}

inline constexpr int kUbufSize = 432; // vec4 qualityMap at 384, edgeQualityMap at 400, pbrMaterial at 416
inline constexpr int kUbufFloatCount = kUbufSize / sizeof(float);
inline constexpr int kUbufBBoxColorOffset = 176 / sizeof(float);
inline constexpr int kUbufPointColorOffset = 192 / sizeof(float);
inline constexpr int kUbufPointParamsOffset = 208 / sizeof(float);
inline constexpr int kUbufWireColorOffset = 224 / sizeof(float);
inline constexpr int kUbufWireParamsOffset = 240 / sizeof(float);
inline constexpr int kUbufFillColorOffset = 256 / sizeof(float);
inline constexpr int kUbufLightingParamsOffset = 272 / sizeof(float);
inline constexpr int kUbufEdgeColorOffset = 288 / sizeof(float);
inline constexpr int kUbufMaterialFlagsOffset = 304 / sizeof(float);  // was kUbufPbrMapUsageOffset
inline constexpr int kUbufMaterialParamsOffset = 320 / sizeof(float); // was kUbufPbrParamsOffset
inline constexpr int kUbufLightDirOffset = 336 / sizeof(float);        // vec4 lightDir (view-space, w unused)
// The clipping plane, in the drawn mesh's OWN local space -- xyz is the normal and w the
// offset, so a vertex survives when dot(vec4(position, 1), clipPlane) >= 0. All zero means
// no clipping. It lives in the per-mesh slice because it is per-mesh data: one world plane
// becomes a different local plane for every layer transform.
inline constexpr int kUbufClipPlaneOffset = 352 / sizeof(float);
// rgb = the colour of the band where the surface meets the clipping plane, a = its width
// in pixels. Zero width leaves the band undrawn.
inline constexpr int kUbufClipRimOffset = 368 / sizeof(float);
// How a raw scalar becomes a color map coordinate, t = clamp(q * scale + offset):
// (scale, offset) for per-vertex values in xy, for per-face values in zw
// (RenderWidget::qualityMapping). Only the shaders that sample the color map declare it.
inline constexpr int kUbufQualityMapOffset = 384 / sizeof(float);
// The same for per-edge values, in xy; only the edge shaders declare it.
inline constexpr int kUbufEdgeQualityMapOffset = 400 / sizeof(float);
// The PBR material's metallic: x the factor, y 0 or 1 + the channel of the roughness texture
// that holds it (MainUbufMaterialOverrides). Only the fill shaders declare it.
inline constexpr int kUbufPbrMaterialOffset = 416 / sizeof(float);
inline constexpr int kFillVertexStrideFloats = MeshGpuResourceCache::kFillVertexStrideFloats;
inline constexpr int kPointsVertexStrideFloats = 11;
inline constexpr int kMaskMorphUbufSize = 16;
inline constexpr int kMaskDebugUbufSize = 16;
inline constexpr int kOutlineExtractUbufSize = 16;
inline constexpr int kOutlineUbufSize = 48;
inline constexpr int kRasterBackplateUbufSize = 32; // vec4 rect + vec4 params
inline constexpr int kRasterProjectedUbufSize = 80; // mat4 mvp + vec4 color
inline constexpr int kRasterProjectedVertexStrideFloats = 3;
// The camera glyph of a raster: a pyramid (8 segments) or, orthographic, a box (12).
inline constexpr int kRasterProjectedMaxVertexCount = 24;
// Sentinel raster indices on a SceneRasterProjectedDrawItem: the line-gizmo pipeline is
// shared, and the index says which gizmo it is drawing and therefore what colour.
inline constexpr int kViewFrustumGizmoRasterIndex = -1;
inline constexpr int kClipPlaneGizmoRasterIndex = -2;
// The stencil starts every frame at this value rather than at zero, so the solid-cut
// winding count can go negative without wrapping into the range the cap tests for: the
// cap is drawn where the count is above the bias, i.e. where more surfaces behind the
// plane face away from the camera than towards it.
inline constexpr quint32 kSolidCutStencilBias = 128;
// mat4 mvp + vec4 color + vec4 clipPlane + vec4 viewport (xy = 1 / its size in pixels, which
// points drawn as quads need)
inline constexpr int kDecoratorUbufSize = 112;
inline constexpr int kDecoratorFatUbufSize = 112; // + vec4(width, invW, invH, _) + vec4 clipPlane
inline constexpr int kDecoratorClipPlaneOffset = 80 / sizeof(float);
inline constexpr int kDecoratorFatClipPlaneOffset = 96 / sizeof(float);
inline constexpr int kToolLineUbufSize = 96;
inline constexpr int kDecoratorSlotVertexNormals = 0;
inline constexpr int kDecoratorSlotFaceNormals = 1;
inline constexpr int kDecoratorSlotBoundaryEdges = 2;
inline constexpr int kDecoratorSlotTextureSeams = 3;
inline constexpr int kDecoratorSlotNonManifoldEdges = 4;
inline constexpr int kDecoratorSlotNonManifoldVertices = 5;
inline constexpr int kDecoratorSlotCurvaturePD1 = 6;
inline constexpr int kDecoratorSlotCurvaturePD2 = 7;
inline constexpr int kDecoratorSlotCount = 8;
inline constexpr int kGridUbufSize = 192; // mat4 mvp + eight vec4: two axes, centre+radius, levels, two axis colours, strengths+axis width, line colour
inline constexpr int kTrackballGizmoUbufSize = 96; // mat4 mvp + vec4(center.xyz, radius) + vec4(camera.xyz, backShade)
inline constexpr int kTrackballGizmoSteps = 96;
inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kImageViewMinZoom = 0.05f;
inline constexpr float kImageViewMaxZoom = 5000.0f;

inline QVector4D fitImageRectNdc(const QSize &imageSize, const QSize &targetSize)
{
    if (imageSize.width() <= 0 || imageSize.height() <= 0
        || targetSize.width() <= 0 || targetSize.height() <= 0) {
        return QVector4D(0.0f, 0.0f, 1.0f, 1.0f);
    }

    const float imageAspect = float(imageSize.width()) / float(imageSize.height());
    const float targetAspect = float(targetSize.width()) / float(targetSize.height());
    float halfW = 1.0f;
    float halfH = 1.0f;
    if (imageAspect > targetAspect)
        halfH = targetAspect / imageAspect;
    else
        halfW = imageAspect / targetAspect;
    return QVector4D(0.0f, 0.0f, halfW, halfH);
}

inline QVector4D rasterViewRectNdc(
    const QSize &imageSize,
    const QSize &targetSize,
    float zoom,
    const QVector2D &pan)
{
    const QVector4D fitRect = fitImageRectNdc(imageSize, targetSize);
    const float halfW = fitRect.z() * qMax(1e-6f, zoom);
    const float halfH = fitRect.w() * qMax(1e-6f, zoom);
    return QVector4D(
        halfW * (1.0f - 2.0f * pan.x()),
        halfH * (2.0f * pan.y() - 1.0f),
        halfW,
        halfH);
}

inline QMatrix4x4 rasterViewClipMatrix(
    const QSize &imageSize,
    const QSize &targetSize,
    float zoom,
    const QVector2D &pan)
{
    const QVector4D rect = rasterViewRectNdc(imageSize, targetSize, zoom, pan);
    QMatrix4x4 transform;
    transform.setToIdentity();
    transform.translate(rect.x(), rect.y(), 0.0f);
    transform.scale(rect.z(), rect.w(), 1.0f);
    return transform;
}

// The point size as the shaders read it from pointParams.x: a positive diameter in pixels,
// or minus a diameter in mesh units, which the vertex shader projects per point.
inline float encodedPointSize(const PerMeshRenderSettings &settings)
{
    return (settings.pointSizeObjectSpace && settings.pointObjectSize > 0.0f)
        ? -settings.pointObjectSize
        : settings.pointSize;
}

struct MainStyleUbufKey {
    QColor bboxWireColor;
    QColor pointColor;
    float pointSize = 0.0f;
    QColor wireColor;
    float wireSize = 0.0f;
    QColor fillColor;
    bool pointLighting = false;
    bool wireLighting = false;
    bool fillLighting = false;
    FillBackLighting fillBackLighting = FillBackLighting::Single;
    FillMaterial fillMaterial = FillMaterial::Plain;
    PbrFillParams fillPbr;
    PlainFillParams fillPlain;
    QColor edgeColor;
    float edgeSize = 0.0f;

    bool operator==(const MainStyleUbufKey &other) const
    {
        return bboxWireColor == other.bboxWireColor
            && pointColor == other.pointColor
            && pointSize == other.pointSize
            && wireColor == other.wireColor
            && wireSize == other.wireSize
            && fillColor == other.fillColor
            && pointLighting == other.pointLighting
            && wireLighting == other.wireLighting
            && fillLighting == other.fillLighting
            && fillBackLighting == other.fillBackLighting
            && fillMaterial == other.fillMaterial
            && fillPbr == other.fillPbr
            && fillPlain == other.fillPlain
            && edgeColor == other.edgeColor
            && edgeSize == other.edgeSize;
    }
};

struct MainUbufMaterialOverrides {
    float normalScale = 1.0f;
    float occlusionStrength = 1.0f;
    float roughnessFactor = 1.0f;
    // The channel a roughness texture is read from (MeshIOTextureChannel: 0 the mean of R, G and
    // B, 1 R, 2 G, 3 B, 4 A), added to the roughness flag as 8 times its value (the source takes 0 to 5).
    int roughnessChannel = 0;
    // The material's metallic factor, and the channel of its roughness texture that holds the
    // metallic too (MeshIOTextureChannel), or -1 when no texture does.
    float metallicFactor = 0.0f;
    int metallicChannel = -1;
    // The layer's scalar multiplies the metallic (FillPbrTextureSource::Scalar)
    bool metallicFromScalar = false;
    QColor fillColorOverride = QColor(); // invalid = no override, use settings.fillColor
};

inline MainStyleUbufKey mainStyleUbufKeyFromSettings(
    const PerMeshRenderSettings &settings,
    bool includeLighting = true)
{
    MainStyleUbufKey key;
    key.bboxWireColor = settings.bboxWireColor;
    key.pointColor = settings.pointColor;
    key.pointSize = encodedPointSize(settings);
    key.wireColor = settings.wireColor;
    key.wireSize = settings.wireSize;
    key.fillColor = settings.fillColor;
    key.pointLighting = includeLighting ? settings.pointLighting : false;
    key.wireLighting = includeLighting ? settings.wireLighting : false;
    key.fillLighting = includeLighting ? settings.fillLighting : false;
    key.fillBackLighting = settings.fillBackLighting;
    key.fillMaterial = settings.fillMaterial;
    key.fillPbr = settings.fillPbr;
    key.fillPlain = settings.fillPlain;
    key.edgeColor = settings.edgeColor;
    key.edgeSize = settings.edgeSize;
    return key;
}

inline void writeMainMatricesToUbuf(
    float *ubufData,
    const QMatrix4x4 &mvp,
    const QMatrix4x4 &modelView,
    const QMatrix3x3 &normalMat)
{
    std::memcpy(ubufData, mvp.constData(), 16 * sizeof(float));
    std::memcpy(ubufData + 16, modelView.constData(), 16 * sizeof(float));

    const float *n = normalMat.constData();
    ubufData[32] = n[0]; ubufData[33] = n[1]; ubufData[34] = n[2]; ubufData[35] = 0.0f;
    ubufData[36] = n[3]; ubufData[37] = n[4]; ubufData[38] = n[5]; ubufData[39] = 0.0f;
    ubufData[40] = n[6]; ubufData[41] = n[7]; ubufData[42] = n[8]; ubufData[43] = 0.0f;
}

// QRhi takes OpenGL-style viewports, measured from the bottom-left of the render target,
// while every rectangle in the widget is measured from the top-left. The two agree for a
// viewport covering the whole target, which is why nothing had to convert until the view
// could be split into tiles.
// Colour of the gaps between tiles, which is what frames them: the pass clears the whole
// target to it and each tile then paints its own background inside its own viewport.
//
// Derived from the backdrop rather than configured, so it stays visible whatever the
// gradient is set to -- a fixed grey disappears against a grey background, and darkening
// disappears against a dark one. Pushing away from the backdrop's own luminance always
// leaves a line you can see without it shouting.
inline QColor tileFrameColorFor(const QColor &bottom, const QColor &top)
{
    const auto mid = [](qreal a, qreal b) { return 0.5 * (a + b); };
    const qreal r = mid(bottom.redF(), top.redF());
    const qreal g = mid(bottom.greenF(), top.greenF());
    const qreal b = mid(bottom.blueF(), top.blueF());
    const qreal luminance = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    const qreal towards = (luminance > 0.45) ? 0.0 : 1.0; // black against light, white against dark
    constexpr qreal kAmount = 0.28;
    return QColor::fromRgbF(
        r + (towards - r) * kAmount,
        g + (towards - g) * kAmount,
        b + (towards - b) * kAmount);
}

inline QRhiViewport rhiViewportFor(const QRect &rect, const QSize &targetPixelSize)
{
    return QRhiViewport(
        float(rect.x()),
        float(targetPixelSize.height() - rect.y() - rect.height()),
        float(qMax(1, rect.width())),
        float(qMax(1, rect.height())));
}

// Whether a projection matrix is orthographic: its last row is (0, 0, 0, 1), where a
// perspective one has (0, 0, -1, 0). Read from the matrix rather than from the camera that
// made it, so it holds for whichever camera -- the trackball's, a raster's -- built it.
inline bool isOrthographicProjection(const QMatrix4x4 &proj)
{
    return std::abs(proj(3, 3)) > 0.5f;
}

// A backdrop record (shaders/scene_background.frag): two colours, a matrix and two vectors.
constexpr int kBackdropRecordFloats = 32;
// Loupes beyond these draw their backdrop with the view's record.
constexpr int kBackdropLoupeRecords = 4;

// The environment lighting the PBR material reads (shaders/pbr_environment.glsl): 9 SH
// coefficients, a matrix and a vector, at binding 6, and the pre-filtered cube map at binding 7,
// one mip level per roughness step.
constexpr int kEnvironmentLightFloats = 9 * 4 + 16 + 4;
constexpr int kEnvironmentCubeSize = 128;
constexpr int kEnvironmentCubeLevels = 6;

// A fill below full opacity is drawn after the opaque ones, blended, see FillTransparency.
inline bool fillIsTransparent(const PerMeshRenderSettings &settings)
{
    return settings.fillOpacity < 1.0f;
}

// Radiance scaling belongs to the plain material; PBR does not use it. It is the same switch for
// a layer's filled surface and its points.
inline bool usesRadianceScaling(const PerMeshRenderSettings &settings)
{
    return settings.fillMaterial == FillMaterial::Plain && settings.fillPlain.radianceScaling;
}

// The height of a view, in pixels, at which the resolution bias leaves the gain as it is.
inline constexpr float kRadianceScalingReferenceHeight = 1000.0f;

// The gain the shaders take. The curvature is measured in pixels, so on a view twice as high the
// same surface reads half as curved; the resolution bias scales the gain back up by
// (height / reference) ^ bias.
inline float radianceScalingGain(const PerMeshRenderSettings &settings, const QSize &pixelSize)
{
    const PlainFillParams &plain = settings.fillPlain;
    const float height = float(std::max(pixelSize.height(), 1));
    return plain.rsEnhancement
        * std::pow(height / kRadianceScalingReferenceHeight, plain.rsResolutionBias);
}

inline void writeMainStyleToUbuf(
    float *ubufData,
    const PerMeshRenderSettings &settings,
    const QSize &pixelSize,
    bool enableLighting,
    const QVector3D &lightDir = QVector3D(0.0f, 0.0f, 1.0f),
    bool orthographic = false)
{
    ubufData[kUbufBBoxColorOffset + 0] = settings.bboxWireColor.redF();
    ubufData[kUbufBBoxColorOffset + 1] = settings.bboxWireColor.greenF();
    ubufData[kUbufBBoxColorOffset + 2] = settings.bboxWireColor.blueF();
    ubufData[kUbufBBoxColorOffset + 3] = settings.bboxWireColor.alphaF();

    ubufData[kUbufPointColorOffset + 0] = settings.pointColor.redF();
    ubufData[kUbufPointColorOffset + 1] = settings.pointColor.greenF();
    ubufData[kUbufPointColorOffset + 2] = settings.pointColor.blueF();
    ubufData[kUbufPointColorOffset + 3] = settings.pointColor.alphaF();
    ubufData[kUbufPointParamsOffset + 0] = encodedPointSize(settings);

    ubufData[kUbufWireColorOffset + 0] = settings.wireColor.redF();
    ubufData[kUbufWireColorOffset + 1] = settings.wireColor.greenF();
    ubufData[kUbufWireColorOffset + 2] = settings.wireColor.blueF();
    // Wire pass is intentionally translucent to compose independently over fill/effects.
    ubufData[kUbufWireColorOffset + 3] = settings.wireColor.alphaF() * 0.7f;
    ubufData[kUbufWireParamsOffset + 0] = settings.wireSize;
    ubufData[kUbufWireParamsOffset + 1] = qMax(1.0f, settings.edgeSize);
    ubufData[kUbufWireParamsOffset + 2] = 1.0f / float(qMax(1, pixelSize.width()));
    ubufData[kUbufWireParamsOffset + 3] = 1.0f / float(qMax(1, pixelSize.height()));

    ubufData[kUbufFillColorOffset + 0] = settings.fillColor.redF();
    ubufData[kUbufFillColorOffset + 1] = settings.fillColor.greenF();
    ubufData[kUbufFillColorOffset + 2] = settings.fillColor.blueF();
    ubufData[kUbufFillColorOffset + 3] = settings.fillColor.alphaF();

    // x selects explicit-edge color: 0=constant, 1=per-vertex, 2=per-edge, 3=per-vertex
    // scalar, 4=per-edge scalar (EdgeColorSource).
    ubufData[kUbufLightingParamsOffset + 0] =
        static_cast<float>(static_cast<int>(settings.edgeColorSource));
    ubufData[kUbufLightingParamsOffset + 1] = (enableLighting && settings.pointLighting) ? 1.0f : 0.0f;
    ubufData[kUbufLightingParamsOffset + 2] = (enableLighting && settings.wireLighting) ? 1.0f : 0.0f;
    // 0 off, otherwise 1 + how the back of a surface is lit (FillBackLighting), see two_sided_lighting.glsl.
    ubufData[kUbufLightingParamsOffset + 3] = (enableLighting && settings.fillLighting)
        ? 1.0f + float(std::clamp(int(settings.fillBackLighting), 0, int(FillBackLighting::Fancy)))
        : 0.0f;

    ubufData[kUbufEdgeColorOffset + 0] = settings.edgeColor.redF();
    ubufData[kUbufEdgeColorOffset + 1] = settings.edgeColor.greenF();
    ubufData[kUbufEdgeColorOffset + 2] = settings.edgeColor.blueF();
    ubufData[kUbufEdgeColorOffset + 3] = settings.edgeColor.alphaF();

    const bool enablePbr = settings.fillMaterial == FillMaterial::Pbr;
    const bool enableRs = usesRadianceScaling(settings);
    auto encodePbrSource = [enablePbr](FillPbrTextureSource source) -> float {
        if (!enablePbr)
            return 0.0f;
        return static_cast<float>(static_cast<int>(source));
    };
    // materialFlags: PBR -> source modes (x=normal: 0 none, 1 constant, 2 tangent texture, 3 object texture,
    //                                    y=ao, z=roughness, w=albedo)
    float normalMode = encodePbrSource(settings.fillPbr.normalSource);
    if (enablePbr
        && settings.fillPbr.normalSource == FillPbrTextureSource::Texture
        && settings.fillPbr.normalMapSpace == FillPbrNormalMapSpace::Object) {
        normalMode = 3.0f;
    }
    ubufData[kUbufMaterialFlagsOffset + 0] = normalMode;
    ubufData[kUbufMaterialFlagsOffset + 1] = encodePbrSource(settings.fillPbr.occlusionSource);
    ubufData[kUbufMaterialFlagsOffset + 2] = encodePbrSource(settings.fillPbr.roughnessSource);
    // PBR: encode the chosen albedo source.  Plain: signal texture usage via
    // the same slot so the shader can sample albedoTex in plain mode too.
    ubufData[kUbufMaterialFlagsOffset + 3] = enablePbr
        ? encodePbrSource(settings.fillPbr.albedoSource)
        : (settings.fillPlain.colorSource == FillColorSource::Texture ? 2.0f : 0.0f);

    // materialParams: x=PBR normal scale, or the radiance-scaling gain, y=aoStrength,
    // z=roughness, w=material: 0 plain, 1 PBR, 2 plain with radiance scaling.
    ubufData[kUbufMaterialParamsOffset + 0] =
        enableRs ? radianceScalingGain(settings, pixelSize) : settings.fillPbr.normalScale;
    ubufData[kUbufMaterialParamsOffset + 1] = settings.fillPbr.occlusionStrength;
    ubufData[kUbufMaterialParamsOffset + 2] = std::max(settings.fillPbr.roughnessFactor, 0.0f);
    ubufData[kUbufMaterialParamsOffset + 3] = enablePbr ? 1.0f : (enableRs ? 2.0f : 0.0f);

    // lightDir: view-space light direction (w unused)
    ubufData[kUbufLightDirOffset + 0] = lightDir.x();
    ubufData[kUbufLightDirOffset + 1] = lightDir.y();
    ubufData[kUbufLightDirOffset + 2] = lightDir.z();
    // w says which projection the shaders are lit under: the vector to the eye is the constant
    // (0, 0, 1) when the rays are parallel, and a per-point one when they leave a single eye.
    ubufData[kUbufLightDirOffset + 3] = orthographic ? 1.0f : 0.0f;
}

inline void writeMainMaterialOverridesToUbuf(
    float *ubufData,
    const MainUbufMaterialOverrides &overrides)
{
    ubufData[kUbufMaterialParamsOffset + 0] = overrides.normalScale;
    ubufData[kUbufMaterialParamsOffset + 1] = overrides.occlusionStrength;
    ubufData[kUbufMaterialParamsOffset + 2] = overrides.roughnessFactor;
    ubufData[kUbufMaterialFlagsOffset + 2] += 8.0f * float(overrides.roughnessChannel);
    ubufData[kUbufPbrMaterialOffset + 0] = overrides.metallicFactor;
    ubufData[kUbufPbrMaterialOffset + 1] = float(overrides.metallicChannel + 1);
    ubufData[kUbufPbrMaterialOffset + 2] = overrides.metallicFromScalar ? 1.0f : 0.0f;
}

inline void writeMainUbuf(
    float *ubufData,
    const QMatrix4x4 &mvp,
    const QMatrix4x4 &modelView,
    const QMatrix3x3 &normalMat,
    const PerMeshRenderSettings &settings,
    const QSize &pixelSize,
    bool enableLighting,
    const QVector3D &lightDir = QVector3D(0.0f, 0.0f, 1.0f),
    MainUbufMaterialOverrides overrides = MainUbufMaterialOverrides{},
    bool orthographic = false)
{
    writeMainMatricesToUbuf(ubufData, mvp, modelView, normalMat);
    writeMainStyleToUbuf(ubufData, settings, pixelSize, enableLighting, lightDir, orthographic);
    // Override fill color with per-mesh color if set
    if (overrides.fillColorOverride.isValid()) {
        ubufData[kUbufFillColorOffset + 0] = overrides.fillColorOverride.redF();
        ubufData[kUbufFillColorOffset + 1] = overrides.fillColorOverride.greenF();
        ubufData[kUbufFillColorOffset + 2] = overrides.fillColorOverride.blueF();
        ubufData[kUbufFillColorOffset + 3] = overrides.fillColorOverride.alphaF();
    }
    writeMainMaterialOverridesToUbuf(ubufData, overrides);
}

template <typename Batch>
inline bool hasDrawableBatchGeometry(const Batch &batch)
{
    return batch.vertexBuffer && (batch.indexCount > 0 || batch.vertexCount > 0);
}

template <typename Batch>
inline void drawBatchGeometry(QRhiCommandBuffer *cb, const Batch &batch)
{
    const QRhiCommandBuffer::VertexInput vb(batch.vertexBuffer, 0);
    if (batch.indexCount > 0 && batch.indexBuffer) {
        cb->setVertexInput(
            0, 1, &vb, batch.indexBuffer, 0, QRhiCommandBuffer::IndexUInt32);
        cb->drawIndexed(batch.indexCount);
    } else {
        cb->setVertexInput(0, 1, &vb);
        cb->draw(batch.vertexCount);
    }
}

// Sets the viewport at the start of a pass, binding `pipeline` first. QRhi gives a pipeline
// without UsesScissor a scissor matching the viewport, but on Vulkan (where every pipeline's
// scissor is dynamic state) it records it in setViewport, and only while a pipeline is bound.
// A pass that set its viewport before its first pipeline drew with no scissor at all, which
// is undefined: Intel's driver crashed on it, MoltenVK let it pass. `pipeline` is any
// pipeline made for the pass's render target; binding it without drawing costs nothing.
inline void setPassViewport(QRhiCommandBuffer *cb, QRhiGraphicsPipeline *pipeline,
                            const QRhiViewport &viewport)
{
    if (pipeline)
        cb->setGraphicsPipeline(pipeline);
    cb->setViewport(viewport);
}

inline QVector3D toVec3(const VCGMesh::CoordType &p)
{
    return QVector3D(p[0], p[1], p[2]);
}

inline float decodePackedDepthRgb8(const uchar *px, bool bgraOrder)
{
    const float c0 = (bgraOrder ? px[2] : px[0]) / 255.0f;
    const float c1 = px[1] / 255.0f;
    const float c2 = (bgraOrder ? px[0] : px[2]) / 255.0f;
    return c0 + c1 / 255.0f + c2 / 65025.0f;
}

inline std::vector<float> buildTrackballGizmoVertices()
{
    std::vector<float> v;
    v.reserve(kTrackballGizmoSteps * 2 * 3 * 6);

    auto append = [&v](const QVector3D &p, const QVector3D &c) {
        v.push_back(p.x());
        v.push_back(p.y());
        v.push_back(p.z());
        v.push_back(c.x());
        v.push_back(c.y());
        v.push_back(c.z());
    };

    auto emitCircle = [&](int axis, const QVector3D &color) {
        // axis: 0=XY(z=0), 1=YZ(x=0), 2=XZ(y=0)
        for (int i = 0; i < kTrackballGizmoSteps; ++i) {
            const float t0 = float(i) * 2.0f * kPi / float(kTrackballGizmoSteps);
            const float t1 = float(i + 1) * 2.0f * kPi / float(kTrackballGizmoSteps);
            QVector3D p0, p1;
            if (axis == 0) {
                p0 = QVector3D(std::cos(t0), std::sin(t0), 0.0f);
                p1 = QVector3D(std::cos(t1), std::sin(t1), 0.0f);
            } else if (axis == 1) {
                p0 = QVector3D(0.0f, std::cos(t0), std::sin(t0));
                p1 = QVector3D(0.0f, std::cos(t1), std::sin(t1));
            } else {
                p0 = QVector3D(std::cos(t0), 0.0f, std::sin(t0));
                p1 = QVector3D(std::cos(t1), 0.0f, std::sin(t1));
            }
            append(p0, color);
            append(p1, color);
        }
    };

    emitCircle(0, QVector3D(0.40f, 0.40f, 0.85f)); // XY - blue-ish
    emitCircle(1, QVector3D(0.40f, 0.85f, 0.40f)); // YZ - green-ish
    emitCircle(2, QVector3D(0.85f, 0.40f, 0.40f)); // XZ - red-ish
    return v;
}

inline const std::vector<float> &trackballGizmoVertices()
{
    static const std::vector<float> kVerts = buildTrackballGizmoVertices();
    return kVerts;
}

} // namespace RenderWidgetInternal
