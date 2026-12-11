#include "renderwidget.h"
#include "colormap.h"
#include "document.h"
#include "interactivetool.h"
#include "linerenderer.h"
#include "preferences.h"
#include "renderwidget_internal.h"
#include "viewaxisgizmo.h"
#include <QLabel>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

using namespace RenderWidgetInternal;

/**
 * @brief Prepares the depth-cued lines for the active tool.
 *
 * @param updates The resource update batch to use for updating GPU buffers.
 * @param mvp The model-view-projection matrix.
 * @param pixelSize The size of the render target in pixels.
 */
void RenderWidget::prepareToolDepthCuedLines(
    QRhiResourceUpdateBatch *&updates,
    const QMatrix4x4 &mvp,
    const QSize &pixelSize)
{
    const std::vector<ToolLineSegment> lines = m_activeTool
        ? m_activeTool->depthCuedLines()
        : std::vector<ToolLineSegment>();
    std::vector<float> segments;
    segments.reserve(lines.size() * LineRenderer::kLineStrideFloats);
    for (const ToolLineSegment &line : lines) {
        segments.insert(segments.end(), {
            line.a.x(), line.a.y(), line.a.z(), line.b.x(), line.b.y(), line.b.z()
        });
    }
    const std::vector<float> vertices = LineRenderer::buildFatLineVertices(segments);
    const int vertexCount = int(vertices.size() / LineRenderer::kFatLineStrideFloats);
    if (vertexCount == 0) {
        m_toolLineVertexCount = 0;
        return;
    }
    if (!m_toolLineVbuf || vertexCount != m_toolLineVertexCount) {
        m_toolLineVbuf.reset(m_rhi->newBuffer(
            QRhiBuffer::Dynamic,
            QRhiBuffer::VertexBuffer,
            int(vertices.size() * sizeof(float))));
        if (!m_toolLineVbuf || !m_toolLineVbuf->create()) {
            m_toolLineVbuf.reset();
            m_toolLineVertexCount = 0;
            return;
        }
    }
    m_toolLineVertexCount = vertexCount;
    if (!updates)
        updates = m_rhi->nextResourceUpdateBatch();
    updates->updateDynamicBuffer(
        m_toolLineVbuf.get(), 0, int(vertices.size() * sizeof(float)), vertices.data());

    // Draw the same geometry twice.  The first pass ignores depth and produces
    // an opaque dotted line everywhere; the second is depth-tested and replaces
    // its visible portions with a solid line. Thus the depth buffer
    // alone classifies the line, without CPU ray casting or a depth readback.
    for (int pass = 0; pass < 2; ++pass) {
        if (!m_toolLineUbufs[pass])
            continue;
        const QColor lineColor =
            m_activeTool ? m_activeTool->toolLineColor() : QColor(170, 255, 255);
        float data[kToolLineUbufSize / sizeof(float)] = {};
        memcpy(data, forBackend(mvp).constData(), 16 * sizeof(float));
        data[16] = float(lineColor.redF());   // color.r
        data[17] = float(lineColor.greenF()); // color.g
        data[18] = float(lineColor.blueF());  // color.b
        data[19] = 1.0f;            // color.a: dashes provide the occlusion cue
        data[20] = 3.5f; // params.x: same width; dashes alone indicate occlusion
        data[21] = 1.0f / float(qMax(1, pixelSize.width()));  // params.y: 1 / viewport width
        data[22] = 1.0f / float(qMax(1, pixelSize.height())); // params.z: 1 / viewport height
        data[23] = pass == 0 ? 1.0f : 0.0f; // params.w: enable dash pattern
        updates->updateDynamicBuffer(m_toolLineUbufs[pass].get(), 0, kToolLineUbufSize, data);
    }
}

void RenderWidget::drawToolDepthCuedLines(QRhiCommandBuffer *cb)
{
    if (!cb || !m_toolLineVbuf || m_toolLineVertexCount <= 0)
        return;
    const QRhiCommandBuffer::VertexInput input(m_toolLineVbuf.get(), 0);
    QRhiGraphicsPipeline *pipelines[2] = {
        m_toolLineHiddenPipeline.get(), m_toolLineVisiblePipeline.get()
    };
    // Ordering matters: the depth-tested solid pass covers the dotted base pass
    // only where the measurement segment is visible to the camera.
    for (int pass = 0; pass < 2; ++pass) {
        if (!pipelines[pass] || !m_toolLineSrbs[pass])
            continue;
        cb->setGraphicsPipeline(pipelines[pass]);
        cb->setShaderResources(m_toolLineSrbs[pass].get());
        cb->setVertexInput(0, 1, &input);
        cb->draw(m_toolLineVertexCount);
    }
}

void RenderWidget::initialize(QRhiCommandBuffer *cb)
{
    ensureRenderResources();
    if (!m_rhi) {
        qWarning("QRhi not available");
        return;
    }

    prepareDirtyBuffers(cb);
}

void RenderWidget::resetDynamicUbufAllocators()
{
    m_mainUbufAllocator.nextOffset = 0;
    m_rasterProjectedUbufAllocator.nextOffset = 0;
    m_rasterBackplateUbufAllocator.nextOffset = 0;
    m_selectionUbufAllocator.nextOffset = 0;
    m_decoratorFatUbufAllocator.nextOffset = 0;
    for (DynamicUbufAllocator &allocator : m_decoratorUbufAllocators)
        allocator.nextOffset = 0;
}

quint32 RenderWidget::allocateDynamicUbufOffset(
    DynamicUbufAllocator &allocator,
    const char *debugName)
{
    if (allocator.stride == 0 || allocator.capacity <= 0)
        return 0;

    const quint32 capacityBytes = allocator.byteSize();
    if (allocator.nextOffset + allocator.stride > capacityBytes) {
        qWarning("Dynamic uniform buffer '%s' capacity exceeded (%u > %u)",
                 debugName ? debugName : "unknown",
                 unsigned(allocator.nextOffset + allocator.stride),
                 unsigned(capacityBytes));
        return 0;
    }

    const quint32 offset = allocator.nextOffset;
    allocator.nextOffset += allocator.stride;
    return offset;
}

void RenderWidget::writeBackdropRecord(
    float *record,
    const RenderFramePlan *plan,
    const QRect &drawnRect,
    bool environment) const
{
    std::fill(record, record + kBackdropRecordFloats, 0.0f);
    const QColor bottom = m_renderSettings.sceneBackgroundBottomColor;
    const QColor top = m_renderSettings.sceneBackgroundTopColor;
    const float colors[8] = { float(bottom.redF()), float(bottom.greenF()), float(bottom.blueF()), 1.0f,
                              float(top.redF()), float(top.greenF()), float(top.blueF()), 1.0f };
    std::copy(colors, colors + 8, record);
    if (!environment || !plan || !m_environmentTexture || plan->viewportRect.isEmpty())
        return;

    // An orthographic view has parallel rays, which would see one colour of the environment
    // over the whole view. The background is drawn as a perspective view with the
    // trackball's field of view instead: it is context, not something measured.
    QMatrix4x4 proj = plan->proj;
    if (isOrthographicProjection(proj)) {
        proj.setToIdentity();
        proj.perspective(m_trackball.fovYDegrees(),
                         float(plan->viewportRect.width()) / float(plan->viewportRect.height()),
                         0.1f, 10.0f);
    }
    // The environment is infinitely far, and fixed to the scene, so the rays turn with the
    // trackball.
    const QMatrix4x4 ndcToEnvironment = viewToEnvironment(plan->view) * forBackend(proj).inverted();
    std::copy(ndcToEnvironment.constData(), ndcToEnvironment.constData() + 16, record + 8);

    // From the NDC of the drawn viewport to the plan's. Both rectangles are y down; NDC is y
    // up except on Vulkan.
    const QRectF d(drawnRect), t(plan->viewportRect);
    float *map = record + 24;
    map[0] = float(d.width() / t.width());
    map[1] = float(d.height() / t.height());
    map[2] = float((2.0 * (d.x() - t.x()) + d.width() - t.width()) / t.width());
    const double dy = 2.0 * (d.y() - t.y()) / t.height();
    map[3] = m_rhi->isYUpInNDC() ? float(1.0 - map[1] - dy) : float(map[1] + dy - 1.0);

    float *params = record + 28;
    params[0] = 1.0f;
    params[1] = std::exp2(m_renderSettings.environmentExposure);
    // The blurred background reads the level about 32 texels around the horizon.
    const int levels = m_rhi->mipLevelsForSize(m_environmentTexture->pixelSize());
    params[2] = m_renderSettings.sceneBackground == SceneBackground::EnvironmentBlurred
        ? std::clamp(std::log2(float(m_environmentTexture->pixelSize().width()) / 32.0f),
                     0.0f, float(levels - 1))
        : 0.0f;
}

void RenderWidget::setShaderResourcesWithOffset(
    QRhiCommandBuffer *cb,
    QRhiShaderResourceBindings *srb,
    quint32 offset)
{
    if (!cb || !srb)
        return;

    const QRhiCommandBuffer::DynamicOffset dynamicOffset[] = {
        { 0, offset }
    };
    cb->setShaderResources(srb, 1, dynamicOffset);
}

quint32 RenderWidget::uploadMainUbuf(
    QRhiCommandBuffer *cb,
    const QMatrix4x4 &mvp,
    const QMatrix4x4 &modelView,
    const QMatrix3x3 &normalMat,
    const PerMeshRenderSettings &settings,
    const QSize &pixelSize,
    bool enableLighting,
    const QVector3D &lightDir,
    MainUbufMaterialOverrides materialOverrides,
    quint32 offset,
    float pickId,
    const QVector4D &localClipPlane,
    bool orthographic,
    const QualityMapping &qualityMap)
{
    if (!m_rhi || !m_ubuf || !cb)
        return 0;

    float ubufData[kUbufFloatCount] = {};
    writeMainUbuf(
        ubufData,
        forBackend(mvp),
        modelView,
        normalMat,
        settings,
        pixelSize,
        enableLighting,
        lightDir,
        materialOverrides,
        orthographic);
    // pointParams.y is pass-specific: picking uses a mesh id, while the
    // geometry prepass uses it to select the normal encoding for Snapshot.
    ubufData[kUbufPointParamsOffset + 1] = pickId;
    // zw is the inverse size of the whole render target, which is not the inverse viewport
    // size in wireParams.zw once the view draws a grid of tiles. Radiance scaling reads a
    // gradient buffer covering the whole target by absolute framebuffer position, so it is
    // the target it needs; screen-space widths, which scale with the viewport, keep using
    // wireParams.
    const QSize targetSize = renderTarget() ? renderTarget()->pixelSize() : pixelSize;
    ubufData[kUbufPointParamsOffset + 2] = 1.0f / float(qMax(1, targetSize.width()));
    ubufData[kUbufPointParamsOffset + 3] = 1.0f / float(qMax(1, targetSize.height()));
    // All zero when there is no clipping plane, which every vertex shader reads as a clip
    // distance of 0 -- on the plane, and kept.
    ubufData[kUbufClipPlaneOffset + 0] = localClipPlane.x();
    ubufData[kUbufClipPlaneOffset + 1] = localClipPlane.y();
    ubufData[kUbufClipPlaneOffset + 2] = localClipPlane.z();
    ubufData[kUbufClipPlaneOffset + 3] = localClipPlane.w();
    // The rim rides with the plane: no plane, no band, so the fill shaders need no branch
    // on whether clipping is on.
    if (!localClipPlane.isNull()) {
        ubufData[kUbufClipRimOffset + 0] = float(m_renderSettings.clipPlaneRimColor.redF());
        ubufData[kUbufClipRimOffset + 1] = float(m_renderSettings.clipPlaneRimColor.greenF());
        ubufData[kUbufClipRimOffset + 2] = float(m_renderSettings.clipPlaneRimColor.blueF());
        ubufData[kUbufClipRimOffset + 3] = qMax(0.0f, m_renderSettings.clipPlaneRimWidth);
    }
    for (int i = 0; i < 4; ++i) {
        ubufData[kUbufQualityMapOffset + i] = qualityMap.vertexFace[i];
        ubufData[kUbufEdgeQualityMapOffset + i] = qualityMap.edge[i];
    }

    QRhiResourceUpdateBatch *uMesh = m_rhi->nextResourceUpdateBatch();
    uMesh->updateDynamicBuffer(m_ubuf.get(), offset, kUbufSize, ubufData);
    cb->resourceUpdate(uMesh);
    return offset;
}

quint32 RenderWidget::uploadMainUbufForMesh(
    QRhiCommandBuffer *cb,
    int meshIndex,
    const QMatrix4x4 &proj,
    const QMatrix4x4 &view,
    const PerMeshRenderSettings &meshSettings,
    const QSize &pixelSize,
    bool enableLighting,
    const QVector3D &lightDir,
    MainUbufMaterialOverrides materialOverrides,
    quint32 offset,
    float pickId)
{
    if (!m_doc || meshIndex < 0 || meshIndex >= m_doc->meshCount())
        return 0;

    const QMatrix4x4 model = m_doc->mesh(meshIndex).transform;
    const QMatrix4x4 modelView = view * model;
    const QMatrix4x4 mvp = proj * modelView;
    const QMatrix3x3 normalMat = modelView.normalMatrix();

    return uploadMainUbuf(
        cb,
        mvp,
        modelView,
        normalMat,
        meshSettings,
        pixelSize,
        enableLighting,
        lightDir,
        materialOverrides,
        offset,
        pickId,
        localClipPlaneFor(meshIndex),
        isOrthographicProjection(proj),
        qualityMapping(meshIndex, meshSettings));
}

// Rebuilds the scalar color map LUT when its map, inversion or isolines change, adding the
// upload to `batch` (allocated when null). Both the 3D and the UV view sample it.
void RenderWidget::updateQualityColorMapLut(QRhiResourceUpdateBatch *&batch)
{
    if (!m_qualityColorMapTexture || !m_rhi)
        return;
    const ColorMapRegistry &registry = ColorMapRegistry::instance();
    QString mapId = m_renderSettings.qualityHistogramColorMapId.trimmed().toLower();
    const bool isConstant = (mapId == QStringLiteral("constant"));
    if (!isConstant && (mapId.isEmpty() || !registry.hasMap(mapId)))
        mapId = registry.fallbackMapId();
    const bool invert = m_renderSettings.qualityHistogramInvertColorMap;
    const bool isolinesEnabled = m_renderSettings.qualityIsolinesEnabled;
    const int isolineCount = m_renderSettings.qualityIsolineCount;
    if (m_qualityColorMapTextureMapId != mapId || m_qualityColorMapTextureInverted != invert
        || m_qualityColorMapTextureIsolinesEnabled != isolinesEnabled
        || m_qualityColorMapTextureIsolineCount != isolineCount) {
        m_qualityColorMapTextureMapId = mapId;
        m_qualityColorMapTextureInverted = invert;
        m_qualityColorMapTextureIsolinesEnabled = isolinesEnabled;
        m_qualityColorMapTextureIsolineCount = isolineCount;
        m_qualityColorMapTextureUploadPending = true;
    }
    if (!m_qualityColorMapTextureUploadPending)
        return;

    constexpr int kLutSize = 1024;
    QImage lut(kLutSize, 1, QImage::Format_RGBA8888);
    uchar *bits = lut.bits();
    for (int i = 0; i < kLutSize; ++i) {
        float t = float(i) / float(kLutSize - 1);
        if (invert)
            t = 1.0f - t;
        QColor c;
        if (isConstant) {
            c = QColor(255, 255, 255);
        } else {
            c = registry.sampleQColor(mapId, t, 1.0f);
        }
        bits[i * 4 + 0] = uchar(c.red());
        bits[i * 4 + 1] = uchar(c.green());
        bits[i * 4 + 2] = uchar(c.blue());
        bits[i * 4 + 3] = 255u;
    }
    // Apply isolines: pairs of black pixels at regular intervals
    if (isolinesEnabled && isolineCount > 0) {
        for (int k = 1; k <= isolineCount; ++k) {
            const int center = int(std::round(float(k) / float(isolineCount + 1) * float(kLutSize - 1)));
            for (int offset = -1; offset <= 0; ++offset) {
                const int idx = std::clamp(center + offset, 0, kLutSize - 1);
                bits[idx * 4 + 0] = 0;
                bits[idx * 4 + 1] = 0;
                bits[idx * 4 + 2] = 0;
                bits[idx * 4 + 3] = 255u;
            }
        }
    }
    if (!batch)
        batch = m_rhi->nextResourceUpdateBatch();
    QRhiTextureUploadEntry entry(0, 0, QRhiTextureSubresourceUploadDescription(lut));
    batch->uploadTexture(m_qualityColorMapTexture.get(), QRhiTextureUploadDescription({ entry }));
    m_qualityColorMapTextureUploadPending = false;
}

void RenderWidget::render(QRhiCommandBuffer *cb)
{
    ensureRenderResources();
    if (!m_rhi || !m_ubuf || !m_srb)
        return;

    // With "Show layers while a project loads" off, nothing is drawn until the load is over:
    // a frame costs a full render of everything added so far, and bulkLoadFinished repaints
    // once the project is complete.
    if (m_doc->isBulkLoading()
        && !Preferences::instance().boolValue(QStringLiteral("view.renderDuringProjectLoad")))
        return;

    resetDynamicUbufAllocators();

    if (m_viewMode == ViewMode::ParametrizationUV) {
        renderParametrization(cb);
        return;
    }
    const bool rasterMode = (m_viewMode == ViewMode::RasterImage);

    // A pick pending in the raster view is a tool's, through the raster's camera:
    // scheduleDepthPick lets no other kind through there.
    if (!rasterMode) {
        advanceCenterAnimation();
        // After the center: it reads the animated center back out of the state.
        advanceCameraAnimation();
    }
    if (!rasterMode) {
        updateCameraFrameIfNeeded();
        // Every camera change funnels through a frame, so this is the one place that tells the
        // linked views and keeps the gizmo in sync without touching each navigation path. After
        // the reframe, which a reset does here: before it, the gizmo kept the old orientation,
        // as no later frame came to correct it.
        emitCameraStateChangedIfNeeded();
        if (m_axisGizmo)
            m_axisGizmo->setOrientation(m_trackball.state().rotation);
        // Keep the far plane wide enough for the whole scene regardless of how
        // tightly the camera is framed (e.g. after Center on Selection).
        QVector3D sceneMin, sceneMax;
        if (computeWorldSceneBBox(sceneMin, sceneMax)) {
            m_trackball.setSceneRadius(0.5f * (sceneMax - sceneMin).length());
            m_trackball.setSceneBounds(sceneMin, sceneMax);
        } else {
            m_trackball.clearSceneBounds();
        }
    }

    const bool drawTrackballGizmo =
        !rasterMode && m_renderSettings.showTrackballGizmo && (m_doc->meshCount() > 0);
    const int currentMeshIndex = m_doc->currentMeshIndex();
    const bool drawCurrentMeshHighlight = !rasterMode && wantsCurrentMeshOutline();
    const QSize sz = renderTarget()->pixelSize();
    // One tile covering everything in the overlay arrangement, one per visible layer in the
    // grid. Everything below is written against this list, so the two arrangements share a
    // path instead of branching inside every pass.
    const std::vector<ViewTile> tiles = viewTiles(sz);
    // Some things exist once however many tiles there are -- the trackball gizmo, the
    // current layer's outline, the bounding-box labels, a tool's world-space lines -- so
    // they follow one tile: the current layer's.
    const ViewTile &referenceTile = tiles[size_t(referenceTileIndex(tiles))];
    const QSize referenceViewport = referenceTile.rect.size();

    // Buffers are prepared for every layer the frame touches, whichever tile it lands in,
    // so this stays one whole-document pass.
    const RenderFramePassRequests framePassRequests = collectRenderFramePassRequests(-1);

    prepareDirtyBuffers(cb, framePassRequests, currentMeshIndex, drawCurrentMeshHighlight);

    m_frameTimer.start();

    QRhiResourceUpdateBatch *u = nullptr;
    updateQualityColorMapLut(u);

    QMatrix4x4 proj;
    QMatrix4x4 view;
    QMatrix4x4 vp;
    // The raster's own projection and image size, before the view's pan and zoom: what a
    // tool's loupe pans and zooms differently
    QMatrix4x4 rasterShotProj;
    QSize rasterImageSize;
    FrameGrid frameGrid;
    // Before the projection, because in trackball mode the far plane is opened up to hold
    // the result: a peer frustum routinely reaches past this view's own far plane, and
    // without that its far rectangle -- the part that says where that view stops seeing --
    // is the first thing cut off.
    rebuildViewFrustumGizmos();
    updateFrameClipPlane();
    if (rasterMode) {
        const int rasterIndex = m_doc ? m_doc->currentRasterIndex() : -1;
        Document::RasterEntry *rasterEntry =
            (rasterIndex >= 0 && rasterIndex < m_doc->rasterCount())
            ? &m_doc->raster(rasterIndex)
            : nullptr;
        if (rasterEntry && rasterEntry->shot.isValid()) {
            const bool rasterOrthographic = rasterEntry->shot.isOrthographic();
            bool hasDepthRange = false;
            float minDepth = std::numeric_limits<float>::max();
            float maxDepth = rasterOrthographic ? std::numeric_limits<float>::lowest() : 0.0f;
            for (int meshIndex = 0; meshIndex < m_doc->meshCount(); ++meshIndex) {
                if (!meshVisible(meshIndex))
                    continue;
                const Document::MeshEntry &meshEntry = m_doc->mesh(meshIndex);
                if (meshEntry.mesh.bbox.IsNull())
                    continue;
                for (const QVector3D &worldCorner :
                     RenderWidgetInternal::worldBoxCorners(meshEntry.mesh.bbox, meshEntry.transform)) {
                    const float depth = rasterEntry->shot.depth(worldCorner);
                    // Perspective cannot see what is behind the camera; an orthographic
                    // volume can start there.
                    if (!std::isfinite(depth) || (depth <= 1e-4f && !rasterOrthographic))
                        continue;
                    minDepth = std::min(minDepth, depth);
                    maxDepth = std::max(maxDepth, depth);
                    hasDepthRange = true;
                }
            }

            float nearPlane = 0.01f;
            float farPlane = 10000.0f;
            if (hasDepthRange) {
                const float range = std::max(0.01f, maxDepth - minDepth);
                // Place near plane at half the minimum scene depth so there is
                // always ample clearance regardless of depth-range magnitude.
                nearPlane = std::max(0.001f, minDepth * 0.5f);
                farPlane = std::max(nearPlane + 0.01f, maxDepth + range * 0.2f);
            }
            if (rasterOrthographic && hasDepthRange) {
                // Parallel rays need no near plane close to the eye: fit the volume to the
                // scene, with a little slack at each end, and let it start behind the camera.
                const float slack = std::max(1e-3f, (maxDepth - minDepth) * 0.05f);
                nearPlane = minDepth - slack;
                farPlane = maxDepth + slack;
            }
            proj = rasterEntry->shot.projectionMatrix(nearPlane, farPlane);
            if (RasterPlane *plane = rasterEntry->currentPlane()) {
                Document::ensureRasterPlaneImage(*rasterEntry, *plane);
                const QSize rasterSize = !plane->image.isNull()
                    ? plane->image.size()
                    : rasterEntry->shot.viewportPx();
                rasterShotProj = proj;
                rasterImageSize = rasterSize;
                proj = rasterViewClipMatrix(rasterSize, sz, m_rasterZoom, m_rasterPan) * proj;
            }
            view = rasterEntry->shot.viewMatrix();
        } else {
            proj.setToIdentity();
            view.setToIdentity();
        }
    } else {
        const float aspect =
            float(referenceViewport.width()) / float(qMax(1, referenceViewport.height()));
        view = m_trackball.viewMatrix();
        frameGrid = computeFrameGrid(view, aspect, referenceViewport.height());
        proj = sceneProjection(aspect, view, frameGrid);
    }
    vp = proj * view;

    if (frameGrid.active && m_gridUbuf && m_gridVbuf && m_gridPipeline) {
        if (!u)
            u = m_rhi->nextResourceUpdateBatch();
        const QVector3D c = frameGrid.center;
        QVector3D axes[2];
        axes[0][frameGrid.plane.uAxis] = 1.0f;
        axes[1][frameGrid.plane.vAxis] = 1.0f;
        const float r = frameGrid.halfSize;
        // A triangle strip: (-u,-v), (+u,-v), (-u,+v), (+u,+v).
        const QVector3D corner[4] = {
            c - axes[0] * r - axes[1] * r, c + axes[0] * r - axes[1] * r,
            c - axes[0] * r + axes[1] * r, c + axes[0] * r + axes[1] * r
        };
        float quad[12];
        for (int i = 0; i < 4; ++i) {
            quad[3 * i] = corner[i].x();
            quad[3 * i + 1] = corner[i].y();
            quad[3 * i + 2] = corner[i].z();
        }
        u->updateDynamicBuffer(m_gridVbuf.get(), 0, sizeof(quad), quad);

        const ViewGridLevels levels = viewGridLevels(frameGrid.unitsPerPixel);
        float data[kGridUbufSize / sizeof(float)] = {};
        memcpy(data, forBackend(vp).constData(), 64);
        data[16 + 0] = axes[0].x(); data[16 + 1] = axes[0].y(); data[16 + 2] = axes[0].z();
        data[20 + 0] = axes[1].x(); data[20 + 1] = axes[1].y(); data[20 + 2] = axes[1].z();
        data[24 + 0] = c.x(); data[24 + 1] = c.y(); data[24 + 2] = c.z(); data[24 + 3] = r;
        data[28 + 0] = levels.fine; data[28 + 1] = levels.fineWeight; data[28 + 2] = levels.coarseWeight;
        const ViewGridStyle style = viewGridStyle();
        const QVector3D colorU = style.axisColor[frameGrid.plane.uAxis];
        const QVector3D colorV = style.axisColor[frameGrid.plane.vAxis];
        data[32 + 0] = colorU.x(); data[32 + 1] = colorU.y(); data[32 + 2] = colorU.z();
        data[36 + 0] = colorV.x(); data[36 + 1] = colorV.y(); data[36 + 2] = colorV.z();
        data[40 + 0] = style.fineOpacity; data[40 + 1] = style.midOpacity;
        data[40 + 2] = style.coarseOpacity; data[40 + 3] = style.axisWidthPixels;
        data[44 + 0] = style.lineColor.x(); data[44 + 1] = style.lineColor.y();
        data[44 + 2] = style.lineColor.z();
        u->updateDynamicBuffer(m_gridUbuf.get(), 0, kGridUbufSize, data);
    }

    if (drawTrackballGizmo && m_trackballGizmoUbuf && m_trackballGizmoVbuf) {
        if (!u)
            u = m_rhi->nextResourceUpdateBatch();
        const auto &verts = trackballGizmoVertices();
        u->updateDynamicBuffer(
            m_trackballGizmoVbuf.get(),
            0,
            int(verts.size() * sizeof(float)),
            verts.data());

        float gizmoData[kTrackballGizmoUbufSize / sizeof(float)] = {};
        memcpy(gizmoData, forBackend(vp).constData(), 64);
        const QVector3D center = m_trackball.center();
        gizmoData[16] = center.x();
        gizmoData[17] = center.y();
        gizmoData[18] = center.z();
        gizmoData[19] = m_trackball.gizmoWorldRadius();
        const QMatrix4x4 invView = view.inverted();
        QVector4D cameraH = invView * QVector4D(0.0f, 0.0f, 0.0f, 1.0f);
        if (std::abs(cameraH.w()) > 1e-8f)
            cameraH /= cameraH.w();
        gizmoData[20] = cameraH.x();
        gizmoData[21] = cameraH.y();
        gizmoData[22] = cameraH.z();
        gizmoData[23] = 0.38f; // back hemisphere shading floor
        u->updateDynamicBuffer(
            m_trackballGizmoUbuf.get(),
            0,
            kTrackballGizmoUbufSize,
            gizmoData);
    }

    const QVector3D frameLightDir =
        m_lightRotation.rotatedVector(QVector3D(0.0f, 0.0f, 1.0f));
    const bool depthPickPendingAtFrameStart = m_depthPickPending;

    if (m_depthPickPending) {
        if (u) {
            cb->resourceUpdate(u);
            u = nullptr;
        }
        // The pick belongs to the tile the cursor is over, not the current layer's: in a
        // grid you recentre on what you double-clicked.
        const int pickTile = viewTileAt(m_depthPickPos);
        const ViewTile &tile = tiles[size_t(pickTile >= 0 ? pickTile : referenceTileIndex(tiles))];
        // The raster view picks through the raster's camera, as it draws; the 3D scene through
        // the trackball's, for the tile's own shape.
        if (rasterMode)
            executePendingDepthPick(cb, sz, tile, proj, view);
        else
            executePendingDepthPick(cb, sz, tile,
                                    m_trackball.projectionMatrix(tile.rect.width() / float(qMax(1, tile.rect.height()))),
                                    m_trackball.viewMatrix());
    }

    if (!rasterMode && drawCurrentMeshHighlight) {
        if (u) {
            cb->resourceUpdate(u);
            u = nullptr;
        }
        renderCurrentMeshMask(cb, sz, referenceTile);
        processCurrentMeshMask(cb, sz);
    }

    std::vector<RenderFramePlan> tilePlans;
    tilePlans.reserve(tiles.size());
    for (const ViewTile &tile : tiles) {
        RenderFrameRequest frameRequest;
        frameRequest.viewMode = m_viewMode;
        frameRequest.pixelSize = tile.rect.size();
        frameRequest.viewportRect = tile.rect;
        frameRequest.targetPixelSize = sz;
        frameRequest.proj = proj;
        // Tiles are congruent, so this only matters if a future layout stops making them so.
        if (!rasterMode && tile.rect.size() != referenceViewport) {
            frameRequest.proj = sceneProjection(
                float(tile.rect.width()) / float(qMax(1, tile.rect.height())), view, frameGrid);
        }
        frameRequest.view = view;
        frameRequest.lightDir = frameLightDir;
        frameRequest.rasterOpacity =
            rasterMode ? layerOpacity(CurrentLayerKind::Raster, m_doc->currentRasterIndex()) : 1.0f;
        frameRequest.rasterZoom = rasterMode ? m_rasterZoom : 1.0f;
        frameRequest.rasterPan = rasterMode ? m_rasterPan : QVector2D(0.5f, 0.5f);
        frameRequest.passes = collectRenderFramePassRequests(tile.meshIndex);
        tilePlans.push_back(buildRenderFramePlan(frameRequest));
    }

    // The active tool's loupes: the raster view again, magnified about a point and drawn in a
    // square of its own, with the layers alone or the photo alone. Never in a capture.
    std::vector<RenderFramePlan> loupePlans;
    if (rasterMode && !rasterImageSize.isEmpty() && m_activeTool && !m_offscreenCaptureActive) {
        const std::vector<InteractiveTool::Loupe> loupes = m_activeTool->loupes();
        const std::vector<QRect> rects = toolLoupeRects();
        const float toDevice = float(sz.width()) / float(qMax(1, width()));
        const QVector4D fitView = fitImageRectNdc(rasterImageSize, sz);
        const float magnification =
            float(Preferences::instance().doubleValue(QStringLiteral("view.loupeMagnification")));
        for (size_t i = 0; i < std::min(loupes.size(), rects.size()); ++i) {
            const QRect rect(qRound(rects[i].x() * toDevice), qRound(rects[i].y() * toDevice),
                             qRound(rects[i].width() * toDevice), qRound(rects[i].height() * toDevice));
            // The view's image pixels per screen pixel, times the magnification, centred on the
            // image point under the focus
            const QVector4D fitLoupe = fitImageRectNdc(rasterImageSize, rect.size());
            const float zoom = magnification * m_rasterZoom * (fitView.z() * float(sz.width()))
                / qMax(1e-6f, fitLoupe.z() * float(rect.width()));
            const QPointF focus = widgetToRasterImage(loupes[i].focus);
            const QVector2D pan(float(focus.x()), float(focus.y()));
            RenderFrameRequest request;
            request.viewMode = m_viewMode;
            request.pixelSize = rect.size();
            request.viewportRect = rect;
            request.targetPixelSize = sz;
            request.proj = rasterViewClipMatrix(rasterImageSize, rect.size(), zoom, pan) * rasterShotProj;
            request.view = view;
            request.lightDir = frameLightDir;
            request.rasterOpacity = 1.0f;
            request.rasterZoom = zoom;
            request.rasterPan = pan;
            if (loupes[i].photo) {
                request.passes.rasterBackplates = framePassRequests.rasterBackplates;
            } else {
                request.passes = framePassRequests;
                request.passes.rasterBackplates.clear();
            }
            loupePlans.push_back(buildRenderFramePlan(request));
        }
    }

    // The backdrop records: the view's, which its tiles share (they are congruent and see
    // through one camera), then each loupe's.
    const bool framed = (tilePlans.size() > 1) && !m_captureTransparentBackground;
    const quint32 backdropStride = m_rhi->ubufAligned(kBackdropRecordFloats * sizeof(float));
    if (m_sceneBackgroundUbuf) {
        if (!u)
            u = m_rhi->nextResourceUpdateBatch();
        bool environment = false;
        if (m_renderSettings.sceneBackground == SceneBackground::Gradient)
            releaseEnvironmentTexture();
        else
            environment = ensureEnvironmentTexture(u);
        float record[kBackdropRecordFloats];
        const RenderFramePlan *viewPlan = tilePlans.empty() ? nullptr : &tilePlans.front();
        writeBackdropRecord(record, viewPlan,
                            framed && viewPlan ? viewPlan->viewportRect : QRect(QPoint(0, 0), sz),
                            environment);
        u->updateDynamicBuffer(m_sceneBackgroundUbuf.get(), 0, sizeof(record), record);
        for (size_t i = 0; i < std::min<size_t>(loupePlans.size(), kBackdropLoupeRecords); ++i) {
            writeBackdropRecord(record, &loupePlans[i], loupePlans[i].viewportRect, environment);
            u->updateDynamicBuffer(m_sceneBackgroundUbuf.get(), quint32(1 + i) * backdropStride,
                                   sizeof(record), record);
        }
    }

    bool pbrDrawn = false;
    for (const std::vector<RenderFramePlan> *plans : { &tilePlans, &loupePlans }) {
        for (const RenderFramePlan &plan : *plans) {
            for (const SceneFillDrawItem &item : plan.sceneFill.fillItems)
                pbrDrawn = pbrDrawn || item.meshSettings.fillMaterial == FillMaterial::Pbr;
        }
    }
    if (!u)
        u = m_rhi->nextResourceUpdateBatch();
    updateEnvironmentLighting(u, view, pbrDrawn);

    bool anySceneDrawItems = false;
    for (const RenderFramePlan &plan : tilePlans)
        anySceneDrawItems = anySceneDrawItems || plan.hasSceneDrawItems();

    const bool needMvpForFrame =
        anySceneDrawItems
        || drawCurrentMeshHighlight
        || drawTrackballGizmo
        || depthPickPendingAtFrameStart;

    // The loupes last, so that where they overlap the view their gradients are the ones kept
    std::vector<RenderFramePlan> prepassPlans = tilePlans;
    prepassPlans.insert(prepassPlans.end(), loupePlans.begin(), loupePlans.end());
    renderRadianceScalingPrepass(cb, prepassPlans);

    if (!rasterMode)
        prepareToolDepthCuedLines(u, vp, referenceViewport);

    // With more than one tile the clear colour is only ever seen in the gaps between them,
    // which is what turns those gaps into a frame.
    const QColor clearColor = m_captureTransparentBackground
        ? QColor(0, 0, 0, 0)
        : (framed
               ? RenderWidgetInternal::tileFrameColorFor(
                     m_renderSettings.sceneBackgroundBottomColor,
                     m_renderSettings.sceneBackgroundTopColor)
               : m_renderSettings.sceneBackgroundBottomColor);
    // Stencil starts at the solid cut's bias, not zero: see kSolidCutStencilBias. Nothing
    // else in this pass uses stencil, so the value is otherwise inert.
    cb->beginPass(renderTarget(), clearColor, { 1.0f, kSolidCutStencilBias }, u);
    // Bound even when the backdrop is not drawn (a transparent capture): every later viewport
    // in the pass then carries its scissor too.
    setPassViewport(cb, m_sceneBackgroundPipeline.get(), { 0, 0, float(sz.width()), float(sz.height()) });

    // The backdrop is a full-screen quad shaded from its own interpolated clip coordinates,
    // so drawing it once per tile viewport gives every tile the whole gradient rather than
    // its slice of one gradient stretched across the view -- which is what makes a tile read
    // as a small viewport of its own instead of a window cut into a larger picture.
    //
    // A single tile draws it across the whole target instead. The gradient only varies with
    // height and the tile spans all of it, so nothing inside the tile changes; what does is
    // the strip left beside it for the quality histogram, which would otherwise keep the flat
    // clear colour and show through the translucent panel as a hard vertical edge. With
    // several tiles that strip is one more gap, framed like the others.
    //
    // Clearing to alpha 0 is not enough on its own for a transparent capture: drawing the
    // quad would paint the backdrop straight back over the cleared buffer.
    //
    // The backdrop also sets the depth of what it covers to the far plane (the viewport's depth
    // range is [1, 1] whatever the triangle's z), which changes nothing here, where the depth was
    // just cleared, and is what lets a loupe start afresh over a view already drawn.
    const auto drawBackdrop = [&](QRhiViewport viewport) {
        const std::array<float, 4> area = viewport.viewport();
        cb->setViewport(QRhiViewport(area[0], area[1], area[2], area[3], 1.0f, 1.0f));
        cb->draw(3);
    };
    if (!m_captureTransparentBackground && m_sceneBackgroundPipeline && m_sceneBackgroundSrb) {
        cb->setGraphicsPipeline(m_sceneBackgroundPipeline.get());
        setShaderResourcesWithOffset(cb, m_sceneBackgroundSrb.get(), 0);
        for (const RenderFramePlan &plan : tilePlans)
            drawBackdrop(framed ? plan.rhiViewport() : QRhiViewport(0, 0, float(sz.width()), float(sz.height())));
    }

    // Each stage runs across every tile before the next one starts, which keeps the draw
    // order of a single tile exactly what it was before the view could be split.
    // Wire, edges, box and points of the layers in a fill group, drawn right after it.
    const auto drawLayerOverlays = [&](const std::vector<RenderFramePlan> &plans, bool transparent) {
        for (const RenderFramePlan &plan : plans)
            renderSceneBufferItems(cb, plan, plan.wireItems, transparent);
        for (const RenderFramePlan &plan : plans)
            renderSceneBufferItems(cb, plan, plan.edgeItems, transparent);
        for (const RenderFramePlan &plan : plans)
            renderSceneBufferItems(cb, plan, plan.boundingBoxItems, transparent);
        for (const RenderFramePlan &plan : plans)
            renderScenePointItems(cb, plan, transparent);
    };
    const auto drawLayers = [&](const std::vector<RenderFramePlan> &plans) {
        for (const RenderFramePlan &plan : plans) {
            if (plan.hasFillPass())
                renderSceneFillPass(cb, plan, false);
        }
        // Before the cap and the transparent fills, which blend over them: the wire on the
        // inside of a cut solid shows through a translucent cap, and a layer's wire behind
        // another's transparent surface is seen through that surface, not drawn over it.
        drawLayerOverlays(plans, false);
        // After every fill, because the cap is depth-tested against the whole scene.
        for (const RenderFramePlan &plan : plans) {
            if (plan.hasFillPass())
                renderSceneSolidCut(cb, plan);
        }
        // Over everything opaque, which they must show through, caps included.
        for (const RenderFramePlan &plan : plans) {
            if (plan.hasFillPass())
                renderSceneFillPass(cb, plan, true);
        }
        // Over their own transparent surface, which would otherwise tint them.
        drawLayerOverlays(plans, true);
    };
    const auto drawProjectedAndDecorators = [&](const std::vector<RenderFramePlan> &plans) {
        for (const RenderFramePlan &plan : plans) {
            if (plan.hasRasterProjectedPass())
                renderSceneRasterProjected(cb, plan);
        }
        for (const RenderFramePlan &plan : plans)
            renderSceneDecoratorItems(cb, plan);
    };
    // In RasterImage mode the raster must be a screen-space overlay over the
    // 3D scene (no depth test), controlled by raster opacity.
    const auto drawBackplates = [&](const std::vector<RenderFramePlan> &plans) {
        for (const RenderFramePlan &plan : plans) {
            if (plan.hasRasterBackplatePass())
                renderSceneRasterBackplates(cb, plan);
        }
    };
    const auto drawSelections = [&](const std::vector<RenderFramePlan> &plans) {
        for (const RenderFramePlan &plan : plans)
            renderSceneSelectionItems(cb, plan);
    };
    drawLayers(tilePlans);
    // Under the layers where they are in front of it, over them where they are behind: tested
    // against the depth of everything drawn so far, writing none of its own. One tile, as the
    // trackball gizmo: the camera is shared.
    if (frameGrid.active && m_gridPipeline && m_gridSrb && m_gridVbuf) {
        cb->setGraphicsPipeline(m_gridPipeline.get());
        cb->setShaderResources(m_gridSrb.get());
        cb->setViewport(RenderWidgetInternal::rhiViewportFor(referenceTile.rect, sz));
        const QRhiCommandBuffer::VertexInput gridInput(m_gridVbuf.get(), 0);
        cb->setVertexInput(0, 1, &gridInput);
        cb->draw(4);
    }
    drawProjectedAndDecorators(tilePlans);
    if (!rasterMode) {
        cb->setViewport(
            RenderWidgetInternal::rhiViewportFor(referenceTile.rect, sz));
        drawToolDepthCuedLines(cb);
    }

    drawBackplates(tilePlans);

    if (drawTrackballGizmo && m_trackballGizmoPipeline && m_trackballGizmoVbuf && m_trackballGizmoSrb) {
        cb->setGraphicsPipeline(m_trackballGizmoPipeline.get());
        cb->setShaderResources(m_trackballGizmoSrb.get());
        // The orbit sphere sits on the shared camera's centre, so it belongs in one tile.
        cb->setViewport(RenderWidgetInternal::rhiViewportFor(referenceTile.rect, sz));
        const QRhiCommandBuffer::VertexInput gv(m_trackballGizmoVbuf.get(), 0);
        cb->setVertexInput(0, 1, &gv);
        cb->draw(m_trackballGizmoVertexCount);
    }

    if (!rasterMode && drawCurrentMeshHighlight)
        drawCurrentMeshOutline(cb, sz);

    drawSelections(tilePlans);

    if (!rasterMode && needMvpForFrame) {
        updateBoundingBoxCornersOverlayPlacement(vp, view, referenceTile.rect);
    }

    // Each loupe over the finished view: its backdrop, which also resets the depth there, then
    // what its plan holds, in the order the view draws it
    for (size_t loupe = 0; loupe < loupePlans.size(); ++loupe) {
        const RenderFramePlan &plan = loupePlans[loupe];
        if (m_sceneBackgroundPipeline && m_sceneBackgroundSrb) {
            cb->setGraphicsPipeline(m_sceneBackgroundPipeline.get());
            setShaderResourcesWithOffset(
                cb, m_sceneBackgroundSrb.get(),
                loupe < size_t(kBackdropLoupeRecords) ? quint32(1 + loupe) * backdropStride : 0);
            drawBackdrop(plan.rhiViewport());
        }
        const std::vector<RenderFramePlan> one{ plan };
        drawLayers(one);
        drawProjectedAndDecorators(one);
        drawBackplates(one);
        drawSelections(one);
    }

    cb->endPass();

    const float cpuMs = m_frameTimer.nsecsElapsed() / 1e6f;

    const bool gpuTimingSupported = m_rhi->isFeatureSupported(QRhi::Timestamps);
    float gpuMs = 0.0f;
    bool gpuSampleValid = false;
    if (gpuTimingSupported) {
        // API returns elapsed seconds for the last completed frame.
        const double gpuSeconds = cb->lastCompletedGpuTime();
        if (gpuSeconds > 0.0) {
            gpuMs = static_cast<float>(gpuSeconds * 1000.0);
            gpuSampleValid = true;
        }
    }

    emit frameRendered(cpuMs, gpuMs, gpuTimingSupported, gpuSampleValid);
    if (m_toolOverlayWidget)
        m_toolOverlayWidget->update();
}
