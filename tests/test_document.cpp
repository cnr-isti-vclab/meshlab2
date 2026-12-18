#include <QtTest/QtTest>
#include <QSignalSpy>
#include <QBuffer>
#include <QDataStream>
#include <QFile>
#include <QTextStream>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/algorithms/create/platonic.h>
#include <cmath>
#include <set>
#include <clocale>

#include "document.h"
#include "document_internal.h"
#include "testdatasets.h"
#include "filedialogdirectory.h"
#include "textureassociationutils.h"
#include "textureresampling.h"
#include <QImageReader>
#include "layerdata.h"
#include "meshscalars.h"
#include "helperprocess.h"
#include "processmemoryinfo.h"
#include <vcg/complex/allocate.h>
#include <vcg/math/lens_distortion.h>
#include <vcg/space/planar_polygon_tessellation.h>
#include <vcg/complex/algorithms/stream_order.h>
#include <wrap/io_trimesh/export_obj.h>
#include <wrap/io_trimesh/export_stl.h>
#include <wrap/io_trimesh/import_obj.h>
#include <wrap/io_trimesh/io_mask.h>
#if __has_include(<laszip/laszip_api.h>)
#include <laszip/laszip_api.h>
#endif
#if __has_include(<E57SimpleWriter.h>)
#include <E57SimpleReader.h>
#include <E57SimpleWriter.h>
#endif
#if __has_include(<lib3mf_implicit.hpp>)
#include <lib3mf_implicit.hpp>
#endif

namespace {

QVector3D firstVertexPosition(const VCGMesh &mesh)
{
    for (const VCGVertex &vertex : mesh.vert) {
        if (!vertex.IsD())
            return QVector3D(vertex.cP().X(), vertex.cP().Y(), vertex.cP().Z());
    }
    return {};
}

}

class DocumentTests : public QObject
{
    Q_OBJECT

private slots:
    // Document and built-in I/O integration tests.
    void cameraShotProjectsThroughImageCenter();
    void cameraShotUnprojectsImageCenter();
    void cameraShotRenderMatricesMatchProjection();
    void cameraShotRenderMatricesMatchProjectionOffCentreAndOrthographic();
    void cameraShotRaysAndDirectionsFollowTheProjection();
    void cameraShotReadsUnsupportedTypesAsPerspective();
    void cameraFrustumRoundTripsThroughSetFrustum();
    void logReplaceLastEntryOnCarriageReturn();
    void logEntriesCarryASeverityLevel();
    void logEntriesCarryATimestampOutsideTheMessage();
    void everyFilterRunReportsItsDuration();
    void undoRestoresDynamicFilterBounds();
    void undoNodeActionIsTheOneThatProducedTheState();
    void progressLogIsTransientAndRemovedOnCompletion();
    void helperProcessLoopEndsWhenTheEventPumpReapsTheChild();
    void helperProcessEchoesHelperOutputAndItsPid();
    void helperProcessCancelKillsTheWholeProcessGroup();
    void layerDataSurvivesUndoAndRedo();
    void perMeshColorSurvivesUndoAndRedo();
    void setMeshColorFilterUndoesAndRedoesWithoutACopy();
    void undoKeepsUnchangedLayers();
    void undoRootAndPurgeKeepTheDocumentOnTheCurrentNode();
    void rasterRevisionsDoNotCollideAcrossBranches();
    void rasterPlaneEditedInMemoryIsChanged();
    void reloadKeepsTheLayerName();
    void customAttributesSurviveUndoAndDuplication();
    void layerDataIsDroppedWhenGeometryChanges();
    void layerDataIsSharedByADuplicatedLayer();
    void layerDataKeyMustBeNamespaced();
    void layerDataIsCountedInTheMemoryReport();
    void loadMeshAddsLayerAndEmitsSignal();
    void loadComputesFaceNormalsAndKeepsImportedVertexNormals();
    void planarPolygonTessellationHandlesConcavity();
    void planarContoursTessellateToConstrainedDelaunay();
    void inCircleIsExactNearCocircularPoints();
    void planarContoursAcceptTouchingInput();
    void planarRefinementReachesTheMinimumAngle();
    void planarRefinementHandlesThinRegions();
    void loadConcavePolygonFormatsPreserveFauxEdges();
    void loadObjWithMissingMaterialLibrary();
    void factoryDefaultObjImporterIsVcglib();
    void fileDialogsRememberWhereYouWere();
    void plyListLongerThanItsDestinationIsRefused();
    void objEdgeOutsideTheVerticesIsRefused();
    void ptxScansOpenMergedOrAsLayers();
    void failedLoadSaysWhyNotJustThatItFailed();
    void addRasterImageCreatesDocumentLayer();
    void currentLayerKindFollowsMeshAndRasterSelection();
    void loadRasterImageReadsFile();
    void unreadableImageSaysWhyItCannotBeRead();
    void legacyTargaLoadsThroughTheStbFallback();
    void loadMeshLabProjectLoadsMeshesAndTransforms();
    void saveMeshLabProjectKeepsLayersWithoutAFile();
    void saveMeshLabProjectWritesWhatChangedUnderUniqueNames();
    void theDocumentFolderComesFromTheFirstFileThenTheProject();
    void visibilitySetsShowTheirLayersAndSayWhenTheyAreShown();
    void visibilitySetsSurviveAProjectRoundTripWhateverIsLeftOut();
    void definingRenamingRedefiningAndDeletingASetAreUndoSteps();
    void aFiltersSetGetsAUniqueName();
    void aSetCanBeMovedInTheOrder();
    void theUnitIsUnknownUntilSetAndIsPartOfTheUndoStateAndTheProject();
    void aFilesOwnUnitBecomesTheDocumentsOnlyWhenNothingElseHasSaidSo();
    void aThreeMFRecordsTheDocumentsUnit();
    void layersCanBeAddedToAndRemovedFromASet();
    void loadMeshLabProjectLoadsRastersAndCamera();
    void rasterCameraUndoRedoRestoresShot();
    void lensUndistortsWhatItDistortsUpToItsFold();
    void projectKeepsTheLensAndPlanesSavedFromMemory();
    void undistortedPlanesMatchThePhotosBeforeTheLens();
    void lensChangeIsOneUndoStepAndRedecodesThePhotos();
    void colmapModelOpensAsTheProjectItWasMadeFrom();
    void colmapCameraModelsMapOntoTheLens();
    void colmapReprojectsARealScanUnderAPixel();
    void undoRedoRestoresMeshList();
    void movingALayerChangesItsPositionAndNotItsId();
    void movingARasterChangesItsPositionAndNotItsId();
    void undoTreeBranchingPreservesAlternateFuture();
    void undoSerialsSurviveRenumbering();
    void memoryStatsCountCustomAttributes();
    void polylineLayerWalksItsEdgeGraph();
    void memoryStatsDeduplicateImagesAndTrackUndoOwnership();
    void memoryStatsIncludeSelectionAndPendingSnapshots();
    void attributeLayersStoreOnlyTheElementsThatDifferFromTheCopy();
    void aSelectionChangeCostsTheNextStateNoCopyOfTheMesh();
    void aFullStepUndoesAFaceEdgeSelection();
    void colorAndScalarChangesShareTheGeometryCopy();
    void jumpingRestoresTheTargetAcrossFullAndDeltaSteps();
    void aMemoryBudgetKeepsTheNewestStatesThatFit();
    void selectionDeltaUndoCoversEdges();
    void undoMemoryBudgetAndPressurePurgeSafely();
    void processMemoryInfoReportsCurrentProcess();
    void openDialogFilterContainsKnownFormats();
    void saveAndLoad3MFRoundTrip();
    void threeMFVertexColorsRoundTrip();
    void threeMFCornerColorsThatDisagreeBecomeFaceColors();
    void threeMFScenesRoundTripVisibleLayers();
    void textFormatsIgnoreTheNumericLocale();
    void trueFormRoundTripsObjAndStl();
    void stlOpensWithDuplicateVerticesMerged();
    void stlFaceColorsLoadInBothConventions();
    void polygonalOffExportKeepsEveryWellFormedQuad();
    void plyWithLongPerVertexListLoads();
    void plyFloatVertexColorsLoad();
    void plyEdgeColorsLoadAndRoundTrip();
    void plyEdgeScalarsRoundTrip();
    void plyScalarsRoundTrip();
    void plyReadsOtherToolsProperties();
    void polygonalOffExportSurvivesMalformedFaces();
    void saveAndLoadEmbeddedGLBTexture();
    void saveAndLoadDracoGLB();
    void polygonExportKeepsAQuadWithItsOtherHalfDeleted();
    void savingIgnoresTextureCoordinatesTheMeshLacks();
    void gltfPolylineRoundTrips();
    void gltfKeepsItsFrameUnlessAskedToRotate();
    void usdReadsPolygonsSubsetsAndTextures();
    void usdReadsYUpLeftHandedAndUnauthoredUnit();
    void usdReadsReferencesAndMirroredInstances();
    void usdRoundTripsALayer();
    void usdScenesRoundTripVisibleLayers();
    void reloadKeepsMaterialChannelTextures();
    void gltfFacesUseTheirOwnMaterial();
    void materialsRoundTripThroughGltfAndUsd();
    void textureNumberingPutsBaseColorsFirst();
    void resamplingCopiesWhatMovedByTexelSymmetries();
    void savingWithoutAMaskWritesWhatTheLayerHolds();
    void e57SavesAConstantColor();
    void e57RoundTripsPointAttributes();
    void e57PinholeImagesBecomeRasters();
    void e57PanoramasBecomePinholeViews();
    void e57FarFromZeroKeepsItsPrecision();
    void lasFarFromZeroKeepsItsPrecision();
    void lasLoadOptions();
    void lasScalarsKeepTheirFields();
    void usdWritesEachVertexScalarByName();
    void layersFloatCannotHoldAreRefused();
    void fbxImportsLayersAndMaterials();
    void misnamedTexturesAreFound();
    void gltfNodeMatricesAndMirroring();
    void gltfAccessorsRespectBufferViews();
    void theDocumentOriginTravelsWithTheProject();
    void savingWritesTheTexturesNoFileHolds();
    void savingNamesTheLayersFileAndUndoKeepsIt();
    void savingOneTextureOrPlaneNamesItsFile();
    void savePlyPreservesWedgeTexcoordsWhenVertexTexcoordsExist();
    void savePolygonalFormatsHonorFauxEdgesAndTriangulationOption();
    void benchmarkLoadMesh();
};

void DocumentTests::cameraShotProjectsThroughImageCenter()
{
    CameraShot shot = CameraShot::defaultPerspectiveForImageSize(QSize(1000, 500));
    QVERIFY(shot.isValid());
    QCOMPARE(shot.viewportPx(), QSize(1000, 500));
    QCOMPARE(shot.cameraType(), CameraShot::CameraType::Perspective);

    const QVector2D projected = shot.project(QVector3D(0.0f, 0.0f, -10.0f));
    QVERIFY(std::abs(projected.x() - 500.0f) < 1e-3f);
    QVERIFY(std::abs(projected.y() - 250.0f) < 1e-3f);
    QVERIFY(std::abs(shot.depth(QVector3D(0.0f, 0.0f, -10.0f)) - 10.0f) < 1e-3f);
}

void DocumentTests::cameraShotUnprojectsImageCenter()
{
    CameraShot shot = CameraShot::defaultPerspectiveForImageSize(QSize(1000, 500));
    QVERIFY(shot.isValid());

    const QVector3D world = shot.unproject(QVector2D(500.0f, 250.0f), 10.0f);
    QVERIFY(std::abs(world.x()) < 1e-3f);
    QVERIFY(std::abs(world.y()) < 1e-3f);
    QVERIFY(std::abs(world.z() + 10.0f) < 1e-3f);

    const QVector2D projected = shot.project(world);
    QVERIFY(std::abs(projected.x() - 500.0f) < 1e-3f);
    QVERIFY(std::abs(projected.y() - 250.0f) < 1e-3f);
}

void DocumentTests::cameraShotRenderMatricesMatchProjection()
{
    CameraShot shot = CameraShot::defaultPerspectiveForImageSize(QSize(1000, 500));
    QVERIFY(shot.isValid());

    const float nearPlane = 0.1f;
    const float farPlane = 100.0f;
    const QMatrix4x4 proj = shot.projectionMatrix(nearPlane, farPlane);
    const QMatrix4x4 view = shot.viewMatrix();
    const QMatrix4x4 mvp = proj * view;

    // Verify clip_w is positive for visible points (z_view must be negative).
    // If clip_w <= 0, depth is inverted and all visible geometry is GPU-clipped.
    const QVector3D testPoint(0.0f, 0.0f, -10.0f);
    const QVector4D clip0 = view * QVector4D(testPoint, 1.0f);
    QVERIFY2(
        clip0.z() < 0.0f,
        qPrintable(QStringLiteral("z in view space must be negative for visible "
                                  "geometry, got %1")
                       .arg(clip0.z())));
    const QVector4D clipProj = proj * clip0;
    QVERIFY2(
        clipProj.w() > 0.0f,
        qPrintable(QStringLiteral("clip_w must be positive for visible geometry "
                                  "(depth convention check), got %1")
                       .arg(clipProj.w())));
    const float zNdc = clipProj.z() / clipProj.w();
    QVERIFY2(
        zNdc >= -1.0f && zNdc <= 1.0f,
        qPrintable(QStringLiteral("z_ndc must be within [-1, 1] for visible "
                                  "geometry, got %1")
                       .arg(zNdc)));

    auto matrixProject = [&](const QVector3D &world) {
        QVector4D clip = mvp * QVector4D(world, 1.0f);
        if (std::abs(clip.w()) > 1e-6f)
            clip /= clip.w();
        // VCG's shot.project() uses y=0-at-bottom convention; match it here.
        return QVector2D(
            (clip.x() * 0.5f + 0.5f) * 1000.0f,
            (clip.y() * 0.5f + 0.5f) * 500.0f);
    };

    const QVector3D points[] = {
        QVector3D(0.0f, 0.0f, -10.0f),
        QVector3D(1.0f, 0.5f, -10.0f),
        QVector3D(-0.75f, -0.25f, -8.0f)
    };
    for (const QVector3D &point : points) {
        const QVector2D expected = shot.project(point);
        const QVector2D actual = matrixProject(point);
        QVERIFY(std::isfinite(actual.x()));
        QVERIFY(std::isfinite(actual.y()));
        QVERIFY2(
            std::abs(actual.x() - expected.x()) < 1e-3f,
            qPrintable(QStringLiteral("x actual=%1 expected=%2")
                           .arg(actual.x(), 0, 'f', 6)
                           .arg(expected.x(), 0, 'f', 6)));
        QVERIFY2(
            std::abs(actual.y() - expected.y()) < 1e-3f,
            qPrintable(QStringLiteral("y actual=%1 expected=%2")
                           .arg(actual.y(), 0, 'f', 6)
                           .arg(expected.y(), 0, 'f', 6)));
    }
}

// The matrices the GPU path draws with must put a point where project() says it is, whatever
// the camera type and wherever the principal point is: a raster overlay is only correct if
// the two agree. A centred principal point hides the horizontal half of this, because the
// two extents of an axis only differ in which one is called "left"; a calibrated camera
// never has it exactly centred.
void DocumentTests::cameraShotRenderMatricesMatchProjectionOffCentreAndOrthographic()
{
    constexpr int kWidth = 800;
    constexpr int kHeight = 600;
    const QPointF centres[] = { { 400, 300 }, { 380, 300 }, { 400, 310 }, { 365, 322 } };
    for (const bool orthographic : { false, true }) {
        for (const QPointF &centre : centres) {
            CameraShot::VcgShot vcgShot;
            vcg::Camera<float> &camera = vcgShot.Intrinsics;
            camera.cameraType = orthographic ? vcg::Camera<float>::ORTHO
                                             : vcg::Camera<float>::PERSPECTIVE;
            camera.ViewportPx = vcg::Point2i(kWidth, kHeight);
            camera.CenterPx = vcg::Point2f(float(centre.x()), float(centre.y()));
            // Orthographic: world units per pixel, an 8 x 6 view volume. Perspective: mm.
            camera.PixelSizeMm = orthographic ? vcg::Point2f(0.01f, 0.01f) : vcg::Point2f(0.05f, 0.05f);
            camera.FocalMm = 40.0f;
            vcgShot.LookAt(5, 3, 20, 0.5f, 0.2f, 0, 0, 1, 0);
            const CameraShot shot = CameraShot::fromVcgShot(vcgShot);
            QVERIFY(shot.isValid());

            const QMatrix4x4 mvp = shot.projectionMatrix(2.0f, 80.0f) * shot.viewMatrix();
            for (int i = 0; i < 125; ++i) {
                const QVector3D world(float(i % 5) - 2.0f, float((i / 5) % 5) - 2.0f,
                                      float(i / 25) - 2.0f);
                QVector4D clip = mvp * QVector4D(world, 1.0f);
                QVERIFY(clip.w() > 0.0f);
                clip /= clip.w();
                const QVector2D expected = shot.project(world);
                const QString where = QStringLiteral("%1, centre %2,%3, point %4")
                                          .arg(orthographic ? "orthographic" : "perspective")
                                          .arg(centre.x()).arg(centre.y()).arg(i);
                QVERIFY2(std::abs((clip.x() * 0.5f + 0.5f) * kWidth - expected.x()) < 1e-2f,
                         qPrintable(where));
                QVERIFY2(std::abs((clip.y() * 0.5f + 0.5f) * kHeight - expected.y()) < 1e-2f,
                         qPrintable(where));
            }
        }
    }
}

// SetFrustum takes the extents of a view volume and GetFrustum gives them back; the
// horizontal pair used to come back mirrored.
// What a raster filter asks of a camera: the ray through a pixel, and the direction from a
// point back to it. Rays leave the viewpoint in perspective and run parallel in orthographic,
// which has no single point to look back at.
void DocumentTests::cameraShotRaysAndDirectionsFollowTheProjection()
{
    for (const bool orthographic : { false, true }) {
        CameraShot::VcgShot vcgShot;
        vcg::Camera<float> &camera = vcgShot.Intrinsics;
        camera.cameraType = orthographic ? vcg::Camera<float>::ORTHO : vcg::Camera<float>::PERSPECTIVE;
        camera.ViewportPx = vcg::Point2i(800, 600);
        camera.CenterPx = vcg::Point2f(400, 300);
        camera.PixelSizeMm = orthographic ? vcg::Point2f(0.01f, 0.01f) : vcg::Point2f(0.05f, 0.05f);
        camera.FocalMm = 40.0f;
        vcgShot.LookAt(5, 3, 20, 0.5f, 0.2f, 0, 0, 1, 0);
        const CameraShot shot = CameraShot::fromVcgShot(vcgShot);
        QVERIFY(shot.isValid());
        QCOMPARE(shot.isOrthographic(), orthographic);

        // A ray through a pixel hits the world point that projects to that pixel, from any depth.
        const QVector3D world(1.0f, -2.0f, 3.0f);
        const QVector2D pixel = shot.project(world);
        QVector3D origin, direction;
        QVERIFY(shot.viewRayThrough(pixel, origin, direction));
        QVERIFY(qAbs(direction.length() - 1.0f) < 1e-5f);
        const float t = QVector3D::dotProduct(world - origin, direction);
        QVERIFY2((origin + direction * t - world).length() < 1e-3f, orthographic ? "ortho" : "persp");

        if (orthographic) {
            // Every pixel's ray is parallel to the axis; the viewpoint is not special.
            QVector3D otherOrigin, otherDirection;
            QVERIFY(shot.viewRayThrough(QVector2D(0.0f, 0.0f), otherOrigin, otherDirection));
            QVERIFY((otherDirection - direction).length() < 1e-5f);
            QVERIFY((shot.directionToCamera(world) + shot.viewDirection()).length() < 1e-5f);
            QVERIFY((shot.directionToCamera(QVector3D(9, 9, 9)) - shot.directionToCamera(world)).length() < 1e-6f);
        } else {
            QVERIFY((origin - shot.viewPoint()).length() < 1e-4f);
            const QVector3D toEye = (shot.viewPoint() - world).normalized();
            QVERIFY((shot.directionToCamera(world) - toEye).length() < 1e-5f);
        }
    }
    QVector3D unusedOrigin, unusedDirection;
    QVERIFY(!CameraShot().viewRayThrough(QVector2D(0, 0), unusedOrigin, unusedDirection));
}

// The vcg camera also names isometric and cavalieri, which nothing here draws.
void DocumentTests::cameraShotReadsUnsupportedTypesAsPerspective()
{
    for (const auto type : { vcg::Camera<float>::ISOMETRIC, vcg::Camera<float>::CAVALIERI }) {
        CameraShot::VcgShot vcgShot;
        vcgShot.Intrinsics.cameraType = type;
        QCOMPARE(CameraShot::fromVcgShot(vcgShot).cameraType(), CameraShot::CameraType::Perspective);
    }
}

void DocumentTests::cameraFrustumRoundTripsThroughSetFrustum()
{
    vcg::Camera<float> camera;
    camera.SetFrustum(-1.0f, 3.0f, -2.0f, 2.0f, 10.0f, vcg::Point2i(400, 200));
    float left, right, bottom, top, focal;
    camera.GetFrustum(left, right, bottom, top, focal);
    QCOMPARE(left, -1.0f);
    QCOMPARE(right, 3.0f);
    QCOMPARE(bottom, -2.0f);
    QCOMPARE(top, 2.0f);
    QCOMPARE(focal, 10.0f);
}

void DocumentTests::logReplaceLastEntryOnCarriageReturn()
{
    Document doc;

    doc.writeLog(QStringLiteral("first"));
    doc.writeLog(QStringLiteral("progress\r"));

    const auto &log = doc.logMessages();
    QCOMPARE(log.size(), size_t(1));
    QCOMPARE(log.back().message, QStringLiteral("progress"));
    QCOMPARE(log.back().source, Document::LogSource::Application);
}

// The level is stored, defaults to Info, and is ordered loudest-first so a verbosity
// threshold is a plain comparison (the log panel filters on level <= threshold).
void DocumentTests::logEntriesCarryASeverityLevel()
{
    Document doc;
    QSignalSpy addedSpy(&doc, &Document::logMessageAdded);

    doc.writeLog(QStringLiteral("plain"));
    doc.writeLog(
        QStringLiteral("broke"), Document::LogSource::Application, Document::LogLevel::Error);
    doc.writeLog(
        QStringLiteral("timing 3 ms"), Document::LogSource::VCG, Document::LogLevel::Debug);

    const auto &log = doc.logMessages();
    QCOMPARE(log.size(), size_t(3));
    QCOMPARE(log[0].level, Document::LogLevel::Info);
    QCOMPARE(log[1].level, Document::LogLevel::Error);
    QCOMPARE(log[2].level, Document::LogLevel::Debug);
    QCOMPARE(log[2].source, Document::LogSource::VCG);

    QCOMPARE(addedSpy.count(), 3);
    QCOMPARE(addedSpy.at(1).at(2).value<Document::LogLevel>(), Document::LogLevel::Error);

    QVERIFY(Document::LogLevel::Error < Document::LogLevel::Warning);
    QVERIFY(Document::LogLevel::Warning < Document::LogLevel::Info);
    QVERIFY(Document::LogLevel::Info < Document::LogLevel::Debug);
}

// The stamp lives on the entry, not inside the text: the panel formats it (or omits it)
// according to log.timestamp, and searching or asserting on a message sees the message.
void DocumentTests::logEntriesCarryATimestampOutsideTheMessage()
{
    const qint64 before = QDateTime::currentMSecsSinceEpoch();
    Document doc;
    doc.writeLog(QStringLiteral("hello"));
    const qint64 after = QDateTime::currentMSecsSinceEpoch();

    const Document::LogEntry &entry = doc.logMessages().back();
    QCOMPARE(entry.message, QStringLiteral("hello"));
    QVERIFY(entry.epochMs >= before);
    QVERIFY(entry.epochMs <= after);
    // Startup precedes any message, so an elapsed offset is never negative.
    QVERIFY(Document::applicationStartMSecsSinceEpoch() > 0);
    QVERIFY(entry.epochMs >= Document::applicationStartMSecsSinceEpoch());
}

// The duration is logged by Document::runFilter itself, so it is reported no matter which
// entry point invoked the filter — the menu, the panel's Apply, Python or a tool — and at
// Info, so it is visible without turning on debug logging.
void DocumentTests::everyFilterRunReportsItsDuration()
{
    Document doc;
    QVERIFY(doc.loadMesh(QStringLiteral(TEST_SOURCE_DIR "/tests/data/simple.off")) == 0);

    QString filterKey;
    for (const auto &info : doc.filterInfos()) {
        if (info.descriptor.id == QStringLiteral("measure_mesh_summary")) {
            filterKey = info.key;
            break;
        }
    }
    QVERIFY(!filterKey.isEmpty());

    doc.clearLog();
    QVERIFY2(doc.runFilter(filterKey, {}).success, "mesh_info filter did not run");

    const Document::LogEntry *durationEntry = nullptr;
    for (const auto &entry : doc.logMessages()) {
        if (entry.message.contains(QStringLiteral("completed in")))
            durationEntry = &entry;
    }
    QVERIFY2(durationEntry, "no completion line was logged for the filter run");
    QCOMPARE(durationEntry->level, Document::LogLevel::Info);
    // Named by its display name, and carrying a millisecond figure.
    QVERIFY2(
        durationEntry->message.contains(QStringLiteral(" ms")),
        qPrintable(durationEntry->message));
    static const QRegularExpression msFigure(QStringLiteral("completed in \\d+\\.\\d\\d ms$"));
    QVERIFY2(msFigure.match(durationEntry->message).hasMatch(), qPrintable(durationEntry->message));

    // A failed run is timed too, so a filter that dies still says how long it took.
    doc.clearLog();
    MeshFilterParameterValues bad;
    bad.insert(QStringLiteral("nonexistentParameter"), 1.0);
    doc.runFilter(filterKey, bad);
    bool sawFailureDuration = false;
    for (const auto &entry : doc.logMessages()) {
        if (entry.message.contains(QStringLiteral("failed after")))
            sawFailureDuration = true;
    }
    QVERIFY(sawFailureDuration);
}

// Dynamic parameter bounds (@faceCount and friends) are resolved from the current mesh.
// An undo changes the mesh under them, but every refresh trigger in the UI bails out while
// isRestoringUndoRedo() is true, so without undoRestoreCompleted() the bounds stay frozen
// at the simplified mesh and a decimation dialog caps the target at the *old* face count.
void DocumentTests::undoRestoresDynamicFilterBounds()
{
    Document doc;
    QVERIFY(doc.loadMesh(QStringLiteral(TEST_SOURCE_DIR "/tests/sample_mesh/sphere_40kv.ply")) == 0);
    const int originalFaces = doc.mesh(0).mesh.FN();
    QVERIFY(originalFaces > 100);

    auto targetFaceBounds = [&doc]() {
        for (const auto &info : doc.filterInfos()) {
            if (info.descriptor.id != QStringLiteral("simplify_by_quadric_edge_collapse_vcglib"))
                continue;
            for (const auto &p : info.descriptor.parameters) {
                if (p.id == QStringLiteral("TargetFaceNum"))
                    return std::pair<int, int>(p.defaultValue.toInt(), p.maxValue.toInt());
            }
        }
        return std::pair<int, int>(-1, -1);
    };

    const auto beforeBounds = targetFaceBounds();
    QCOMPARE(beforeBounds.second, originalFaces);
    QCOMPARE(beforeBounds.first, std::max(1, originalFaces / 2));

    QString decimationKey;
    for (const auto &info : doc.filterInfos()) {
        if (info.descriptor.id == QStringLiteral("simplify_by_quadric_edge_collapse_vcglib")) {
            decimationKey = info.key;
            break;
        }
    }
    QVERIFY(!decimationKey.isEmpty());

    MeshFilterParameterValues params;
    params.insert(QStringLiteral("TargetFaceNum"), originalFaces / 4);
    QVERIFY2(doc.runFilter(decimationKey, params).success, "decimation did not run");
    QVERIFY(doc.mesh(0).mesh.FN() < originalFaces);
    QCOMPARE(targetFaceBounds().second, doc.mesh(0).mesh.FN());

    // The restore-completed signal is the only notification that arrives with the
    // restoring flag already cleared, so it is what a view can safely refresh from.
    QSignalSpy restoredSpy(&doc, &Document::undoRestoreCompleted);
    QVERIFY(doc.canUndo());
    QVERIFY(doc.undo());
    QCOMPARE(doc.mesh(0).mesh.FN(), originalFaces);
    QCOMPARE(restoredSpy.count(), 1);

    // Re-resolved after the undo, the bounds match the restored mesh again.
    const auto afterBounds = targetFaceBounds();
    QCOMPARE(afterBounds.second, originalFaces);
    QCOMPARE(afterBounds.first, beforeBounds.first);
}

// A node records the action that produced it, exactly one, on the node the action created.
// Informational filters create no node: they are appended to the current node's trailing
// list and migrate to the next node's prefix list, so undoNodeScriptActions() can return
// several filter calls while only one of them made the state. Replaying the wrong one is
// the trap this distinction exists to avoid.
void DocumentTests::undoNodeActionIsTheOneThatProducedTheState()
{
    Document doc;
    QVERIFY(doc.loadMesh(QStringLiteral(TEST_SOURCE_DIR "/tests/sample_mesh/sphere_40kv.ply")) == 0);

    auto keyFor = [&doc](const QString &filterId) {
        for (const auto &info : doc.filterInfos()) {
            if (info.descriptor.id == filterId)
                return info.key;
        }
        return QString();
    };
    const QString decimationKey = keyFor(QStringLiteral("simplify_by_quadric_edge_collapse_vcglib"));
    const QString infoKey = keyFor(QStringLiteral("measure_mesh_summary"));
    QVERIFY(!decimationKey.isEmpty());
    QVERIFY(!infoKey.isEmpty());

    const int targetFaces = doc.mesh(0).mesh.FN() / 4;
    MeshFilterParameterValues params;
    params.insert(QStringLiteral("TargetFaceNum"), targetFaces);
    QVERIFY2(doc.runFilter(decimationKey, params).success, "decimation did not run");

    // An informational call afterwards must not become the node's action.
    QVERIFY2(doc.runFilter(infoKey, {}).success, "mesh_info did not run");

    int currentNode = -1;
    QString label;
    QString treeFilterKey;
    for (const auto &info : doc.undoTreeInfo()) {
        if (info.isCurrent) {
            currentNode = info.nodeId;
            label = info.label;
            treeFilterKey = info.filterKey;
            break;
        }
    }
    QVERIFY(currentNode >= 0);

    const std::optional<ScriptAction> action = doc.undoNodeAction(currentNode);
    QVERIFY(action.has_value());
    QCOMPARE(action->kind, QStringLiteral("filter"));
    QCOMPARE(action->filterKey, decimationKey);
    QCOMPARE(action->params.value(QStringLiteral("TargetFaceNum")).toInt(), targetFaces);

    // The display info carries the same key, which is what gates the context-menu entry.
    QCOMPARE(treeFilterKey, decimationKey);
    QVERIFY(!label.isEmpty());

    // The flattening accessor sees both calls; the single-action one does not.
    const auto allActions = doc.undoNodeScriptActions(currentNode);
    QVERIFY2(allActions.size() >= 2, qPrintable(QStringLiteral("got %1").arg(allActions.size())));
    QVERIFY(std::any_of(allActions.cbegin(), allActions.cend(),
        [&](const ScriptAction &a) { return a.filterKey == infoKey; }));

    // The root was produced by nothing, so it offers no action to reopen.
    int rootNode = -1;
    for (const auto &info : doc.undoTreeInfo()) {
        if (info.parentId < 0) {
            rootNode = info.nodeId;
            break;
        }
    }
    QVERIFY(rootNode >= 0);
    QVERIFY(!doc.undoNodeAction(rootNode).has_value());
    QVERIFY(doc.undoNodeAction(9999) == std::nullopt);
}

// Progress occupies a single transient line that overwrites itself and is gone once
// the operation ends, so a finished filter leaves no progress trace in the log.
namespace {

HelperProcess::Request shellRequest(const QString &script, const QString &label)
{
    HelperProcess::Request request;
    request.program = QStringLiteral("/bin/sh");
    request.arguments = {QStringLiteral("-c"), script};
    request.label = label;
    return request;
}

}

namespace {

// Stands in for a plugin's intermediate -- an abstract domain, a solver state. Counts its
// live instances so a test can tell sharing from copying.
class ProbeLayerData : public LayerData
{
public:
    explicit ProbeLayerData(QString tag, bool survives = false)
        : m_tag(std::move(tag)), m_survives(survives) { ++s_live; }
    ~ProbeLayerData() override { --s_live; }

    QString describe() const override { return QStringLiteral("probe(%1)").arg(m_tag); }
    bool survivesGeometryChange() const override { return m_survives; }
    std::size_t approximateBytes() const override { return 4096; }

    static int live() { return s_live; }

private:
    QString m_tag;
    bool m_survives;
    static int s_live;
};
int ProbeLayerData::s_live = 0;

const QString kProbeKey = QStringLiteral("meshlab2.test.probe/domain");

int addTinyMesh(Document &doc, const QString &name)
{
    VCGMesh m;
    vcg::tri::Allocator<VCGMesh>::AddVertices(m, 3);
    m.vert[0].P() = vcg::Point3f(0, 0, 0);
    m.vert[1].P() = vcg::Point3f(1, 0, 0);
    m.vert[2].P() = vcg::Point3f(0, 1, 0);
    vcg::tri::Allocator<VCGMesh>::AddFace(m, 0, 1, 2);
    vcg::tri::UpdateBounding<VCGMesh>::Box(m);
    return doc.addMesh(m, name, vcg::tri::io::Mask::IOM_VERTCOORD);
}

}

// The point of the whole facility: a plugin's intermediate has to come back with an undo,
// and go away again with a redo, without the plugin being asked to copy anything.
void DocumentTests::layerDataSurvivesUndoAndRedo()
{
    Document doc;
    const int index = addTinyMesh(doc, QStringLiteral("Layer"));
    QVERIFY(index >= 0);
    QVERIFY(!doc.layerData(index, kProbeKey));

    doc.beginUndoStep(QStringLiteral("Install probe"));
    doc.setLayerData(index, kProbeKey, std::make_shared<ProbeLayerData>(QStringLiteral("a")));
    doc.endUndoStep(true);

    auto installed = doc.layerData(index, kProbeKey);
    QVERIFY(installed);
    QCOMPARE(installed->describe(), QStringLiteral("probe(a)"));

    QVERIFY(doc.canUndo());
    doc.undo();
    QVERIFY2(!doc.layerData(index, kProbeKey), "undo did not take the data back off");

    QVERIFY(doc.canRedo());
    doc.redo();
    const auto again = doc.layerData(index, kProbeKey);
    QVERIFY2(again, "redo did not restore the data");
    // Sharing, not copying: redo must hand back the very object, since a plugin may hold
    // pointers into it and a copy would silently diverge.
    QCOMPARE(again.get(), installed.get());
}

// The per-mesh colour is a single Color4b on the mesh itself, not a per-vertex or per-face
// attribute: Set Mesh Color and Set Random Layer Color write it, and the renderer reads it
// for the PerMesh fill colour source. It lives inside VCGMesh, so it rides along in the
// undo snapshot only if the copy that makes the snapshot carries it.
void DocumentTests::perMeshColorSurvivesUndoAndRedo()
{
    Document doc;
    const int index = addTinyMesh(doc, QStringLiteral("Layer"));
    QVERIFY(index >= 0);

    const vcg::Color4b red(220, 30, 40, 255);
    doc.beginUndoStep(QStringLiteral("Set mesh color"));
    doc.mesh(index).mesh.C() = red;
    doc.markMeshGeometryChanged(index, QStringLiteral("set mesh color"));
    doc.endUndoStep(true);
    QCOMPARE(doc.mesh(index).mesh.C(), red);

    // A second, unrelated step, so undo returns to the state that carries the colour
    // rather than to the one before it was ever set.
    const vcg::Color4b blue(20, 60, 200, 255);
    doc.beginUndoStep(QStringLiteral("Change mesh color"));
    doc.mesh(index).mesh.C() = blue;
    doc.markMeshGeometryChanged(index, QStringLiteral("change mesh color"));
    doc.endUndoStep(true);
    QCOMPARE(doc.mesh(index).mesh.C(), blue);

    QVERIFY(doc.canUndo());
    doc.undo();
    QVERIFY2(doc.mesh(index).mesh.C() == red,
             qPrintable(QStringLiteral("undo left the per-mesh colour at (%1, %2, %3, %4)")
                            .arg(doc.mesh(index).mesh.C()[0]).arg(doc.mesh(index).mesh.C()[1])
                            .arg(doc.mesh(index).mesh.C()[2]).arg(doc.mesh(index).mesh.C()[3])));

    QVERIFY(doc.canRedo());
    doc.redo();
    QVERIFY2(doc.mesh(index).mesh.C() == blue,
             qPrintable(QStringLiteral("redo left the per-mesh colour at (%1, %2, %3, %4)")
                            .arg(doc.mesh(index).mesh.C()[0]).arg(doc.mesh(index).mesh.C()[1])
                            .arg(doc.mesh(index).mesh.C()[2]).arg(doc.mesh(index).mesh.C()[3])));
}

// The filter, not a hand-made step: Set Mesh Color moves no revision, so the states before and
// after it share one interned copy of the geometry. The colour has to travel beside it, or redo
// brings back the colour the copy was taken with.
void DocumentTests::setMeshColorFilterUndoesAndRedoesWithoutACopy()
{
    Document doc;
    const int index = addTinyMesh(doc, QStringLiteral("Layer"));
    QVERIFY(index >= 0);
    doc.setCurrentMeshIndex(index);
    const QString key = QStringLiteral("meshlab2.filter.colorproc::set_mesh_color");
    const auto setColor = [&](const QColor &c) {
        MeshFilterParameterValues params;
        params.insert(QStringLiteral("color"), c);
        QVERIFY(doc.runFilter(key, params).success);
    };

    setColor(QColor(220, 30, 40));
    const std::uint64_t revision = doc.mesh(index).geometryRevision;
    const int copies = doc.undoMemoryStats().uniqueGeometryCount;
    setColor(QColor(20, 60, 200));
    QCOMPARE(doc.mesh(index).geometryRevision, revision);
    QCOMPARE(doc.undoMemoryStats().uniqueGeometryCount, copies);

    QVERIFY(doc.undo());
    QCOMPARE(doc.mesh(index).mesh.C(), vcg::Color4b(220, 30, 40, 255));
    QVERIFY(doc.redo());
    QCOMPARE(doc.mesh(index).mesh.C(), vcg::Color4b(20, 60, 200, 255));
}

// An undo puts back only what changed: a layer whose revisions match the restored state keeps
// its live mesh, so undoing a change to one layer of many does not copy the others.
void DocumentTests::undoKeepsUnchangedLayers()
{
    Document doc;
    const int a = addTinyMesh(doc, QStringLiteral("A"));
    const int b = addTinyMesh(doc, QStringLiteral("B"));
    QVERIFY(a >= 0 && b >= 0);
    const VCGVertex *aVertices = &doc.mesh(a).mesh.vert[0];

    QMatrix4x4 moved;
    moved.translate(1, 2, 3);
    doc.setMeshTransform(b, moved);
    QVERIFY(doc.undo());
    QCOMPARE(&doc.mesh(a).mesh.vert[0], aVertices);
    QCOMPARE(doc.mesh(b).transform, QMatrix4x4());
    QVERIFY(doc.redo());
    QCOMPARE(doc.mesh(b).transform, moved);

    // A change to B's geometry: undo copies B back, and still leaves A alone.
    doc.beginUndoStep(QStringLiteral("Edit B"));
    doc.mesh(b).mesh.vert[0].P() = vcg::Point3f(5, 5, 5);
    doc.markMeshGeometryChanged(b, QStringLiteral("edit"));
    doc.endUndoStep(true);
    QVERIFY(doc.undo());
    QCOMPARE(doc.mesh(b).mesh.vert[0].P(), vcg::Point3f(0, 0, 0));
    QCOMPARE(&doc.mesh(a).mesh.vert[0], aVertices);
}

// Make Root and Purge Branch drop states; when they drop the current one, the document must
// move to the state the tree then calls current, not keep showing a state that is gone. And
// a selection delta, which stores only the bits it changed, never becomes the root.
void DocumentTests::undoRootAndPurgeKeepTheDocumentOnTheCurrentNode()
{
    Document doc;
    const int m = addTinyMesh(doc, QStringLiteral("M"));
    QVERIFY(m >= 0);
    doc.clearUndoHistory();
    const auto moveTo = [&](float x) {
        QMatrix4x4 t;
        t.translate(x, 0, 0);
        doc.setMeshTransform(m, t);
    };
    const auto xOf = [&]() { return doc.mesh(m).transform(0, 3); };

    moveTo(1);                      // node 1
    moveTo(2);                      // node 2
    QVERIFY(doc.undo());            // back at 1
    moveTo(3);                      // node 3, a sibling of 2
    QCOMPARE(xOf(), 3.0f);

    // Rooting at 2 drops 3, the current state: the document goes to 2.
    QVERIFY(doc.makeUndoRoot(2));
    QCOMPARE(xOf(), 2.0f);
    QCOMPARE(doc.undoTreeInfo().size(), size_t(1));

    // Purging the branch that holds the current state goes back to the purged node.
    moveTo(4);
    moveTo(5);
    QVERIFY(doc.purgeUndoBranch(0));
    QCOMPARE(xOf(), 2.0f);

    // Every node is a whole state, so a selection step can be the root too.
    doc.beginUndoStep(QStringLiteral("Select"));
    doc.mesh(m).mesh.vert[0].SetS();
    doc.markMeshSelectionChanged(m);
    doc.endUndoStep(true);
    QVERIFY(doc.makeUndoRoot(doc.undoCurrentNodeId()));
    QCOMPARE(doc.undoTreeInfo().size(), size_t(1));
    QVERIFY(doc.mesh(m).mesh.vert[0].IsS());
}

// Undo keeps a live raster whose revisions match the state's. If two branches could give
// one raster the same revision for different images, a jump between them would keep the
// wrong image.
void DocumentTests::rasterRevisionsDoNotCollideAcrossBranches()
{
    Document doc;
    QImage image(8, 8, QImage::Format_RGBA8888);
    image.fill(Qt::black);
    QVERIFY(doc.addRasterImage(image, QStringLiteral("R"), QString()) == 0);
    doc.clearUndoHistory();
    const auto paint = [&](const QColor &color) {
        doc.beginUndoStep(QStringLiteral("Paint"));
        doc.raster(0).currentPlane()->image.fill(color);
        doc.markRasterImageChanged(0);
        doc.endUndoStep(true);
    };
    paint(Qt::red);
    const int redNode = 1; // the root is 0
    QVERIFY(doc.undo());
    paint(Qt::green);
    QVERIFY(doc.jumpToUndoNode(redNode, false));
    QCOMPARE(doc.raster(0).currentPlane()->image.pixelColor(0, 0), QColor(Qt::red));
}

// A plane is stored while its image is the one read from or written to its file; editing it
// in memory makes it changed, and undoing the edit makes it stored again.
void DocumentTests::rasterPlaneEditedInMemoryIsChanged()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QImage image(8, 8, QImage::Format_RGBA8888);
    image.fill(Qt::blue);
    const QString path = dir.filePath(QStringLiteral("photo.png"));
    QVERIFY(image.save(path));

    Document doc;
    QCOMPARE(doc.loadRasterImage(path), 0);
    QCOMPARE(doc.rasterPlaneStoredState(0, 0), Document::StoredState::Stored);
    doc.beginUndoStep(QStringLiteral("Paint"));
    doc.raster(0).currentPlane()->image.setPixelColor(0, 0, Qt::white);
    doc.markRasterImageChanged(0);
    doc.endUndoStep(true);
    QCOMPARE(doc.rasterPlaneStoredState(0, 0), Document::StoredState::Changed);
    QVERIFY(doc.undo());
    QCOMPARE(doc.rasterPlaneStoredState(0, 0), Document::StoredState::Stored);
}

void DocumentTests::reloadKeepsTheLayerName()
{
    Document doc;
    QCOMPARE(doc.loadMesh(QStringLiteral(TEST_SOURCE_DIR "/tests/data/simple.off")), 0);
    doc.setMeshName(0, QStringLiteral("My Layer"));
    QCOMPARE(doc.reloadMesh(0), 0);
    QCOMPARE(doc.mesh(0).name, QStringLiteral("My Layer"));
}

// Custom attributes are the other thing that lives on the mesh without being an element
// field: a name and a type-erased buffer. deepCopyMesh rebuilds a mesh element by element,
// so anything it does not name explicitly is left behind -- which is what happened to
// every custom attribute, on undo, on Duplicate Layer, and on the copy addMesh makes.
void DocumentTests::customAttributesSurviveUndoAndDuplication()
{
    using Alloc = vcg::tri::Allocator<VCGMesh>;
    const std::string scalarName = "probe_scalar";
    const std::string pointName = "probe_point";
    // Integers carry identifiers, so they must come back exact -- including past 2^24,
    // where a float would already have rounded them.
    const std::string intName = "probe_id";
    const int intBase = (1 << 24) + 1;

    Document doc;
    const int index = addTinyMesh(doc, QStringLiteral("Layer"));
    QVERIFY(index >= 0);
    const int vertexCount = doc.mesh(index).mesh.VN();
    QVERIFY(vertexCount > 0);

    doc.beginUndoStep(QStringLiteral("Define attributes"));
    {
        VCGMesh &mesh = doc.mesh(index).mesh;
        auto scalar = Alloc::AddPerVertexAttribute<float>(mesh, scalarName);
        auto point = Alloc::AddPerVertexAttribute<vcg::Point3f>(mesh, pointName);
        auto id = Alloc::AddPerVertexAttribute<int>(mesh, intName);
        for (int i = 0; i < vertexCount; ++i) {
            scalar[std::size_t(i)] = float(i) + 0.5f;
            point[std::size_t(i)] = vcg::Point3f(float(i), 2.0f * float(i), 3.0f);
            id[std::size_t(i)] = intBase + 2 * i;
        }
    }
    doc.markMeshGeometryChanged(index, QStringLiteral("define attributes"));
    doc.endUndoStep(true);

    // A second step, so undo returns to the state that carries the attributes.
    doc.beginUndoStep(QStringLiteral("Touch geometry"));
    doc.mesh(index).mesh.vert[0].P() += vcg::Point3f(0.25f, 0.0f, 0.0f);
    doc.markMeshGeometryChanged(index, QStringLiteral("touch geometry"));
    doc.endUndoStep(true);

    const auto checkAttributes = [&](const VCGMesh &mesh, const char *where) {
        const auto scalar = Alloc::FindPerVertexAttribute<float>(mesh, scalarName);
        const auto point = Alloc::FindPerVertexAttribute<vcg::Point3f>(mesh, pointName);
        const auto id = Alloc::FindPerVertexAttribute<int>(mesh, intName);
        QVERIFY2(Alloc::IsValidHandle<int>(mesh, id),
                 qPrintable(QStringLiteral("%1: the int attribute is gone")
                                .arg(QLatin1String(where))));
        QVERIFY2(Alloc::IsValidHandle<float>(mesh, scalar),
                 qPrintable(QStringLiteral("%1: the scalar attribute is gone")
                                .arg(QLatin1String(where))));
        QVERIFY2(Alloc::IsValidHandle<vcg::Point3f>(mesh, point),
                 qPrintable(QStringLiteral("%1: the point attribute is gone")
                                .arg(QLatin1String(where))));
        for (int i = 0; i < mesh.VN(); ++i) {
            QVERIFY2(qFuzzyCompare(scalar[std::size_t(i)], float(i) + 0.5f),
                     qPrintable(QStringLiteral("%1: scalar value %2 did not survive")
                                    .arg(QLatin1String(where)).arg(i)));
            QVERIFY2(point[std::size_t(i)] == vcg::Point3f(float(i), 2.0f * float(i), 3.0f),
                     qPrintable(QStringLiteral("%1: point value %2 did not survive")
                                    .arg(QLatin1String(where)).arg(i)));
            QVERIFY2(id[std::size_t(i)] == intBase + 2 * i,
                     qPrintable(QStringLiteral("%1: int value %2 did not survive")
                                    .arg(QLatin1String(where)).arg(i)));
        }
    };

    QVERIFY(doc.canUndo());
    doc.undo();
    checkAttributes(doc.mesh(index).mesh, "after undo");

    QVERIFY(doc.canRedo());
    doc.redo();
    checkAttributes(doc.mesh(index).mesh, "after redo");

    // The same copy backs Duplicate Layer, so it is the same bug seen from the UI.
    const int copy = doc.duplicateMesh(index, QStringLiteral("Copy"));
    QVERIFY(copy >= 0);
    checkAttributes(doc.mesh(copy).mesh, "in the duplicate");
}

// Derived data must not outlive the geometry it was derived from -- unless it says so.
void DocumentTests::layerDataIsDroppedWhenGeometryChanges()
{
    Document doc;
    const int index = addTinyMesh(doc, QStringLiteral("Layer"));
    const QString survivorKey = QStringLiteral("meshlab2.test.probe/survivor");

    doc.setLayerData(index, kProbeKey,
                     std::make_shared<ProbeLayerData>(QStringLiteral("derived"), false));
    doc.setLayerData(index, survivorKey,
                     std::make_shared<ProbeLayerData>(QStringLiteral("independent"), true));

    doc.markMeshGeometryChanged(index, QStringLiteral("test"));

    QVERIFY2(!doc.layerData(index, kProbeKey), "geometry changed and the derived data stayed");
    QVERIFY2(doc.layerData(index, survivorKey), "data declaring it survives was dropped anyway");
}

void DocumentTests::layerDataIsSharedByADuplicatedLayer()
{
    Document doc;
    const int index = addTinyMesh(doc, QStringLiteral("Layer"));
    doc.setLayerData(index, kProbeKey, std::make_shared<ProbeLayerData>(QStringLiteral("a")));
    const int before = ProbeLayerData::live();

    const int copy = doc.duplicateMesh(index);
    QVERIFY(copy > index);

    const auto original = doc.layerData(index, kProbeKey);
    const auto duplicate = doc.layerData(copy, kProbeKey);
    QVERIFY2(duplicate, "the duplicate lost the layer data");
    // The payload is immutable, so both layers point at one instance rather than two.
    QCOMPARE(duplicate.get(), original.get());
    QCOMPARE(ProbeLayerData::live(), before);
}

// Plugin data can be the largest thing on a layer -- an abstract domain outweighs the
// mesh it came from -- so the memory report has to see it, or the undo budget is blind.
void DocumentTests::layerDataIsCountedInTheMemoryReport()
{
    Document doc;
    const int index = addTinyMesh(doc, QStringLiteral("Layer"));

    const auto before = doc.cpuMeshMemoryStats();
    QCOMPARE(before.size(), std::size_t(1));
    QCOMPARE(before[0].pluginDataBytes, qint64(0));
    const qint64 baseTotal = before[0].totalBytes();

    doc.setLayerData(index, kProbeKey, std::make_shared<ProbeLayerData>(QStringLiteral("a")));
    doc.setLayerData(index, QStringLiteral("meshlab2.test.probe/second"),
                     std::make_shared<ProbeLayerData>(QStringLiteral("b")));

    const auto after = doc.cpuMeshMemoryStats();
    QCOMPARE(after.size(), std::size_t(1));
    // Two probes at 4096 each, and it must reach the total the reports actually show.
    QCOMPARE(after[0].pluginDataBytes, qint64(8192));
    QCOMPARE(after[0].totalBytes(), baseTotal + 8192);
}

// Two plugins picking the same bare key would overwrite each other in silence.
void DocumentTests::layerDataKeyMustBeNamespaced()
{
    Document doc;
    const int index = addTinyMesh(doc, QStringLiteral("Layer"));

    doc.setLayerData(index, QStringLiteral("domain"),
                     std::make_shared<ProbeLayerData>(QStringLiteral("bare")));
    QVERIFY2(!doc.layerData(index, QStringLiteral("domain")),
             "an un-namespaced key was accepted");

    doc.setLayerData(index, kProbeKey, std::make_shared<ProbeLayerData>(QStringLiteral("ok")));
    QVERIFY(doc.layerData(index, kProbeKey));
}

void DocumentTests::helperProcessLoopEndsWhenTheEventPumpReapsTheChild()
{
    Document doc;
    // A zero-interval timer keeps the event queue non-empty, so processEvents() inside
    // HelperProcess::run() really spins -- which is what lets it, rather than
    // waitForFinished(), observe the child's exit. That ordering used to hang MeshLab:
    // waitForFinished() reports false for a process that has already been reaped, so a
    // loop testing its result never ends. The timer stops when it goes out of scope.
    QTimer busy;
    busy.setInterval(0);
    QObject::connect(&busy, &QTimer::timeout, [] {});
    busy.start();

    // A watchdog, so a regression fails this test instead of wedging the whole suite:
    // the old loop spun forever, and only the cancel check could still break it out. A
    // member of the test, not QTimer::singleShot: that timer outlives the test and, four
    // seconds on, cancels whichever Document of a later test sits where `doc` was.
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout, [&doc] { doc.requestOperationCancel(); });
    watchdog.start(4000);

    QString error;
    QElapsedTimer timer;
    timer.start();
    const bool ok = HelperProcess::run(shellRequest(QStringLiteral("sleep 0.2"), QStringLiteral("t")), doc, error);

    QVERIFY2(ok, qPrintable(error));
    QVERIFY2(timer.elapsed() < 3000, qPrintable(QStringLiteral("took %1 ms").arg(timer.elapsed())));
    QVERIFY(!HelperProcess::anyRunning());
}

void DocumentTests::helperProcessEchoesHelperOutputAndItsPid()
{
    Document doc;
    doc.clearLog();

    QString error;
    QVERIFY2(
        HelperProcess::run(
            shellRequest(QStringLiteral("echo first; echo second; exit 0"), QStringLiteral("chatty")),
            doc,
            error),
        qPrintable(error));

    QStringList lines;
    for (const Document::LogEntry &entry : doc.logMessages())
        lines << entry.message;
    const QString text = lines.join(QLatin1Char('\n'));

    // What is running, and what it is saying while it runs.
    QVERIFY2(text.contains(QStringLiteral("started as pid")), qPrintable(text));
    QVERIFY2(lines.contains(QStringLiteral("[chatty] first")), qPrintable(text));
    QVERIFY2(lines.contains(QStringLiteral("[chatty] second")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("exit 0")), qPrintable(text));
}

void DocumentTests::helperProcessCancelKillsTheWholeProcessGroup()
{
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    // The marker is touched by a *grandchild*: signalling only the process we started
    // would leave it running, and the file would appear after the filter had given up.
    const QString marker = QDir(scratch.path()).filePath(QStringLiteral("survivor"));
    const QString script =
        QStringLiteral("( sleep 0.6; touch '%1' ) & wait").arg(marker);

    Document doc;
    QTimer::singleShot(100, [&doc] { doc.requestOperationCancel(); });

    QString error;
    QElapsedTimer timer;
    timer.start();
    const bool ok = HelperProcess::run(shellRequest(script, QStringLiteral("stubborn")), doc, error);

    QVERIFY(!ok);
    QVERIFY2(error.contains(QStringLiteral("interrupted")), qPrintable(error));
    QVERIFY2(timer.elapsed() < 3000, qPrintable(QStringLiteral("took %1 ms").arg(timer.elapsed())));
    QVERIFY(!HelperProcess::anyRunning());

    QTest::qWait(1200);
    QVERIFY2(!QFileInfo::exists(marker), "a descendant of the cancelled helper outlived it");
}

void DocumentTests::progressLogIsTransientAndRemovedOnCompletion()
{
    Document doc;
    QVERIFY(doc.loadMesh(QStringLiteral(TEST_SOURCE_DIR "/tests/sample_mesh/sphere_40kv.ply")) >= 0);

    QString decimationKey;
    for (const auto &info : doc.filterInfos()) {
        if (info.descriptor.id == QStringLiteral("simplify_by_quadric_edge_collapse_vcglib")) {
            decimationKey = info.key;
            break;
        }
    }
    QVERIFY(!decimationKey.isEmpty());

    doc.clearLog();
    QSignalSpy addedSpy(&doc, &Document::logMessageAdded);
    QSignalSpy removedSpy(&doc, &Document::logLastEntryRemoved);

    MeshFilterParameterValues params;
    params.insert(QStringLiteral("TargetFaceNum"), 2000);
    const MeshFilterRunResult result = doc.runFilter(decimationKey, params);
    QVERIFY2(result.success, qPrintable(result.errorMessage));

    // The filter reported progress...
    int progressAdds = 0;
    int progressReplacements = 0;
    for (const QList<QVariant> &call : addedSpy) {
        const QString message = call.at(0).toString();
        if (!message.contains(QStringLiteral("Progress ")) && !message.contains(QStringLiteral("% - ")))
            continue;
        ++progressAdds;
        // (message, source, level, replaceLast)
        if (call.at(3).toBool())
            ++progressReplacements;
    }
    QVERIFY2(progressAdds > 0, "the filter never reported progress, so nothing was tested");
    // ...and every tick after the first overwrote the line instead of appending.
    QCOMPARE(progressReplacements, progressAdds - 1);

    // ...and the line was taken away at the end.
    QVERIFY(removedSpy.count() >= 1);
    for (const auto &entry : doc.logMessages()) {
        const QString message = entry.message;
        QVERIFY2(
            !message.contains(QStringLiteral("Progress "))
                && !message.contains(QStringLiteral("% - ")),
            qPrintable(QStringLiteral("progress line survived: %1").arg(message)));
    }
}

void DocumentTests::loadMeshAddsLayerAndEmitsSignal()
{
    Document doc;
    QSignalSpy addedSpy(&doc, &Document::meshAdded);

    const QString path = QStringLiteral(TEST_SOURCE_DIR "/tests/data/simple.off");
    const int err = doc.loadMesh(path);

    QCOMPARE(err, 0);
    QCOMPARE(doc.meshCount(), 1);
    QCOMPARE(addedSpy.count(), 1);
    QCOMPARE(doc.mesh(0).name, QStringLiteral("simple.off"));

    const auto &log = doc.logMessages();
    QVERIFY(!log.empty());
}

void DocumentTests::loadComputesFaceNormalsAndKeepsImportedVertexNormals()
{
    // A file with vertex normals and no face normals used to leave the face normals as
    // whatever the memory held; filters, closest-point queries and Python read them.
    // The vertex normals here are deliberately not the geometric ones: they must survive.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("tilted_normals.ply"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write("ply\nformat ascii 1.0\n"
               "element vertex 4\nproperty float x\nproperty float y\nproperty float z\n"
               "property float nx\nproperty float ny\nproperty float nz\n"
               "element face 2\nproperty list uchar int vertex_indices\nend_header\n"
               "0 0 0 1 0 0\n2 0 0 1 0 0\n0 2 0 1 0 0\n0 0 2 1 0 0\n"
               "3 0 1 2\n3 0 3 1\n");
    file.close();

    Document doc;
    QCOMPARE(doc.loadMesh(path), 0);
    for (int pass = 0; pass < 2; ++pass) {
        const VCGMesh &mesh = doc.mesh(0).mesh;
        for (const auto &v : mesh.vert)
            QCOMPARE(v.cN(), vcg::Point3f(1, 0, 0));
        QCOMPARE(mesh.face[0].cN(), vcg::Point3f(0, 0, 1));
        QCOMPARE(mesh.face[1].cN(), vcg::Point3f(0, 1, 0));
        if (pass == 0)
            QCOMPARE(doc.reloadMesh(0), 0);
    }
}

void DocumentTests::planarPolygonTessellationHandlesConcavity()
{
    const std::vector<std::vector<vcg::Point3d>> polygons = {
        { { 0, 100, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 1, 0, 0 } },
        { { 0, 0, 0 }, { 3, 0, 0 }, { 3, 3, 0 }, { 2, 3, 0 },
          { 2, 1, 0 }, { 1, 1, 0 }, { 1, 3, 0 }, { 0, 3, 0 } },
        { { 0, 1, 0 }, { 2, 1, 0 }, { 2, 0, 0 }, { 1, 0, 0 }, { 0, 0, 0 } },
        // Clockwise, as a quad (the direct path) and as an octagon (the general one): the
        // triangles keep the winding.
        { { 1, 0, 0 }, { 0, 1, 0 }, { -1, 0, 0 }, { 0, 100, 0 } },
        { { 0, 3, 0 }, { 1, 3, 0 }, { 1, 1, 0 }, { 2, 1, 0 },
          { 2, 3, 0 }, { 3, 3, 0 }, { 3, 0, 0 }, { 0, 0, 0 } }
    };

    for (const auto &polygon : polygons) {
        std::vector<int> triangles;
        QVERIFY(vcg::TessellatePlanarPolygon3(polygon, triangles));
        QCOMPARE(triangles.size(), 3 * (polygon.size() - 2));

        double polygonDoubleArea = 0.0;
        for (size_t i = 0; i < polygon.size(); ++i)
            polygonDoubleArea += polygon[i].X() * polygon[(i + 1) % polygon.size()].Y()
                - polygon[i].Y() * polygon[(i + 1) % polygon.size()].X();

        double triangleDoubleArea = 0.0;
        for (size_t i = 0; i < triangles.size(); i += 3) {
            const vcg::Point3d &a = polygon[triangles[i]];
            const vcg::Point3d &b = polygon[triangles[i + 1]];
            const vcg::Point3d &c = polygon[triangles[i + 2]];
            const double area = ((b - a) ^ (c - a)).Z();
            QVERIFY(area * polygonDoubleArea > 0.0);
            triangleDoubleArea += area;
        }
        QVERIFY(std::abs(triangleDoubleArea - polygonDoubleArea) < 1e-9);
    }

    const std::vector<vcg::Point3d> vertical = {
        { 0, 0, 0 }, { 2, 0, 0 }, { 2, 0, 2 }, { 1, 0, 0.5 }, { 0, 0, 2 }
    };
    std::vector<int> verticalTriangles;
    QVERIFY(vcg::TessellatePlanarPolygon3(vertical, verticalTriangles));
    QCOMPARE(verticalTriangles.size(), size_t(9));

    const std::vector<vcg::Point3d> duplicate = {
        { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }
    };
    std::vector<int> fallbackTriangles;
    bool usedFallback = false;
    QVERIFY(vcg::TessellatePlanarPolygon3(duplicate, fallbackTriangles, &usedFallback));
    QVERIFY(usedFallback);
    QCOMPARE(fallbackTriangles.size(), size_t(6));

    const std::vector<vcg::Point3d> nonPlanarQuad = {
        { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0.1 }, { 0, 1, 0 }
    };
    std::vector<int> projectedTriangles;
    usedFallback = true;
    QVERIFY(vcg::TessellatePlanarPolygon3(nonPlanarQuad, projectedTriangles, &usedFallback));
    QVERIFY(!usedFallback);
    QCOMPARE(projectedTriangles.size(), size_t(6));

    // The Delaunay diagonal: the short one of this flat rhombus, for a quad and for the same
    // shape with a collinear fifth point, which takes the general path.
    for (const std::vector<vcg::Point2d> &rhombus : {
             std::vector<vcg::Point2d>{ { 0, 0 }, { 4, -1 }, { 8, 0 }, { 4, 1 } },
             std::vector<vcg::Point2d>{ { 0, 0 }, { 4, -1 }, { 8, 0 }, { 4, 1 }, { 2, 0.5 } } }) {
        std::vector<int> tris;
        QVERIFY(vcg::TessellatePlanarPolygon2(rhombus, tris));
        bool shortDiagonal = false;
        for (size_t i = 0; i < tris.size(); ++i)
            shortDiagonal = shortDiagonal || (tris[i] == 1 && tris[i - i % 3 + (i % 3 + 1) % 3] == 3)
                || (tris[i] == 3 && tris[i - i % 3 + (i % 3 + 1) % 3] == 1);
        QVERIFY(shortDiagonal);
    }

    // A polygon passing twice through one point, and one with a vertex on another of its
    // edges, are not simple: their triangulation could not use every corner as a vertex of
    // its own, so they are refused and the 3D entry point falls back to a fan. The third
    // crosses itself through the vertex (-1, -3), which lies on two of its other edges: its
    // triangulation happens to have n-2 triangles on all n corners, and it was once accepted
    // with the wrong region on that count alone.
    for (const std::vector<vcg::Point3d> &touching : {
             std::vector<vcg::Point3d>{ { 0, 0, 0 }, { 2, 0, 0 }, { 1, 1, 0 }, { 2, 2, 0 }, { 0, 2, 0 }, { 1, 1, 0 } },
             std::vector<vcg::Point3d>{ { 0, 0, 0 }, { 4, 0, 0 }, { 4, 4, 0 }, { 2, 0, 0 }, { 0, 4, 0 } },
             std::vector<vcg::Point3d>{ { -3, -4, 0 }, { -2, -5, 0 }, { 0, -1, 0 }, { 1, 0, 0 }, { -1, -3, 0 }, { -3, 5, 0 }, { 3, -1, 0 } } }) {
        std::vector<vcg::Point2d> flat;
        for (const vcg::Point3d &q : touching) flat.push_back({ q.X(), q.Y() });
        std::vector<int> tris = { 17 };
        QVERIFY(!vcg::TessellatePlanarPolygon2(flat, tris));
        QCOMPARE(tris, std::vector<int>({ 17 }));
        tris.clear();
        usedFallback = false;
        QVERIFY(vcg::TessellatePlanarPolygon3(touching, tris, &usedFallback));
        QVERIFY(usedFallback);
        QCOMPARE(tris.size(), 3 * (touching.size() - 2));
    }

    const std::vector<vcg::Point3d> selfIntersecting = {
        { 0, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 }, { 1, 0, 0 }
    };
    fallbackTriangles.clear();
    usedFallback = false;
    QVERIFY(vcg::TessellatePlanarPolygon3(
        selfIntersecting, fallbackTriangles, &usedFallback));
    QVERIFY(usedFallback);
    QCOMPARE(fallbackTriangles.size(), size_t(6));

    // Multiple contours use even-odd filling, independent of order and winding:
    // a hole, an island inside that hole, and a disconnected component.
    const std::vector<std::vector<vcg::Point2d>> contours = {
        { { 2, 2 }, { 2, 8 }, { 8, 8 }, { 8, 2 } },
        { { 12, 0 }, { 14, 0 }, { 14, 2 }, { 12, 2 } },
        { { 4, 4 }, { 6, 4 }, { 6, 6 }, { 4, 6 } },
        { { 0, 0 }, { 10, 0 }, { 10, 10 }, { 0, 10 } }
    };
    std::vector<int> contourTriangles;
    QVERIFY(vcg::TessellatePlanarContours2(contours, contourTriangles));
    QCOMPARE(contourTriangles.size(), size_t(36));
    std::vector<vcg::Point2d> flattened;
    for (const auto &contour : contours)
        flattened.insert(flattened.end(), contour.begin(), contour.end());
    double contourTriangleDoubleArea = 0;
    for (size_t i = 0; i < contourTriangles.size(); i += 3) {
        const vcg::Point2d &a = flattened[size_t(contourTriangles[i])];
        const vcg::Point2d &b = flattened[size_t(contourTriangles[i + 1])];
        const vcg::Point2d &c = flattened[size_t(contourTriangles[i + 2])];
        const double area = (b - a) ^ (c - a);
        QVERIFY(area > 0);
        contourTriangleDoubleArea += area;
    }
    QVERIFY(std::abs(contourTriangleDoubleArea - 144.0) < 1e-9); // 2 * 72

    const std::vector<std::vector<vcg::Point2d>> twoHoles = {
        { { 0, 0 }, { 20, 0 }, { 20, 10 }, { 0, 10 } },
        { { 2, 2 }, { 2, 4 }, { 4, 4 }, { 4, 2 } },
        { { 8, 2 }, { 8, 8 }, { 12, 8 }, { 12, 2 } }
    };
    contourTriangles.clear();
    QVERIFY(vcg::TessellatePlanarContours2(twoHoles, contourTriangles));
    QCOMPARE(contourTriangles.size(), size_t(42));

    std::vector<std::vector<vcg::Point3d>> verticalContours;
    for (const auto &contour : contours) {
        verticalContours.emplace_back();
        for (const vcg::Point2d &point : contour)
            verticalContours.back().push_back({ 3, point.X(), point.Y() });
    }
    contourTriangles.clear();
    QVERIFY(vcg::TessellatePlanarContours3(verticalContours, contourTriangles));
    QCOMPARE(contourTriangles.size(), size_t(36));
}

// The contour tessellators return the constrained Delaunay triangulation: every interior
// edge has opposite angles summing to at most pi. On a tilted plane the angles are the
// plane's, not those of the axis projection used to triangulate. An ellipse is used rather
// than a circle, whose points are all cocircular, and its 48 points along a long contour
// are where plain ear clipping leaves fans of slivers.
void DocumentTests::planarContoursTessellateToConstrainedDelaunay()
{
    std::vector<std::vector<vcg::Point3d>> contours3(2);
    for (int i = 0; i < 48; ++i) {
        const double a = 2 * M_PI * i / 48;
        contours3[0].push_back({ 10 * std::cos(a), 3 * std::sin(a), 0 });
    }
    contours3[1] = { { 2, -1, 0 }, { 2, 1, 0 }, { 4, 1, 0 }, { 4, -1, 0 } };   // a hole
    // Worst excess of opposite angles over pi on interior edges, measured on `points`.
    const auto worstExcess = [](const std::vector<int> &tris, const std::vector<vcg::Point3d> &points) {
        std::map<std::pair<int, int>, double> opposite;   // directed edge -> angle facing it
        for (size_t t = 0; t < tris.size(); t += 3)
            for (int k = 0; k < 3; ++k) {
                const int a = tris[t + k], b = tris[t + (k + 1) % 3], c = tris[t + (k + 2) % 3];
                opposite[{ a, b }] = vcg::Angle(points[size_t(a)] - points[size_t(c)], points[size_t(b)] - points[size_t(c)]);
            }
        double worst = -M_PI;
        for (const auto &[edge, angle] : opposite) {
            const auto twin = opposite.find({ edge.second, edge.first });
            if (twin != opposite.end()) worst = std::max(worst, angle + twin->second - M_PI);
        }
        return worst;
    };
    std::vector<vcg::Point3d> flat;
    std::vector<std::vector<vcg::Point2d>> contours2;
    for (const auto &contour : contours3) {
        contours2.emplace_back();
        for (const vcg::Point3d &p : contour) { flat.push_back(p); contours2.back().push_back({ p.X(), p.Y() }); }
    }
    std::vector<int> delaunay;
    QVERIFY(vcg::TessellatePlanarContours2(contours2, delaunay));
    QCOMPARE(delaunay.size(), size_t(3 * (48 + 4)));   // n + 2h - 2 triangles: 52 points, one hole
    QVERIFY2(worstExcess(delaunay, flat) < 1e-9, qPrintable(QString::number(worstExcess(delaunay, flat))));

    // Tilted by 44 degrees about the y axis, just short of where the projection would switch
    // axis: projecting along z, the most it can distort, squeezes x by a factor 0.72.
    std::vector<std::vector<vcg::Point3d>> tilted = contours3;
    std::vector<vcg::Point3d> tiltedFlat;
    const double c = std::cos(44 * M_PI / 180), sn = std::sin(44 * M_PI / 180);
    for (auto &contour : tilted)
        for (vcg::Point3d &p : contour) { p = { p.X() * c, p.Y(), p.X() * sn }; tiltedFlat.push_back(p); }
    std::vector<int> tiltedTris;
    QVERIFY(vcg::TessellatePlanarContours3(tilted, tiltedTris));
    QVERIFY2(worstExcess(tiltedTris, tiltedFlat) < 1e-9, qPrintable(QString::number(worstExcess(tiltedTris, tiltedFlat))));
}

// Touching contours are triangulated as the even-odd region they bound: repeated points are
// merged, a vertex on a segment splits it, a segment given twice bounds nothing, and contours
// may share a vertex. Segments crossing away from a vertex are still refused.
void DocumentTests::planarContoursAcceptTouchingInput()
{
    using Contours = std::vector<std::vector<vcg::Point2d>>;
    // Twice the area covered, or -1 if a triangle is not counterclockwise.
    const auto doubleArea = [](const Contours &contours, const std::vector<int> &tris) {
        std::vector<vcg::Point2d> flat;
        for (const auto &c : contours) flat.insert(flat.end(), c.begin(), c.end());
        double area = 0;
        for (size_t i = 0; i < tris.size(); i += 3) {
            const vcg::Point2d &a = flat[size_t(tris[i])], &b = flat[size_t(tris[i + 1])], &c = flat[size_t(tris[i + 2])];
            const double t = (b - a) ^ (c - a);
            if (!(t > 0)) return -1.0;
            area += t;
        }
        return area;
    };
    struct Case { const char *name; Contours contours; double doubleArea; size_t triangles; };
    const std::vector<Case> accepted = {
        // A notch: the second contour's left side lies on the first one's, so it cancels.
        { "notch", { { { 0, 0 }, { 4, 0 }, { 4, 4 }, { 0, 4 } }, { { 0, 1 }, { 2, 1 }, { 2, 2 }, { 0, 2 } } }, 28, 6 },
        { "repeated point", { { { 0, 0 }, { 4, 0 }, { 4, 0 }, { 4, 4 }, { 0, 4 } } }, 32, 2 },
        // Two squares sharing a side: their union, the shared side no boundary.
        { "shared side", { { { 0, 0 }, { 2, 0 }, { 2, 2 }, { 0, 2 } }, { { 2, 0 }, { 4, 0 }, { 4, 2 }, { 2, 2 } } }, 16, 4 },
        { "shared vertex", { { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } }, { { 1, 1 }, { 2, 1 }, { 2, 2 }, { 1, 2 } } }, 4, 4 },
        // A triangular hole whose apex lies on the outer boundary.
        { "hole touching the boundary", { { { 0, 0 }, { 4, 0 }, { 4, 4 }, { 0, 4 } }, { { 2, 0 }, { 3, 1 }, { 1, 1 } } }, 30, 6 },
        // A zero-width spike into a square: its two sides cancel.
        { "spike", { { { 0, 0 }, { 4, 0 }, { 4, 4 }, { 2, 4 }, { 2, 2 }, { 2, 4 }, { 0, 4 } } }, 32, 5 },
    };
    for (const Case &c : accepted) {
        std::vector<int> tris;
        QVERIFY2(vcg::TessellatePlanarContours2(c.contours, tris), c.name);
        QVERIFY2(std::abs(doubleArea(c.contours, tris) - c.doubleArea) < 1e-12, c.name);
        QVERIFY2(tris.size() == 3 * c.triangles, qPrintable(QString("%1: %2 triangles").arg(c.name).arg(tris.size() / 3)));
    }
    // The repeated point is referred to by its first index only.
    std::vector<int> tris;
    QVERIFY(vcg::TessellatePlanarContours2(accepted[1].contours, tris));
    QVERIFY(std::find(tris.begin(), tris.end(), 2) == tris.end());

    const std::vector<Contours> refused = {
        { { { 0, 0 }, { 2, 2 }, { 2, 0 }, { 0, 2 } } },                                     // a bowtie
        { { { 0, 0 }, { 2, 0 }, { 2, 2 }, { 0, 2 } }, { { 1, 1 }, { 3, 1 }, { 3, 3 }, { 1, 3 } } },   // overlapping squares
        { { { 0, -2 }, { 0, -2 }, { 0, -2 }, { 0, -2 } } },   // one point: no region (this once hung)
    };
    for (const Contours &c : refused) {
        tris = { 17 };
        QVERIFY(!vcg::TessellatePlanarContours2(c, tris));
        QCOMPARE(tris, std::vector<int>({ 17 }));
    }

    // Flips at a vertex where the region touches itself, which has two fans of triangles that
    // do not reach each other: two thin quads meeting at vertex 0, each split along its long
    // diagonal from 0. Both diagonals must flip to the short ones, also the one in the fan the
    // flip structure does not start from (once found only by a hash map of the edges).
    const std::vector<vcg::Point2d> p = { { 0, 0 }, { 1, -0.3 }, { 2, 0 }, { 1, 0.3 }, { -1, 0.3 }, { -2, 0 }, { -1, -0.3 } };
    std::vector<int> fans = { 0, 1, 2, 0, 2, 3, 0, 4, 5, 0, 5, 6 };
    vcg::FlipToConstrainedDelaunay(fans, {},
        [&p](int a, int b, int c) { return vcg::planar_polygon_detail::Orient2D(p[size_t(a)], p[size_t(b)], p[size_t(c)]); },
        [&p](int a, int b) { return (p[size_t(a)] - p[size_t(b)]).SquaredNorm(); });
    const auto hasEdge = [&fans](int a, int b) {
        for (size_t i = 0; i < fans.size(); ++i) {
            const int n = fans[i - i % 3 + (i % 3 + 1) % 3];
            if ((fans[i] == a && n == b) || (fans[i] == b && n == a)) return true;
        }
        return false;
    };
    QVERIFY(hasEdge(1, 3));
    QVERIFY(hasEdge(4, 6));
    QVERIFY(!hasEdge(0, 2));
    QVERIFY(!hasEdge(0, 5));
}

// The incircle predicate decides exactly where a floating-point determinant cannot: four
// cocircular points far from the origin (integers, so exactly representable), a fourth point
// one unit in the last place inside or outside, and the same with the points permuted, whose
// answers must agree with each other.
void DocumentTests::inCircleIsExactNearCocircularPoints()
{
    using vcg::planar_polygon_detail::InCircle2D;
    const auto sign = [](long double v) { return (v > 0) - (v < 0); };
    for (const double offset : { 0.0, 1e6, 1e12, 4503599627370496.0 / 4 }) {   // up to 2^50
        const vcg::Point2d o(offset, -offset);
        // On the circle of radius 5 about o: (5,0) (0,5) (-5,0) (3,4) (4,-3), all exact.
        const vcg::Point2d a = o + vcg::Point2d(5, 0), b = o + vcg::Point2d(0, 5), c = o + vcg::Point2d(-5, 0);
        const vcg::Point2d on1 = o + vcg::Point2d(3, 4), on2 = o + vcg::Point2d(4, -3);
        QCOMPARE(sign(InCircle2D(a, b, c, on1)), 0);
        QCOMPARE(sign(InCircle2D(a, b, c, on2)), 0);
        QCOMPARE(sign(InCircle2D(b, c, on2, a)), 0);
        // (0,-5) nudged by one ulp of its y coordinate, inward and outward.
        const double y = o.Y() - 5;
        const vcg::Point2d inside(o.X(), std::nextafter(y, o.Y())), outside(o.X(), std::nextafter(y, -1e300));
        QCOMPARE(sign(InCircle2D(a, b, c, inside)), 1);
        QCOMPARE(sign(InCircle2D(a, b, c, outside)), -1);
        QCOMPARE(sign(InCircle2D(b, c, a, inside)), 1);     // a rotation keeps the sign
        QCOMPARE(sign(InCircle2D(b, a, c, inside)), -1);    // clockwise reverses it
        QCOMPARE(sign(InCircle2D(a, b, inside, c)), -1);    // c is outside the circle through a, b, inside
    }
}

// Delaunay refinement of a cap-like region: a fine, slightly noisy outline with two holes
// and nothing inside. Allowed to split the boundary, it reaches the minimum angle
// everywhere (the outline has no sharp corner); kept to its boundary, it leaves it exactly
// as it was and still improves. Every added point is where its description says, which is
// what callers interpolate attributes from.
void DocumentTests::planarRefinementReachesTheMinimumAngle()
{
    std::mt19937 rng(3);
    std::uniform_real_distribution<double> noise(-0.05, 0.05);
    std::vector<std::vector<vcg::Point2d>> contours(3);
    for (int i = 0; i < 300; ++i) {
        const double a = 2 * M_PI * i / 300;
        contours[0].push_back({ 20 * std::cos(a) + noise(rng), 8 * std::sin(a) + noise(rng) });
    }
    for (int i = 0; i < 40; ++i) {
        const double a = -2 * M_PI * i / 40;
        contours[1].push_back({ -8 + 2 * std::cos(a), 2 * std::sin(a) });
        contours[2].push_back({ 8 + 3 * std::cos(a), 1.5 * std::sin(a) });
    }
    const auto minAngleOf = [](const std::vector<vcg::Point2d> &p, const std::vector<int> &tris, size_t t) {
        double m = 180;
        for (int k = 0; k < 3; ++k) {
            const vcg::Point2d u = p[size_t(tris[t + (k + 1) % 3])] - p[size_t(tris[t + k])];
            const vcg::Point2d v = p[size_t(tris[t + (k + 2) % 3])] - p[size_t(tris[t + k])];
            m = std::min(m, std::acos(std::clamp(u.dot(v) / std::sqrt(u.SquaredNorm() * v.SquaredNorm()), -1.0, 1.0)) * 180 / M_PI);
        }
        return m;
    };
    const auto boundaryEdges = [](const std::vector<int> &tris) {
        std::map<std::pair<int, int>, int> count;
        for (size_t i = 0; i < tris.size(); ++i) {
            const int a = tris[i], b = tris[i - i % 3 + (i + 1) % 3];
            ++count[{ std::min(a, b), std::max(a, b) }];
        }
        std::set<std::pair<int, int>> boundary;
        for (const auto &[e, n] : count) if (n == 1) boundary.insert(e);
        return boundary;
    };
    for (bool split : { true, false }) {
        std::vector<int> tris;
        QVERIFY(vcg::TessellatePlanarContours2(contours, tris));
        std::vector<vcg::Point2d> points;
        for (const auto &c : contours) points.insert(points.end(), c.begin(), c.end());
        const std::vector<vcg::Point2d> input = points;
        const auto boundaryBefore = boundaryEdges(tris);
        double areaBefore = 0, worstBefore = 180;
        int badBefore = 0;
        for (size_t t = 0; t < tris.size(); t += 3) {
            areaBefore += double(vcg::planar_polygon_detail::Orient2D(points[size_t(tris[t])], points[size_t(tris[t + 1])], points[size_t(tris[t + 2])]));
            worstBefore = std::min(worstBefore, minAngleOf(points, tris, t));
            badBefore += minAngleOf(points, tris, t) < 20;
        }
        vcg::PlanarRefinement opt;
        opt.minAngle = 20;
        opt.splitBoundary = split;
        std::vector<vcg::SteinerPoint> added;
        const int n = vcg::RefinePlanarTriangulation2(points, tris, opt, added);
        QCOMPARE(size_t(n), added.size());
        QCOMPARE(points.size(), input.size() + added.size());
        QVERIFY(n > 0);
        double area = 0, worst = 180;
        int bad = 0;
        for (size_t t = 0; t < tris.size(); t += 3) {
            const long double o = vcg::planar_polygon_detail::Orient2D(points[size_t(tris[t])], points[size_t(tris[t + 1])], points[size_t(tris[t + 2])]);
            QVERIFY(o > 0);
            area += double(o);
            worst = std::min(worst, minAngleOf(points, tris, t));
            bad += minAngleOf(points, tris, t) < 20;
        }
        QVERIFY(std::abs(area - areaBefore) < 1e-9 * areaBefore);
        for (size_t k = 0; k < added.size(); ++k) {   // each point where its description puts it
            const vcg::SteinerPoint &h = added[k];
            const vcg::Point2d &p = points[input.size() + k];
            const vcg::Point2d expected = h.c < 0
                ? points[size_t(h.a)] + (points[size_t(h.b)] - points[size_t(h.a)]) * h.t
                : points[size_t(h.a)] * h.w[0] + points[size_t(h.b)] * h.w[1] + points[size_t(h.c)] * h.w[2];
            QVERIFY2((p - expected).Norm() < 1e-9, qPrintable(QStringLiteral("point %1").arg(k)));
            if (h.c < 0) QVERIFY(split && h.a < int(input.size()) && h.b < int(input.size()));
        }
        if (split) {
            QVERIFY2(worst >= 20 - 1e-9, qPrintable(QString::number(worst)));
            double lengthBefore = 0, length = 0;
            for (const auto &e : boundaryBefore) lengthBefore += (input[size_t(e.first)] - input[size_t(e.second)]).Norm();
            for (const auto &e : boundaryEdges(tris)) length += (points[size_t(e.first)] - points[size_t(e.second)]).Norm();
            QVERIFY(std::abs(length - lengthBefore) < 1e-9 * lengthBefore);
        } else {
            QVERIFY(boundaryEdges(tris) == boundaryBefore);
            QVERIFY2(bad < badBefore / 10 && worst > worstBefore, qPrintable(QStringLiteral("%1 -> %2 bad, %3 -> %4 deg").arg(badBefore).arg(bad).arg(worstBefore).arg(worst)));
        }
    }
}

// A thin rectangle, 1:10^5 with a hundred points on each long side, away from the origin. The
// constrained Delaunay flips must reach the true CDT (comparing the smallest angles left
// triangles spanning the whole strip, whose angles differ by less than any tolerance), and
// refinement allowed to split the boundary must then reach the minimum angle with points
// spaced like the width, never halving one edge into duplicate points or degenerate
// triangles, as it did once with off-centers falling outside the strip.
void DocumentTests::planarRefinementHandlesThinRegions()
{
    const double length = 1e5, offset = 1e3;
    std::vector<std::vector<vcg::Point2d>> contours(1);
    for (int i = 0; i <= 100; ++i) contours[0].push_back({ offset + length * i / 100, offset });
    for (int i = 100; i >= 0; --i) contours[0].push_back({ offset + length * i / 100, offset + 1 });
    std::vector<int> tris;
    QVERIFY(vcg::TessellatePlanarContours2(contours, tris));
    std::vector<vcg::Point2d> points = contours[0];
    const auto len2 = [&](int a, int b) { return (points[size_t(a)] - points[size_t(b)]).SquaredNorm(); };
    const auto cosAt = [&](int c, int a, int b) { return (len2(c, a) + len2(c, b) - len2(a, b)) / (2 * std::sqrt(len2(c, a) * len2(c, b))); };
    std::map<std::pair<int, int>, int> apex;   // directed edge -> opposite vertex
    for (size_t t = 0; t < tris.size(); t += 3)
        for (int k = 0; k < 3; ++k) apex[{ tris[t + k], tris[t + (k + 1) % 3] }] = tris[t + (k + 2) % 3];
    for (const auto &[e, c] : apex) {   // locally Delaunay: the angles facing an edge add up to at most pi
        const auto twin = apex.find({ e.second, e.first });
        if (twin != apex.end())
            QVERIFY2(cosAt(c, e.first, e.second) + cosAt(twin->second, e.second, e.first) > -1e-9,
                     qPrintable(QStringLiteral("edge %1-%2").arg(e.first).arg(e.second)));
    }

    vcg::PlanarRefinement opt;
    opt.minAngle = 20;
    opt.splitBoundary = true;
    std::vector<vcg::SteinerPoint> added;
    const int n = vcg::RefinePlanarTriangulation2(points, tris, opt, added);
    QVERIFY2(n > length && n < 2 * length, qPrintable(QString::number(n)));   // about one point per unit of length
    std::set<std::pair<double, double>> distinct;
    for (const vcg::Point2d &p : points) distinct.insert({ p.X(), p.Y() });
    QCOMPARE(distinct.size(), points.size());
    for (size_t t = 0; t < tris.size(); t += 3) {
        const int a = tris[t], b = tris[t + 1], c = tris[t + 2];
        QVERIFY(vcg::planar_polygon_detail::Orient2D(points[size_t(a)], points[size_t(b)], points[size_t(c)]) > 0);
        const double worst = std::max({ cosAt(a, b, c), cosAt(b, c, a), cosAt(c, a, b) });
        QVERIFY2(worst <= std::cos(20 * M_PI / 180) + 1e-9, qPrintable(QString::number(std::acos(worst) * 180 / M_PI)));
    }
}

void DocumentTests::loadConcavePolygonFormatsPreserveFauxEdges()
{
    for (const QString &extension : { QStringLiteral("off"), QStringLiteral("obj"), QStringLiteral("ply") }) {
        Document doc;
        const bool forceVcgObj = extension == QLatin1String("obj");
        const QString oldObjPreference = doc.preferredImportPluginForExtension(QStringLiteral("obj"));
        const auto restorePreference = qScopeGuard([&] {
            if (forceVcgObj)
                doc.setPreferredImportPluginForExtension(QStringLiteral("obj"), oldObjPreference);
        });
        if (forceVcgObj)
            doc.setPreferredImportPluginForExtension(extension, QStringLiteral("io_vcg"));

        const QString path = QStringLiteral(TEST_SOURCE_DIR "/tests/data/concave_polygon.%1").arg(extension);
        QCOMPARE(doc.loadMesh(path), 0);
        const Document::MeshEntry &entry = doc.mesh(0);
        QCOMPARE(entry.mesh.VN(), 8);
        QCOMPARE(entry.mesh.FN(), 3);
        QVERIFY(entry.ioMask & vcg::tri::io::Mask::IOM_BITPOLYGONAL);

        const VCGVertex *vertexBase = entry.mesh.vert.data();
        const QSet<int> polygonVertices = { 2, 4, 5, 6, 7 };
        int fauxEdgeCount = 0;
        double triangulatedArea = 0.0;
        for (const VCGFace &face : entry.mesh.face) {
            for (int corner = 0; corner < 3; ++corner) {
                QVERIFY(polygonVertices.contains(int(face.cV(corner) - vertexBase)));
                fauxEdgeCount += face.IsF(corner) ? 1 : 0;
            }
            triangulatedArea += vcg::DoubleArea(face) * 0.5;
        }

        // A pentagon has two internal diagonals, each marked faux on both incident triangles.
        QCOMPARE(fauxEdgeCount, 4);
        // Ear clipping covers the concave polygon without the overlap produced by a fan.
        QVERIFY(std::abs(triangulatedArea - 2.5) < 1e-6);
        if (extension == QLatin1String("ply"))
            for (const VCGFace &face : entry.mesh.face)
                QVERIFY(face.cC() == vcg::Color4b(10, 20, 30, 40));
    }

    VCGMesh fallbackQuad;
    int mask = 0;
    const QByteArray path = QFile::encodeName(
        QStringLiteral(TEST_SOURCE_DIR "/tests/data/quad_projection_fallback.obj"));
    vcg::tri::io::ImporterOBJ<VCGMesh>::LoadMask(path.constData(), mask);
    const int warning = vcg::tri::io::ImporterOBJ<VCGMesh>::Open(
        fallbackQuad, path.constData(), mask);
    QVERIFY(warning != 0);
    QVERIFY(!vcg::tri::io::ImporterOBJ<VCGMesh>::ErrorCritical(warning));
    QCOMPARE(fallbackQuad.FN(), 2);
    int fauxEdgeCount = 0;
    for (const VCGFace &face : fallbackQuad.face)
        for (int edge = 0; edge < 3; ++edge)
            fauxEdgeCount += face.IsF(edge) ? 1 : 0;
    QCOMPARE(fauxEdgeCount, 2);
}

void DocumentTests::failedLoadSaysWhyNotJustThatItFailed()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // An extension no importer claims. The reason has to name it: opening four files and
    // being told only that two failed leaves the user to work out which two.
    const QString unknown = dir.filePath(QStringLiteral("model.xyzzy"));
    {
        QFile f(unknown);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not a mesh");
    }
    Document doc;
    QString reason;
    QVERIFY(doc.loadMesh(unknown, &reason) != 0);
    QVERIFY2(reason.contains(QStringLiteral("xyzzy")), qPrintable(reason));
    QVERIFY2(reason.contains(QStringLiteral("importer")), qPrintable(reason));

    // A file the importer accepts by extension but cannot parse: the reason must come from
    // the importer rather than being invented here.
    const QString broken = dir.filePath(QStringLiteral("broken.ply"));
    {
        QFile f(broken);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("ply\nformat ascii 1.0\nelement vertex 99\nend_header\n");
    }
    reason.clear();
    QVERIFY(doc.loadMesh(broken, &reason) != 0);
    QVERIFY2(!reason.isEmpty(), "a failed load must say why");

    // And the out-parameter is optional: every other caller passes nothing.
    QVERIFY(doc.loadMesh(unknown) != 0);

    // On success it must not leave a stale reason behind for the caller to misread.
    const QString good = dir.filePath(QStringLiteral("triangle.obj"));
    {
        QFile f(good);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    }
    reason = QStringLiteral("stale");
    QCOMPARE(doc.loadMesh(good, &reason), 0);
    QVERIFY2(reason.isEmpty(), qPrintable(reason));
}

// A PLY list's count comes from the file, and vcglib reads faces into fixed arrays: a count
// larger than the array once overran the importer's stack (a coordinated disclosure, 2026-12).
// It is refused before anything is written, and the load says why; the largest face the
// importer holds, 255 corners, still loads.
void DocumentTests::plyListLongerThanItsDestinationIsRefused()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto write = [&](const QString &name, const QByteArray &bytes) {
        const QString path = dir.filePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return QString();
        f.write(bytes);
        return path;
    };
    // An ASCII polygon of `corners` vertices on a circle, as one face
    const auto polygon = [](int corners) {
        QByteArray b = "ply\nformat ascii 1.0\nelement vertex " + QByteArray::number(corners)
                     + "\nproperty float x\nproperty float y\nproperty float z\n"
                       "element face 1\nproperty list int int vertex_indices\nend_header\n";
        for (int k = 0; k < corners; ++k) {
            const double a = 2.0 * M_PI * k / corners;
            b += QByteArray::number(std::cos(a)) + ' ' + QByteArray::number(std::sin(a)) + " 0\n";
        }
        b += QByteArray::number(corners);
        for (int k = 0; k < corners; ++k)
            b += ' ' + QByteArray::number(k);
        return b + '\n';
    };
    // A binary triangle whose face list declares `count` indices (an int), followed by them
    const auto binaryFace = [](qint32 count) {
        QByteArray b = "ply\nformat binary_little_endian 1.0\nelement vertex 3\n"
                       "property float x\nproperty float y\nproperty float z\n"
                       "element face 1\nproperty list int int vertex_indices\nend_header\n";
        QDataStream out(&b, QIODevice::Append);
        out.setByteOrder(QDataStream::LittleEndian);
        out.setFloatingPointPrecision(QDataStream::SinglePrecision);
        for (float c : { 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f })
            out << c;
        out << count;
        for (qint32 k = 0; k < std::max<qint32>(count, 0); ++k)
            out << qint32(k % 3);
        return b;
    };
    const QByteArray rangeGrid =
        "ply\nformat ascii 1.0\nobj_info num_cols 1\nobj_info num_rows 1\n"
        "element vertex 1\nproperty float x\nproperty float y\nproperty float z\n"
        "element range_grid 1\nproperty list uchar int vertex_indices\nend_header\n"
        "0 0 0\n6 0 0 0 0 0 0\n";

    const struct { const char *name; QByteArray bytes; } refused[] = {
        { "ascii_256_corners.ply", polygon(256) },
        { "binary_10000_corners.ply", binaryFace(10000) },
        { "binary_negative_count.ply", binaryFace(-1) },
        { "range_grid_6_points.ply", rangeGrid },
    };
    for (const auto &c : refused) {
        const QString path = write(QString::fromLatin1(c.name), c.bytes);
        QVERIFY(!path.isEmpty());
        Document doc;
        QString reason;
        QVERIFY2(doc.loadMesh(path, &reason) != 0, c.name);
        QVERIFY2(reason.contains(QStringLiteral("longer than allowed")),
                 qPrintable(QStringLiteral("%1: %2").arg(QString::fromLatin1(c.name), reason)));
        QCOMPARE(doc.meshCount(), 0);
    }

    Document doc;
    QString reason;
    QCOMPARE(doc.loadMesh(write(QStringLiteral("ascii_255_corners.ply"), polygon(255)), &reason), 0);
    QVERIFY2(reason.isEmpty(), qPrintable(reason));
    QCOMPARE(doc.mesh(0).mesh.FN(), 253);
}

// An OBJ edge ('l') names its vertices by index, from the file: one past the vertices once
// became a pointer outside the mesh in a release build (a coordinated disclosure, 2026-12).
// It is refused as a face's would be; a relative index, counted back from the last vertex
// read, is the OBJ convention and still loads.
void DocumentTests::objEdgeOutsideTheVerticesIsRefused()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto load = [&](const char *name, const QByteArray &text, Document &doc, QString &reason) {
        const QString path = dir.filePath(QString::fromLatin1(name));
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
            return -1;
        f.write(text);
        f.close();
        return doc.loadMesh(path, &reason);
    };
    const QByteArray vertices = "v 0 0 0\nv 1 0 0\nv 0 1 0\n";
    for (const char *edge : { "l 1 4\n", "l 50 2\n", "l -4 1\n" }) {
        Document doc;
        QString reason;
        QVERIFY2(load("bad_edge.obj", vertices + edge, doc, reason) != 0, edge);
        QVERIFY2(reason.contains(QStringLiteral("edge")), qPrintable(QStringLiteral("%1: %2").arg(QString::fromLatin1(edge).trimmed(), reason)));
        QCOMPARE(doc.meshCount(), 0);
    }
    Document doc;
    QString reason;
    QCOMPARE(load("relative_edge.obj", vertices + "l -1 -3\n", doc, reason), 0);
    QVERIFY2(reason.isEmpty(), qPrintable(reason));
    const VCGMesh &m = doc.mesh(0).mesh;
    QCOMPARE(m.EN(), 1);
    QCOMPARE(int(vcg::tri::Index(m, m.edge[0].cV(0))), 2);
    QCOMPARE(int(vcg::tri::Index(m, m.edge[0].cV(1))), 0);
}

void DocumentTests::ptxScansOpenMergedOrAsLayers()
{
    // Two scans, each a grid of samples written column by column and placed by the matrix in
    // its header (transposed: the translation is the last row). The first, 3x3, at z = -2 in
    // front of the scanner; the second, 2x2 and moved 10 along x, has one unsampled point at
    // the origin, which leaves one of its two triangles.
    const auto scan = [](int cols, int rows, const char *translation, int unsampled) {
        QByteArray text = QByteArray::number(cols) + "\n" + QByteArray::number(rows) + "\n"
            + "0 0 0\n1 0 0\n0 1 0\n0 0 1\n1 0 0 0\n0 1 0 0\n0 0 1 0\n" + translation + " 1\n";
        for (int c = 0; c < cols; ++c)
            for (int r = 0; r < rows; ++r)
                text += c * rows + r == unsampled ? QByteArray("0 0 0 0.5\n")
                                                  : QStringLiteral("%1 %2 -2 0.5\n").arg(c).arg(r).toLatin1();
        return text;
    };
    const QByteArray twoScans = scan(3, 3, "0 0 0", -1) + scan(2, 2, "10 0 0", 3);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto write = [&](const char *name, const QByteArray &text) {
        const QString path = dir.filePath(QString::fromLatin1(name));
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(text);
        return path;
    };
    const QString path = write("room.ptx", twoScans);
    const MeshFilterParameterValues triangles { { QStringLiteral("pointsOnly"), false } };

    // Opened, both scans in one layer, the second placed by its matrix; the log points to
    // Import Layers.
    Document points;
    QCOMPARE(points.loadMesh(path), 0);
    QCOMPARE(points.meshCount(), 1);
    // Each sample's fourth value, the return's intensity, is the scalar, named so.
    QCOMPARE(MeshScalars::currentName(points.mesh(0), MeshScalars::Element::Vertex), QStringLiteral("intensity"));
    const VCGMesh &cloud = points.mesh(0).mesh;
    QCOMPARE(cloud.FN(), 0);
    QVERIFY(cloud.VN() > 9);
    vcg::Box3f box;
    for (const auto &v : cloud.vert)
        box.Add(v.cP());
    // The second scan's points, moved by its matrix (some of its few samples have no neighbors
    // to give them a normal, and are left out).
    QVERIFY(box.max.X() >= 10.0f);
    QVERIFY(std::any_of(points.logMessages().begin(), points.logMessages().end(),
        [](const Document::LogEntry &e) { return e.message.contains(QStringLiteral("holds 2 meshes")); }));

    Document mesh;
    QCOMPARE(mesh.loadMesh(path, nullptr, QString(), nullptr, triangles), 0);
    QCOMPARE(mesh.mesh(0).mesh.FN(), 8 + 1);
    QCOMPARE(mesh.mesh(0).mesh.VN(), 9 + 3);

    // Import Layers, a layer per scan.
    Document layers;
    QString error;
    QVERIFY2(layers.importLayers(path, &error, triangles) == 0, qPrintable(error));
    QCOMPARE(layers.meshCount(), 2);
    QCOMPARE(layers.mesh(0).name, QStringLiteral("room scan 1"));
    QCOMPARE(MeshScalars::currentName(layers.mesh(1), MeshScalars::Element::Vertex), QStringLiteral("intensity"));
    QCOMPARE(layers.mesh(0).mesh.FN(), 8);
    QCOMPARE(layers.mesh(1).mesh.FN(), 1);

    // A file ending inside a scan, and a grid whose sample count overflows, are refused.
    for (const QByteArray &bad : { twoScans.left(twoScans.size() - 12),
             QByteArray("65536\n65537\n") + scan(1, 1, "0 0 0", -1).mid(4) }) {
        Document doc;
        QString reason;
        QVERIFY(doc.loadMesh(write("bad.ptx", bad), &reason) != 0);
        QVERIFY2(reason.contains(QStringLiteral("PTX")), qPrintable(reason));
        QCOMPARE(doc.meshCount(), 0);
    }
}

void DocumentTests::fileDialogsRememberWhereYouWere()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QTemporaryDir other;
    QVERIFY(other.isValid());

    // QSettings is process-wide, so give this test its own application name and put it back
    // afterwards rather than trampling whatever the rest of the suite relies on. Its own
    // organization too: on macOS a missing key falls back to the organization's settings,
    // and the case-insensitive file system maps that onto the live app's own plist.
    const QString savedApp = QCoreApplication::applicationName();
    const QString savedOrganization = QCoreApplication::organizationName();
    const QString savedDomain = QCoreApplication::organizationDomain();
    QCoreApplication::setOrganizationName(QStringLiteral("MeshLab2Test"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("test.meshlab.net"));
    QCoreApplication::setApplicationName(QStringLiteral("MeshLabFileDialogDirectoryTest"));
    const auto restore = qScopeGuard([&] {
        QSettings settings;
        settings.clear();
        QCoreApplication::setApplicationName(savedApp);
        QCoreApplication::setOrganizationDomain(savedDomain);
        QCoreApplication::setOrganizationName(savedOrganization);
    });
    { QSettings settings; settings.clear(); }

    // Nothing remembered: the caller gets an empty directory and its bare suggestion, which
    // is exactly the behaviour the call sites had before, so a fresh profile is unchanged.
    QVERIFY(FileDialogDirectory::startingDirectory(QStringLiteral("mesh")).isEmpty());
    QCOMPARE(FileDialogDirectory::startingPath(QStringLiteral("mesh"),
                                               QStringLiteral("model.ply")),
             QStringLiteral("model.ply"));

    // A file is remembered by its directory, and the file need not exist -- a save dialog's
    // target does not yet.
    FileDialogDirectory::remember(QStringLiteral("mesh"),
                                  QDir(dir.path()).filePath(QStringLiteral("not_yet.ply")));
    QCOMPARE(FileDialogDirectory::startingDirectory(QStringLiteral("mesh")), dir.path());
    QCOMPARE(FileDialogDirectory::startingPath(QStringLiteral("mesh"),
                                               QStringLiteral("model.ply")),
             QDir(dir.path()).filePath(QStringLiteral("model.ply")));

    // A purpose never used before falls back to wherever the user last was, rather than to
    // the working directory: related files tend to sit together.
    QCOMPARE(FileDialogDirectory::startingDirectory(QStringLiteral("snapshot")), dir.path());

    // Purposes stay independent once each has been used.
    FileDialogDirectory::remember(QStringLiteral("snapshot"),
                                  QDir(other.path()).filePath(QStringLiteral("shot.png")));
    QCOMPARE(FileDialogDirectory::startingDirectory(QStringLiteral("snapshot")), other.path());
    QCOMPARE(FileDialogDirectory::startingDirectory(QStringLiteral("mesh")), dir.path());

    // A remembered directory that has since gone away must not be handed back: the dialog
    // would open on nothing. Falling through to the shared fallback is the recovery.
    QTemporaryDir *doomed = new QTemporaryDir;
    QVERIFY(doomed->isValid());
    const QString doomedPath = doomed->path();
    FileDialogDirectory::remember(QStringLiteral("export"),
                                  QDir(doomedPath).filePath(QStringLiteral("out.tsv")));
    QCOMPARE(FileDialogDirectory::startingDirectory(QStringLiteral("export")), doomedPath);
    delete doomed;
    QVERIFY(!QFileInfo(doomedPath).isDir());
    // Both the purpose and the shared fallback pointed at it -- it was the last directory
    // used for anything -- so there is nothing left to fall back to and the caller gets an
    // empty string, i.e. the platform default. Only one directory is kept per purpose, and
    // inventing a different one the user never asked for would be worse than that.
    QVERIFY(FileDialogDirectory::startingDirectory(QStringLiteral("export")).isEmpty());

    // A purpose whose own directory is gone still falls back when the shared one survives.
    FileDialogDirectory::remember(QStringLiteral("mesh"),
                                  QDir(dir.path()).filePath(QStringLiteral("again.ply")));
    QCOMPARE(FileDialogDirectory::startingDirectory(QStringLiteral("export")), dir.path());

    // An empty path is ignored rather than wiping what is remembered.
    FileDialogDirectory::remember(QStringLiteral("mesh"), QString());
    QCOMPARE(FileDialogDirectory::startingDirectory(QStringLiteral("mesh")), dir.path());
}

void DocumentTests::factoryDefaultObjImporterIsVcglib()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("triangle.obj"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    }

    Document doc;
    // The factory default is whoever registered first among the plugins that accept the
    // extension, so clear any preference this machine happens to carry before asking.
    const QString saved = doc.preferredImportPluginForExtension(QStringLiteral("obj"));
    const auto restore = qScopeGuard([&] {
        doc.setPreferredImportPluginForExtension(QStringLiteral("obj"), saved);
    });
    doc.setPreferredImportPluginForExtension(QStringLiteral("obj"), QString());

    QCOMPARE(doc.loadMesh(path), 0);

    // Three plugins accept .obj -- vcglib, rapidobj and TrueForm -- and which one runs is
    // decided by the order in plugins/meshpluginregistry.cpp. vcglib has to be the one,
    // because it is the most tolerant of the three and a default meets whatever a user
    // drags onto it. The log line is the only place that choice is visible.
    QString loadLine;
    for (const Document::LogEntry &entry : doc.logMessages()) {
        if (entry.message.contains(QStringLiteral("Loading mesh:")))
            loadLine = entry.message;
    }
    QVERIFY2(!loadLine.isEmpty(), "the load should be logged");
    QVERIFY2(loadLine.contains(QStringLiteral("VCG"), Qt::CaseInsensitive),
             qPrintable(QStringLiteral("factory default importer changed: %1").arg(loadLine)));
}

void DocumentTests::loadObjWithMissingMaterialLibrary()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("missing_material.obj"));

    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write(
        "mtllib absent.mtl\n"
        "usemtl absent\n"
        "v 0 0 0\n"
        "v 1 0 0\n"
        "v 0 1 0\n"
        "f 1 2 3\n");
    file.close();

    Document doc;
    const QString oldPreference = doc.preferredImportPluginForExtension(QStringLiteral("obj"));
    const auto restorePreference = qScopeGuard([&] {
        doc.setPreferredImportPluginForExtension(QStringLiteral("obj"), oldPreference);
    });

    for (const QString &pluginId : {
             QStringLiteral("io_obj_rapidobj"),
             QStringLiteral("io_vcg") }) {
        doc.setPreferredImportPluginForExtension(QStringLiteral("obj"), pluginId);
        QCOMPARE(doc.loadMesh(path), 0);
        QCOMPARE(doc.mesh(doc.meshCount() - 1).mesh.FN(), 1);
    }

    QVERIFY(std::any_of(
        doc.logMessages().cbegin(),
        doc.logMessages().cend(),
        [](const Document::LogEntry &entry) {
            return entry.message.contains(QStringLiteral("Load warning:"))
                && entry.message.contains(QStringLiteral("default white material"));
        }));
}

void DocumentTests::addRasterImageCreatesDocumentLayer()
{
    Document doc;
    QSignalSpy addedSpy(&doc, &Document::rasterAdded);
    QSignalSpy currentSpy(&doc, &Document::currentRasterChanged);

    QImage image(8, 4, QImage::Format_RGBA8888);
    image.fill(Qt::red);
    const int index = doc.addRasterImage(image, QStringLiteral("photo"));

    QCOMPARE(index, 0);
    QCOMPARE(doc.rasterCount(), 1);
    QCOMPARE(doc.currentRasterIndex(), 0);
    QCOMPARE(doc.currentLayerKind(), CurrentLayerKind::Raster);
    QCOMPARE(addedSpy.count(), 1);
    QCOMPARE(currentSpy.count(), 1);

    const auto &entry = doc.raster(0);
    QCOMPARE(entry.name, QStringLiteral("photo"));
    QCOMPARE(entry.visible, true);
    QCOMPARE(entry.planes.size(), size_t(1));
    QVERIFY(entry.currentPlane());
    QVERIFY(entry.currentPlane()->semantic == RasterPlaneSemantic::RGBA);
    QCOMPARE(entry.currentPlane()->size, QSize(8, 4));
    QVERIFY(entry.currentPlane()->hasImage());

    QVERIFY(doc.canUndo());
    QVERIFY(doc.undo());
    QCOMPARE(doc.rasterCount(), 0);
    QVERIFY(doc.redo());
    QCOMPARE(doc.rasterCount(), 1);
    QCOMPARE(doc.raster(0).currentPlane()->size, QSize(8, 4));
}

void DocumentTests::currentLayerKindFollowsMeshAndRasterSelection()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0.0f, 0.0f, 0.0f));
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("mesh")), 0);
    QCOMPARE(doc.currentMeshIndex(), 0);
    QCOMPARE(doc.currentLayerKind(), CurrentLayerKind::Mesh);

    QImage image(2, 2, QImage::Format_RGBA8888);
    image.fill(Qt::white);
    QCOMPARE(doc.addRasterImage(image, QStringLiteral("raster")), 0);
    QCOMPARE(doc.currentRasterIndex(), 0);
    QCOMPARE(doc.currentLayerKind(), CurrentLayerKind::Raster);

    doc.setCurrentMeshIndex(0);
    QCOMPARE(doc.currentLayerKind(), CurrentLayerKind::Mesh);

    doc.setCurrentRasterIndex(0);
    QCOMPARE(doc.currentLayerKind(), CurrentLayerKind::Raster);
}

void DocumentTests::loadRasterImageReadsFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("photo.png"));

    QImage image(5, 3, QImage::Format_RGBA8888);
    image.fill(Qt::green);
    QVERIFY(image.save(path));

    Document doc;
    QSignalSpy addedSpy(&doc, &Document::rasterAdded);
    const int index = doc.loadRasterImage(path);

    QCOMPARE(index, 0);
    QCOMPARE(addedSpy.count(), 1);
    QCOMPARE(doc.rasterCount(), 1);
    QCOMPARE(doc.raster(0).name, QStringLiteral("photo.png"));
    QCOMPARE(doc.raster(0).sourcePath, path);
    QVERIFY(doc.raster(0).currentPlane());
    QCOMPARE(doc.raster(0).currentPlane()->size, QSize(5, 3));
    QCOMPARE(doc.raster(0).currentPlane()->sourcePath, path);
}

void DocumentTests::unreadableImageSaysWhyItCannotBeRead()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QImage image(4, 2, QImage::Format_RGBA8888);
    image.fill(Qt::magenta);

    // A format Qt never ships a plugin for, so the verdict is the same everywhere.
    // The bytes must not be a readable image either: QImageReader tries the suffix's
    // handler first but then falls back to sniffing the content, so a PNG named .psd
    // loads fine and would not reach the branch under test.
    const QString unhandled = dir.filePath(QStringLiteral("texture.psd"));
    QFile unhandledFile(unhandled);
    QVERIFY(unhandledFile.open(QIODevice::WriteOnly));
    unhandledFile.write("8BPS\0\1\0\0 not actually a photoshop file");
    unhandledFile.close();
    QImage read;
    QString error;
    QVERIFY(!TextureAssociationUtils::readImageFile(unhandled, read, error));
    QVERIFY(read.isNull());
    // The whole point of the message: name the format, not just the failure. A .tga
    // texture on a build without qtimageformats used to arrive as "Failed to load
    // texture 'auvBG.tga'." with nothing to act on -- and content sniffing cannot
    // supply the format either, since an uncompressed Targa header is byte-identical
    // to a Windows .cur one and QImageReader::imageFormat() answers "ico".
    QVERIFY2(error.contains(QStringLiteral("psd")), qPrintable(error));
    QVERIFY2(error.contains(QStringLiteral("no decoder in this build")), qPrintable(error));

    const QString missing = dir.filePath(QStringLiteral("absent.png"));
    QVERIFY(!TextureAssociationUtils::readImageFile(missing, read, error));
    QVERIFY2(error.contains(QStringLiteral("does not exist")), qPrintable(error));

    const QString corrupt = dir.filePath(QStringLiteral("broken.png"));
    QFile file(corrupt);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("\x89PNG\r\n\x1a\n" "not actually a png");
    file.close();
    QVERIFY(!TextureAssociationUtils::readImageFile(corrupt, read, error));
    QVERIFY2(!error.contains(QStringLiteral("no decoder in this build")), qPrintable(error));

    const QString good = dir.filePath(QStringLiteral("fine.png"));
    QVERIFY(image.save(good));
    QVERIFY2(TextureAssociationUtils::readImageFile(good, read, error), qPrintable(error));
    QCOMPARE(read.size(), QSize(4, 2));
}

void DocumentTests::legacyTargaLoadsThroughTheStbFallback()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // A Targa written to the original spec: 18-byte header, uncompressed true-colour, no
    // trailing "TRUEVISION-XFILE." footer. QTgaHandler accepts only TrueVision 2.0 files,
    // so it rejects this one outright even where qtimageformats is deployed -- and where
    // it is not, Qt has no Targa handler at all and misidentifies the header as a Windows
    // .cur. Either way the file has to come back through the stb fallback.
    constexpr int kWidth = 4;
    constexpr int kHeight = 2;
    QByteArray tga;
    const auto put16 = [&tga](int value) {
        tga.append(char(value & 0xFF));
        tga.append(char((value >> 8) & 0xFF));
    };
    tga.append(char(0));    // no image id
    tga.append(char(0));    // no colour map
    tga.append(char(2));    // uncompressed true-colour
    put16(0);               // colour map origin
    put16(0);               // colour map length
    tga.append(char(0));    // colour map entry size
    put16(0);               // x origin
    put16(0);               // y origin
    put16(kWidth);
    put16(kHeight);
    tga.append(char(24));   // bits per pixel
    tga.append(char(0));    // descriptor: bottom-left origin, as Targa defaults to
    QCOMPARE(tga.size(), 18);

    // Pixels are BGR, and with a bottom-left origin the first row in the file is the
    // BOTTOM row of the image. Writing blue first and red second means a correctly
    // decoded image is red along its top edge -- the check that catches a missing flip,
    // which would otherwise mirror every texture that comes through here.
    for (int i = 0; i < kWidth; ++i)
        tga.append("\xFF\x00\x00", 3); // blue, bottom row
    for (int i = 0; i < kWidth; ++i)
        tga.append("\x00\x00\xFF", 3); // red, top row

    const QString path = dir.filePath(QStringLiteral("legacy.tga"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(tga), qint64(tga.size()));
    }

    QImage image;
    QString error;
    QVERIFY2(TextureAssociationUtils::readImageFile(path, image, error), qPrintable(error));
    QCOMPARE(image.size(), QSize(kWidth, kHeight));
    QCOMPARE(image.pixelColor(0, 0), QColor(Qt::red));
    QCOMPARE(image.pixelColor(kWidth - 1, kHeight - 1), QColor(Qt::blue));
}

// The document's folder is where new saves start and what paths are shown against. The first
// mesh loaded -- or saved, for a document made in memory -- sets it; later loads leave it; a
// project's folder replaces it; File > New clears it.
void DocumentTests::theDocumentFolderComesFromTheFirstFileThenTheProject()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDir root(dir.path());
    QVERIFY(root.mkpath(QStringLiteral("a/sub")) && root.mkpath(QStringLiteral("b")) && root.mkpath(QStringLiteral("c")));
    const QString a = root.filePath(QStringLiteral("a/first.ply"));
    const QString b = root.filePath(QStringLiteral("b/second.ply"));
    {
        Document writer;
        addTinyMesh(writer, QStringLiteral("tiny"));
        QCOMPARE(writer.saveMesh(0, a), 0);
        QCOMPARE(writer.saveMesh(0, b), 0);
    }

    Document doc;
    QSignalSpy changed(&doc, &Document::directoryChanged);
    QVERIFY(doc.directory().isEmpty());
    addTinyMesh(doc, QStringLiteral("generated"));
    QVERIFY(doc.directory().isEmpty());
    QCOMPARE(doc.loadMesh(a), 0);
    QCOMPARE(doc.directory(), QFileInfo(a).absolutePath());
    QCOMPARE(doc.loadMesh(b), 0);
    QCOMPARE(doc.directory(), QFileInfo(a).absolutePath());
    QCOMPARE(changed.count(), 1);

    QCOMPARE(doc.displayPath(root.filePath(QStringLiteral("a/sub/x.png"))), QDir::toNativeSeparators(QStringLiteral("sub/x.png")));
    QCOMPARE(doc.displayPath(b), QDir::toNativeSeparators(QStringLiteral("../b/second.ply")));
    const QString farPath = QDir::rootPath() + QStringLiteral("far/away.ply");
    QCOMPARE(doc.displayPath(farPath), QDir::toNativeSeparators(farPath));

    QString error;
    QVERIFY2(doc.saveMeshLabProject(root.filePath(QStringLiteral("c/p.mlp")), { false, true, true }, &error),
             qPrintable(error));
    QCOMPARE(doc.directory(), root.filePath(QStringLiteral("c")));
    doc.setDirectory(root.filePath(QStringLiteral("b")));
    QCOMPARE(doc.directory(), root.filePath(QStringLiteral("b")));
    doc.clearAllLayers();
    QVERIFY(doc.directory().isEmpty());

    Document generated;
    addTinyMesh(generated, QStringLiteral("generated"));
    QCOMPARE(generated.saveMesh(0, root.filePath(QStringLiteral("c/g.ply"))), 0);
    QCOMPARE(generated.directory(), root.filePath(QStringLiteral("c")));
}

// A project writes what no file holds, once, and never two layers into one file. Two new
// layers both called "scan", each with a texture of the same name, used to overwrite each
// other in meshes/ and lose their textures; a changed layer was meant to be re-saved and was
// not; and copying an outside layer into the project copied it without its textures and
// left the project naming the original.
void DocumentTests::saveMeshLabProjectWritesWhatChangedUnderUniqueNames()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto texturedLayer = [](Document &doc, const QColor &color) {
        const int i = addTinyMesh(doc, QStringLiteral("scan"));
        doc.mesh(i).mesh.face.EnableWedgeTexCoord();
        for (int corner = 0; corner < 3; ++corner)
            doc.mesh(i).mesh.face[0].WT(corner).N() = 0;
        QImage image(4, 4, QImage::Format_RGB32);
        image.fill(color);
        TextureAssociationUtils::resetTextureAssociations(
            doc.mesh(i), { TextureAssociationUtils::makeTextureAssetFromImage(image, QStringLiteral("scan_color.png")) });
        doc.mesh(i).ioMask |= vcg::tri::io::Mask::IOM_WEDGTEXCOORD;
        return i;
    };
    const auto firstPixel = [](const Document &doc, int i) {
        QImage image;
        QString error;
        return TextureAssociationUtils::loadAssociatedTextureImage(doc.mesh(i), 0, image, error)
            ? image.pixelColor(0, 0) : QColor();
    };

    Document doc;
    texturedLayer(doc, Qt::red);
    texturedLayer(doc, Qt::blue);
    doc.mesh(1).name = QStringLiteral("scan");   // addMesh made it "scan 2"
    const QString projectPath = dir.filePath(QStringLiteral("project/p.mlp"));
    QString error;
    QVERIFY2(doc.saveMeshLabProject(projectPath, {}, &error), qPrintable(error));
    const QDir meshes(dir.filePath(QStringLiteral("project/meshes")));
    QCOMPARE(meshes.entryList({ QStringLiteral("*.ply") }, QDir::Files),
             QStringList({ QStringLiteral("scan.ply"), QStringLiteral("scan_1.ply") }));
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Stored);
    QCOMPARE(doc.meshStoredState(1), Document::StoredState::Stored);
    {
        Document reopened;
        QCOMPARE(reopened.loadMeshLabProject(projectPath), 0);
        QCOMPARE(reopened.meshCount(), 2);
        QCOMPARE(firstPixel(reopened, 0), QColor(Qt::red));
        QCOMPARE(firstPixel(reopened, 1), QColor(Qt::blue));
    }

    // Saved again with one layer changed: that one is written over its file, nothing new.
    const QStringList filesBefore = meshes.entryList(QDir::Files);
    doc.mesh(0).mesh.face[0].SetS();
    doc.markMeshSelectionChanged(0);
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Changed);
    QVERIFY2(doc.saveMeshLabProject(projectPath, {}, &error), qPrintable(error));
    QCOMPARE(meshes.entryList(QDir::Files), filesBefore);
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Stored);
    {
        Document reopened;
        QCOMPARE(reopened.loadMeshLabProject(projectPath), 0);
        QVERIFY(reopened.mesh(0).mesh.face[0].IsS());
    }

    // A layer from outside the project, copied in: with its texture, and the project names the copy.
    const QString outsideDir = dir.filePath(QStringLiteral("outside"));
    QVERIFY(QDir().mkpath(outsideDir));
    {
        Document writer;
        texturedLayer(writer, Qt::green);
        QCOMPARE(writer.saveMesh(0, outsideDir + QStringLiteral("/scan.ply")), 0);
    }
    Document outside;
    QCOMPARE(outside.loadMesh(outsideDir + QStringLiteral("/scan.ply")), 0);
    const QString copiedProject = dir.filePath(QStringLiteral("copied/c.mlp"));
    Document::MeshLabProjectSaveOptions copy;
    QVERIFY(!outside.saveMeshLabProject(copiedProject, copy, &error));
    copy.copyFiles = true;
    QVERIFY2(outside.saveMeshLabProject(copiedProject, copy, &error), qPrintable(error));
    QCOMPARE(QFileInfo(outside.mesh(0).sourcePath).absolutePath(),
             QFileInfo(dir.filePath(QStringLiteral("copied/meshes/scan.ply"))).absolutePath());
    QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("copied/meshes/scan_color.png"))));
    QVERIFY(QDir(outsideDir).removeRecursively());
    Document reopened;
    QCOMPARE(reopened.loadMeshLabProject(copiedProject), 0);
    QCOMPARE(firstPixel(reopened, 0), QColor(Qt::green));
}

// A layer that has no file -- a filter's output, a duplicate -- exists only in memory, so a
// project has to write it out or it is simply gone from the saved project.
void DocumentTests::saveMeshLabProjectKeepsLayersWithoutAFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Document doc;
    addTinyMesh(doc, QStringLiteral("generated layer"));
    QVERIFY(doc.mesh(0).sourcePath.isEmpty());

    QString error;
    const QString projectPath = dir.filePath(QStringLiteral("project.mlp"));
    QVERIFY2(doc.saveMeshLabProject(projectPath, Document::MeshLabProjectSaveOptions{}, &error),
             qPrintable(error));

    QFile file(projectPath);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString xml = QString::fromUtf8(file.readAll());
    QVERIFY2(xml.contains(QStringLiteral("generated layer")), qPrintable(xml));
    QVERIFY(QFileInfo(dir.filePath(QStringLiteral("meshes/generated_layer.ply"))).exists());
}

void DocumentTests::visibilitySetsShowTheirLayersAndSayWhenTheyAreShown()
{
    Document doc;
    addTinyMesh(doc, QStringLiteral("a"));
    addTinyMesh(doc, QStringLiteral("b"));
    addTinyMesh(doc, QStringLiteral("c"));
    QSignalSpy changed(&doc, &Document::visibilitySetsChanged);

    doc.setMeshVisible(2, false);
    const int ab = doc.addVisibilitySet(QStringLiteral("ab"), doc.visibleMeshIds());
    QCOMPARE(changed.count(), 1);
    QVERIFY(doc.visibilitySetIsShown(ab));

    doc.setMeshVisible(0, false);
    doc.setMeshVisible(2, true);
    QVERIFY(!doc.visibilitySetIsShown(ab));
    doc.showVisibilitySet(ab);
    QVERIFY(doc.mesh(0).visible && doc.mesh(1).visible && !doc.mesh(2).visible);
    QVERIFY(doc.visibilitySetIsShown(ab));

    // With addToVisible the layers already visible stay.
    doc.setMeshVisible(0, false);
    doc.setMeshVisible(1, false);
    doc.setMeshVisible(2, true);
    doc.showVisibilitySet(ab, true);
    QVERIFY(doc.mesh(0).visible && doc.mesh(1).visible && doc.mesh(2).visible);

    // A set follows its layers by id, not position, and does not miss one that was removed.
    doc.removeMesh(0);
    doc.setMeshVisible(1, false);
    doc.showVisibilitySet(ab);
    QCOMPARE(doc.meshCount(), 2);
    QVERIFY(doc.mesh(0).visible && !doc.mesh(1).visible);
    QVERIFY(doc.visibilitySetIsShown(ab));

    doc.setMeshVisible(1, true);
    doc.updateVisibilitySet(ab);
    QVERIFY(doc.visibilitySetIsShown(ab));
    doc.renameVisibilitySet(ab, QStringLiteral("all"));
    QCOMPARE(doc.visibilitySets()[0].name, QStringLiteral("all"));
    doc.renameVisibilitySet(ab, QStringLiteral("  "));   // a blank name is refused
    QCOMPARE(doc.visibilitySets()[0].name, QStringLiteral("all"));
    doc.removeVisibilitySet(ab);
    QVERIFY(doc.visibilitySets().empty());

    // File > New takes them away with the layers.
    doc.addVisibilitySet(QStringLiteral("x"), doc.visibleMeshIds());
    doc.clearAllLayers();
    QVERIFY(doc.visibilitySets().empty());
}

// The sets are written as positions in the file, so a layer left out of it -- hidden, with
// "only visible layers" -- must not shift the others, and a set that loses its layers is dropped.
void DocumentTests::visibilitySetsSurviveAProjectRoundTripWhateverIsLeftOut()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Document doc;
    addTinyMesh(doc, QStringLiteral("a"));
    addTinyMesh(doc, QStringLiteral("b"));
    addTinyMesh(doc, QStringLiteral("c"));
    const auto idOf = [&doc](int i) { return doc.mesh(i).meshId; };
    doc.addVisibilitySet(QStringLiteral("ac"), { idOf(0), idOf(2) });
    doc.addVisibilitySet(QStringLiteral("only a"), { idOf(0) });
    doc.addVisibilitySet(QStringLiteral("b"), { idOf(1) });
    doc.setMeshVisible(0, false);

    QString error;
    const QString all = dir.filePath(QStringLiteral("all.mlp"));
    QVERIFY2(doc.saveMeshLabProject(all, Document::MeshLabProjectSaveOptions{}, &error), qPrintable(error));
    Document back;
    QCOMPARE(back.loadMeshLabProject(all), 0);
    QCOMPARE(back.meshCount(), 3);
    QVERIFY(!back.mesh(0).visible && back.mesh(1).visible && back.mesh(2).visible);
    QCOMPARE(back.visibilitySets().size(), size_t(3));
    QCOMPARE(back.visibilitySets()[0].name, QStringLiteral("ac"));
    back.showVisibilitySet(0);
    QVERIFY(back.mesh(0).visible && !back.mesh(1).visible && back.mesh(2).visible);
    back.showVisibilitySet(2);
    QVERIFY(!back.mesh(0).visible && back.mesh(1).visible && !back.mesh(2).visible);

    // Saving only visible layers leaves "ac" with c, which is now the file's second entry.
    // "only a" has nothing left and is omitted.
    Document::MeshLabProjectSaveOptions options;
    options.onlyVisibleMeshes = true;
    const QString part = dir.filePath(QStringLiteral("part.mlp"));
    QVERIFY2(doc.saveMeshLabProject(part, options, &error), qPrintable(error));
    Document partial;
    QCOMPARE(partial.loadMeshLabProject(part), 0);
    QCOMPARE(partial.meshCount(), 2);
    QCOMPARE(partial.visibilitySets().size(), size_t(2));
    QCOMPARE(partial.visibilitySets()[0].name, QStringLiteral("ac"));
    QCOMPARE(partial.visibilitySets()[1].name, QStringLiteral("b"));
    partial.showVisibilitySet(0);
    QCOMPARE(partial.mesh(0).name, QStringLiteral("b"));
    QVERIFY(!partial.mesh(0).visible && partial.mesh(1).visible);   // c
    QCOMPARE(partial.mesh(1).name, QStringLiteral("c"));
}

void DocumentTests::definingRenamingRedefiningAndDeletingASetAreUndoSteps()
{
    Document doc;
    addTinyMesh(doc, QStringLiteral("a"));
    addTinyMesh(doc, QStringLiteral("b"));
    const auto sets = [&doc] { return doc.visibilitySets(); };
    QSignalSpy changed(&doc, &Document::visibilitySetsChanged);

    const int first = doc.addVisibilitySet(QStringLiteral("both"), doc.visibleMeshIds());
    QCOMPARE(sets().size(), size_t(1));
    doc.renameVisibilitySet(first, QStringLiteral("everything"));
    doc.setMeshVisible(1, false);
    doc.updateVisibilitySet(first);
    QCOMPARE(sets()[0].meshIds.size(), size_t(1));
    doc.addVisibilitySet(QStringLiteral("second"), doc.visibleMeshIds());
    doc.removeVisibilitySet(0);
    QCOMPARE(sets().size(), size_t(1));
    QCOMPARE(sets()[0].name, QStringLiteral("second"));

    // Each edit took one step back, and the chips are told.
    changed.clear();
    QVERIFY(doc.undo());                                  // the delete
    QCOMPARE(sets().size(), size_t(2));
    QCOMPARE(sets()[0].name, QStringLiteral("everything"));
    QVERIFY(changed.count() >= 1);
    QVERIFY(doc.undo());                                  // the second set
    QCOMPARE(sets().size(), size_t(1));
    QVERIFY(doc.undo());                                  // the redefinition
    QCOMPARE(sets()[0].meshIds.size(), size_t(2));
    QVERIFY(doc.undo());                                  // the rename
    QCOMPARE(sets()[0].name, QStringLiteral("both"));
    QVERIFY(doc.undo());                                  // the first set
    QVERIFY(sets().empty());

    QVERIFY(doc.redo());
    QCOMPARE(sets().size(), size_t(1));
    QCOMPARE(sets()[0].name, QStringLiteral("both"));
    QVERIFY(doc.redo());
    QCOMPARE(sets()[0].name, QStringLiteral("everything"));

    // Showing a set is not a step: it takes no more history.
    const int nodes = int(doc.undoTreeInfo().size());
    doc.showVisibilitySet(0);
    QCOMPARE(int(doc.undoTreeInfo().size()), nodes);
}

// How a filter's sets are named: a taken name gets " 2", " 3" ..., as a layer's does, so each run
// leaves a set of its own and the earlier ones stay.
void DocumentTests::aFiltersSetGetsAUniqueName()
{
    Document doc;
    addTinyMesh(doc, QStringLiteral("a"));
    const std::vector<std::uint64_t> ids{ doc.mesh(0).meshId };

    QCOMPARE(doc.uniqueVisibilitySetName(QStringLiteral(" aligned ")), QStringLiteral("aligned"));
    doc.addVisibilitySet(doc.uniqueVisibilitySetName(QStringLiteral("aligned")), ids);
    doc.addVisibilitySet(doc.uniqueVisibilitySetName(QStringLiteral("aligned")), ids);
    doc.addVisibilitySet(doc.uniqueVisibilitySetName(QStringLiteral("aligned")), ids);
    QCOMPARE(doc.visibilitySets().size(), size_t(3));
    QCOMPARE(doc.visibilitySets()[0].name, QStringLiteral("aligned"));
    QCOMPARE(doc.visibilitySets()[1].name, QStringLiteral("aligned 2"));
    QCOMPARE(doc.visibilitySets()[2].name, QStringLiteral("aligned 3"));

    // A gap left by a deleted set is taken again, not skipped.
    doc.removeVisibilitySet(1);
    QCOMPARE(doc.uniqueVisibilitySetName(QStringLiteral("aligned")), QStringLiteral("aligned 2"));
}

void DocumentTests::layersCanBeAddedToAndRemovedFromASet()
{
    Document doc;
    addTinyMesh(doc, QStringLiteral("a"));
    addTinyMesh(doc, QStringLiteral("b"));
    addTinyMesh(doc, QStringLiteral("c"));
    const auto id = [&doc](int i) { return doc.mesh(i).meshId; };
    const int set = doc.addVisibilitySet(QStringLiteral("s"), { id(0) });

    doc.addToVisibilitySet(set, { id(1), id(2), id(0) });   // one is in it already
    QCOMPARE(doc.visibilitySets()[0].meshIds, (std::vector<std::uint64_t>{ id(0), id(1), id(2) }));
    doc.removeFromVisibilitySet(set, { id(0), id(2) });
    QCOMPARE(doc.visibilitySets()[0].meshIds, (std::vector<std::uint64_t>{ id(1) }));

    // A call that changes nothing is not an undo step and does not say the set changed.
    const int nodes = int(doc.undoTreeInfo().size());
    QSignalSpy changed(&doc, &Document::visibilitySetsChanged);
    doc.addToVisibilitySet(set, { id(1) });
    doc.removeFromVisibilitySet(set, { id(0) });
    doc.addToVisibilitySet(set + 5, { id(0) });
    QCOMPARE(changed.count(), 0);
    QCOMPARE(int(doc.undoTreeInfo().size()), nodes);

    QVERIFY(doc.undo());   // the removal
    QCOMPARE(doc.visibilitySets()[0].meshIds.size(), size_t(3));
    QVERIFY(doc.undo());   // the addition
    QCOMPARE(doc.visibilitySets()[0].meshIds, (std::vector<std::uint64_t>{ id(0) }));
}

void DocumentTests::aSetCanBeMovedInTheOrder()
{
    Document doc;
    addTinyMesh(doc, QStringLiteral("a"));
    const std::vector<std::uint64_t> ids{ doc.mesh(0).meshId };
    for (const char *name : { "one", "two", "three", "four" })
        doc.addVisibilitySet(QString::fromLatin1(name), ids);
    const auto names = [&doc] {
        QStringList out;
        for (const auto &set : doc.visibilitySets())
            out << set.name;
        return out.join(QLatin1Char(','));
    };

    doc.moveVisibilitySet(0, 2);   // the position after it has left its old one
    QCOMPARE(names(), QStringLiteral("two,three,one,four"));
    doc.moveVisibilitySet(3, 0);
    QCOMPARE(names(), QStringLiteral("four,two,three,one"));

    // Nowhere, or out of range, is no change and no step.
    const int nodes = int(doc.undoTreeInfo().size());
    QSignalSpy changed(&doc, &Document::visibilitySetsChanged);
    doc.moveVisibilitySet(1, 1);
    doc.moveVisibilitySet(-1, 2);
    doc.moveVisibilitySet(0, 9);
    QCOMPARE(changed.count(), 0);
    QCOMPARE(int(doc.undoTreeInfo().size()), nodes);

    QVERIFY(doc.undo());
    QCOMPARE(names(), QStringLiteral("two,three,one,four"));
    QVERIFY(doc.undo());
    QCOMPARE(names(), QStringLiteral("one,two,three,four"));
}

// The unit is what the user said the coordinates are in: not known to begin with, an undo step to
// set, kept in the project, and forgotten with the layers.
void DocumentTests::theUnitIsUnknownUntilSetAndIsPartOfTheUndoStateAndTheProject()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Document doc;
    QCOMPARE(doc.unit(), LengthUnit::Unknown);
    addTinyMesh(doc, QStringLiteral("a"));

    QSignalSpy changed(&doc, &Document::unitChanged);
    doc.setUnit(LengthUnit::Millimeter);
    QCOMPARE(doc.unit(), LengthUnit::Millimeter);
    QCOMPARE(changed.count(), 1);
    // The same unit again is no change and no step.
    const int nodes = int(doc.undoTreeInfo().size());
    doc.setUnit(LengthUnit::Millimeter);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(int(doc.undoTreeInfo().size()), nodes);

    doc.setUnit(LengthUnit::Meter);
    QVERIFY(doc.undo());
    QCOMPARE(doc.unit(), LengthUnit::Millimeter);
    QVERIFY(doc.undo());
    QCOMPARE(doc.unit(), LengthUnit::Unknown);
    QVERIFY(doc.redo());
    QCOMPARE(doc.unit(), LengthUnit::Millimeter);

    // In the project, by its symbol; one with none leaves the unit of the document it joins as it is.
    doc.setUnit(LengthUnit::Kilometer);
    QString error;
    const QString withUnit = dir.filePath(QStringLiteral("unit.mlp"));
    QVERIFY2(doc.saveMeshLabProject(withUnit, Document::MeshLabProjectSaveOptions{}, &error), qPrintable(error));
    Document back;
    QCOMPARE(back.loadMeshLabProject(withUnit), 0);
    QCOMPARE(back.unit(), LengthUnit::Kilometer);

    Document plain;
    addTinyMesh(plain, QStringLiteral("p"));
    const QString withoutUnit = dir.filePath(QStringLiteral("plain.mlp"));
    QVERIFY2(plain.saveMeshLabProject(withoutUnit, Document::MeshLabProjectSaveOptions{}, &error), qPrintable(error));
    QFile file(withoutUnit);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(!QString::fromUtf8(file.readAll()).contains(QStringLiteral("LengthUnit")));
    file.close();
    QCOMPARE(back.loadMeshLabProject(withoutUnit), 0);
    QCOMPARE(back.unit(), LengthUnit::Kilometer);

    // File > New forgets it.
    back.clearAllLayers();
    QCOMPARE(back.unit(), LengthUnit::Unknown);

    // A symbol this version does not know reads as not set.
    QCOMPARE(LengthUnits::fromSymbol(QStringLiteral("furlong")), LengthUnit::Unknown);
    QCOMPARE(LengthUnits::fromSymbol(QStringLiteral("ft")), LengthUnit::Foot);
}

// Some formats say what their coordinates are in -- glTF is in meters by definition, 3MF names its
// unit -- and the document takes it up when it is the first layer and the unit has not been said; a
// unit the user chose is never replaced, and the project's wins over its layers'.
void DocumentTests::aFilesOwnUnitBecomesTheDocumentsOnlyWhenNothingElseHasSaidSo()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX;
    const auto write = [&](const QString &name) {
        Document source;
        addTinyMesh(source, QStringLiteral("t"));
        const QString path = dir.filePath(name);
        [&] { QCOMPARE(source.saveMesh(0, path, options), 0); }();
        return path;
    };
    const QString glb = write(QStringLiteral("t.glb"));
    const QString ply = write(QStringLiteral("t.ply"));
    const auto warned = [](const Document &doc) {
        return std::any_of(doc.logMessages().begin(), doc.logMessages().end(), [](const Document::LogEntry &e) {
            return e.level == Document::LogLevel::Warning && e.message.contains(QStringLiteral("nothing was converted"));
        });
    };

    // An E57 point cloud is in meters by its standard.
    {
        Document source;
        addTinyMesh(source, QStringLiteral("t"));
        const QString e57 = dir.filePath(QStringLiteral("t.e57"));
        QCOMPARE(source.saveMesh(0, e57, options), 0);
        Document cloud;
        QCOMPARE(cloud.loadMesh(e57), 0);
        QCOMPARE(cloud.unit(), LengthUnit::Meter);
    }

    // The first layer, and a format that names no unit: the document stays as it was.
    Document plain;
    QCOMPARE(plain.loadMesh(ply), 0);
    QCOMPARE(plain.unit(), LengthUnit::Unknown);

    // glTF is in meters, and the load with its unit is one undo step.
    Document first;
    QCOMPARE(first.loadMesh(glb), 0);
    QCOMPARE(first.unit(), LengthUnit::Meter);
    QVERIFY(first.undo());
    QCOMPARE(first.meshCount(), 0);
    QCOMPARE(first.unit(), LengthUnit::Unknown);

    // Other layers already there, with no unit said for them: it is not guessed from the file.
    Document crowded;
    addTinyMesh(crowded, QStringLiteral("generated"));
    QCOMPARE(crowded.loadMesh(glb), 0);
    QCOMPARE(crowded.meshCount(), 2);
    QCOMPARE(crowded.unit(), LengthUnit::Unknown);

    // A unit the user chose stays, and the disagreement is reported.
    Document chosen;
    chosen.setUnit(LengthUnit::Millimeter);
    QCOMPARE(chosen.loadMesh(glb), 0);
    QCOMPARE(chosen.unit(), LengthUnit::Millimeter);
    QVERIFY(warned(chosen));
    // The same unit is no news.
    Document agreeing;
    agreeing.setUnit(LengthUnit::Meter);
    QCOMPARE(agreeing.loadMesh(glb), 0);
    QCOMPARE(agreeing.unit(), LengthUnit::Meter);
    QVERIFY(!warned(agreeing));

    // A project's unit is the user's word and its layers' files have to agree with it.
    Document author;
    QCOMPARE(author.loadMesh(glb), 0);
    author.setUnit(LengthUnit::Foot);
    QString error;
    const QString project = dir.filePath(QStringLiteral("p.mlp"));
    QVERIFY2(author.saveMeshLabProject(project, Document::MeshLabProjectSaveOptions{}, &error), qPrintable(error));
    Document reader;
    QCOMPARE(reader.loadMeshLabProject(project), 0);
    QCOMPARE(reader.meshCount(), 1);
    QCOMPARE(reader.unit(), LengthUnit::Foot);
    // One that says nothing lets the file speak.
    Document nothing;
    QCOMPARE(nothing.loadMesh(glb), 0);
    const QString bare = dir.filePath(QStringLiteral("bare.mlp"));
    nothing.setUnit(LengthUnit::Unknown);
    QVERIFY2(nothing.saveMeshLabProject(bare, Document::MeshLabProjectSaveOptions{}, &error), qPrintable(error));
    Document fromFile;
    QCOMPARE(fromFile.loadMeshLabProject(bare), 0);
    QCOMPARE(fromFile.unit(), LengthUnit::Meter);
}

// A 3MF file states its unit, and one that says none is in millimeters by the specification: the
// document's unit is written, read back, and kilometers -- which 3MF cannot name -- are written
// as no unit at all.
void DocumentTests::aThreeMFRecordsTheDocumentsUnit()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX;
    const auto roundTrip = [&](LengthUnit unit) {
        Document source;
        addTinyMesh(source, QStringLiteral("t"));
        source.setUnit(unit);
        const QString path = dir.filePath(QStringLiteral("t%1.3mf").arg(int(unit)));
        const int err = source.saveMesh(0, path, options);
        if (err != 0)
            return LengthUnit::Unknown;
        Document back;
        return back.loadMesh(path) == 0 ? back.unit() : LengthUnit::Unknown;
    };
    for (const LengthUnit unit : { LengthUnit::Micrometer, LengthUnit::Millimeter, LengthUnit::Centimeter,
                                   LengthUnit::Meter, LengthUnit::Inch, LengthUnit::Foot })
        QCOMPARE(roundTrip(unit), unit);
    QCOMPARE(roundTrip(LengthUnit::Unknown), LengthUnit::Millimeter);
    QCOMPARE(roundTrip(LengthUnit::Kilometer), LengthUnit::Millimeter);
}

void DocumentTests::loadMeshLabProjectLoadsMeshesAndTransforms()
{
    MESHLAB2_REQUIRE_DATASET(path, "rangemaps/partial.mlp");

    Document doc;
    QCOMPARE(doc.loadMeshLabProject(path), 0);
    QCOMPARE(doc.meshCount(), 12);
    QCOMPARE(doc.rasterCount(), 0);

    const Document::MeshEntry &first = doc.mesh(0);
    QCOMPARE(first.name, QStringLiteral("lato225.ply"));
    QCOMPARE(QFileInfo(first.sourcePath).fileName(), QStringLiteral("lato225.ply"));
    QVERIFY(std::abs(first.transform(0, 0) - (-0.54984f)) < 1e-4f);
    QVERIFY(std::abs(first.transform(0, 3) - (-657.674f)) < 1e-3f);

    const Document::MeshEntry &last = doc.mesh(11);
    QCOMPARE(last.name, QStringLiteral("faccia000.ply"));
    QVERIFY(std::abs(last.transform(2, 2) - 0.999041f) < 1e-4f);
}

void DocumentTests::loadMeshLabProjectLoadsRastersAndCamera()
{
    MESHLAB2_REQUIRE_DATASET(path, "COLOR_gargoyle/gargoyle_final.mlp");

    Document doc;
    QCOMPARE(doc.loadMeshLabProject(path), 0);
    QCOMPARE(doc.meshCount(), 1);
    QCOMPARE(doc.rasterCount(), 11);

    const Document::MeshEntry &mesh = doc.mesh(0);
    QCOMPARE(mesh.name, QStringLiteral("gargo3M.ply"));

    const Document::RasterEntry &raster = doc.raster(0);
    QCOMPARE(raster.name, QStringLiteral("DSC_0033.JPG"));
    QVERIFY(raster.shot.isValid());
    QCOMPARE(raster.shot.viewportPx(), QSize(3000, 2008));
    QVERIFY(std::abs(raster.shot.focalMm() - 149.109f) < 1e-3f);
    QVERIFY(raster.currentPlane());
    QCOMPARE(raster.currentPlane()->size, QSize(3000, 2008));
    QCOMPARE(QFileInfo(raster.currentPlane()->sourcePath).fileName(), QStringLiteral("DSC_0033.JPG"));

    // Loading a project reads each plane's *size* with QImageReader and leaves the pixels
    // alone -- eleven 3000x2008 JPEGs are not decoded just to open a document. So the
    // image arrives only when something asks for it, and asserting hasImage() straight
    // after the load could never pass. Ask first, which is what this check was for: that
    // the path the project recorded still resolves to something decodable.
    Document::ensureRasterPlaneImage(doc.raster(0), *doc.raster(0).currentPlane());
    QVERIFY(raster.currentPlane()->hasImage());
}

void DocumentTests::rasterCameraUndoRedoRestoresShot()
{
    Document doc;
    QImage image(16, 8, QImage::Format_RGBA8888);
    image.fill(Qt::blue);
    QCOMPARE(doc.addRasterImage(image, QStringLiteral("camera_raster")), 0);
    QVERIFY(!doc.raster(0).shot.isValid());

    CameraShot shot = CameraShot::defaultPerspectiveForImageSize(image.size());
    shot.setViewPoint(QVector3D(1.0f, 2.0f, 3.0f));
    doc.setRasterShot(0, shot);
    QVERIFY(doc.raster(0).shot.isValid());
    QCOMPARE(doc.raster(0).shot.viewPoint(), QVector3D(1.0f, 2.0f, 3.0f));

    QVERIFY(doc.undo());
    QCOMPARE(doc.rasterCount(), 1);
    QVERIFY(!doc.raster(0).shot.isValid());

    QVERIFY(doc.redo());
    QCOMPARE(doc.rasterCount(), 1);
    QVERIFY(doc.raster(0).shot.isValid());
    QCOMPARE(doc.raster(0).shot.viewPoint(), QVector3D(1.0f, 2.0f, 3.0f));
}

// Two of the 35 FULL_OPENCV cameras of a RealityScan export (3840x2160): camera 11, the strongest
// lens of the set (k3 1.78), and camera 21, whose negative k3 bends the radial curve back down at
// a normalized radius of 0.7046, short of the photo's corners at 0.7079. Over every fourth pixel
// of the photo, Undistort and then Distort must come back to it, except past camera 21's fold,
// where no undistorted point maps to the pixel and Undistort must say so. Measured on all 35:
// 8e-13 px at worst, and 13 pixels past the fold, all of camera 21.
void DocumentTests::lensUndistortsWhatItDistortsUpToItsFold()
{
    struct Calibration { double f, cx, cy; CameraLens lens; bool folds; };
    CameraLens strongest;
    strongest.k1 = 0.2811868000588898;
    strongest.k2 = -1.311854948330229;
    strongest.k3 = 1.78028678715768;
    CameraLens folding;
    folding.k1 = 0.1863034840499892;
    folding.k2 = -0.3068459914617556;
    folding.k3 = -0.4312663463576498;
    const Calibration calibrations[] = {
        { 3320.163829628465, 1923.195728132743, 1057.541026457819, strongest, false },
        { 3127.608622793314, 1925.462632676696, 1067.169646355787, folding, true },
    };
    for (const Calibration &c : calibrations) {
        int unreachable = 0;
        for (int v = 0; v <= 2160; v += 4) {
            for (int u = 0; u <= 3840; u += 4) {
                const vcg::Point2d d((u - c.cx) / c.f, (v - c.cy) / c.f);
                vcg::Point2d n;
                if (!c.lens.Undistort(d, n)) {
                    QVERIFY2(c.folds && d.Norm() > 0.7046, qPrintable(QStringLiteral("(%1, %2)").arg(u).arg(v)));
                    ++unreachable;
                    continue;
                }
                QVERIFY((c.lens.Distort(n) - d).Norm() * c.f < 1e-4);
                QVERIFY(c.lens.IsInvertibleAt(n));
            }
        }
        QCOMPARE(unreachable, c.folds ? 13 : 0);
    }
}

// The lens goes into the project beside the camera, and comes back; a plane written from memory
// is marked as already undistorted, so that it is not undistorted again. Old MeshLab's
// LensDistortion is read: zeros silently, anything else dropped with a warning.
void DocumentTests::projectKeepsTheLensAndPlanesSavedFromMemory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Document doc;
    QImage image(64, 48, QImage::Format_RGBA8888);
    image.fill(Qt::darkCyan);
    QCOMPARE(doc.addRasterImage(image, QStringLiteral("photo")), 0);
    doc.setRasterShot(0, CameraShot::defaultPerspectiveForImageSize(image.size()));
    CameraLens lens;
    lens.k1 = -0.21;
    lens.k2 = 0.043;
    lens.p1 = 1.5e-4;
    lens.p2 = -7.25e-5;
    lens.k3 = 0.0071;
    lens.k4 = 0.1;
    lens.k5 = -0.02;
    lens.k6 = 0.003;
    doc.setRasterLens(0, lens);

    QString error;
    const QString projectPath = dir.filePath(QStringLiteral("lens.mlp"));
    QVERIFY2(doc.saveMeshLabProject(projectPath, {}, &error), qPrintable(error));
    QVERIFY(doc.raster(0).planes[0].sourceUndistorted);

    Document loaded;
    QCOMPARE(loaded.loadMeshLabProject(projectPath), 0);
    QCOMPARE(loaded.rasterCount(), 1);
    QVERIFY(loaded.raster(0).lens == lens);
    QVERIFY(loaded.raster(0).planes[0].sourceUndistorted);
    Document::ensureRasterPlaneImage(loaded.raster(0), loaded.raster(0).planes[0]);
    QCOMPARE(loaded.raster(0).planes[0].image.pixelColor(0, 0), QColor(Qt::darkCyan));

    const auto legacy = [&](const char *lensDistortion) {
        QFile file(dir.filePath(QStringLiteral("legacy.mlp")));
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return -1;
        file.write(QByteArray(R"(<MeshLabProject><RasterGroup><MLRaster label="r">)"
            R"(<VCGCamera TranslationVector="0 0 10 1" RotationMatrix="1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1" )"
            R"(CameraType="0" FocalMm="35" LensDistortion=")") + lensDistortion
            + R"(" PixelSizeMm="0.01 0.01" ViewportPx="64 48" CenterPx="32 24" BinaryData="0"/>)"
            R"(<Plane fileName="missing.png" semantic="RGBA"/></MLRaster></RasterGroup></MeshLabProject>)");
        file.close();
        Document legacyDoc;
        const int result = legacyDoc.loadMeshLabProject(file.fileName());
        return result == 0 && legacyDoc.rasterCount() == 1 && legacyDoc.raster(0).lens.IsIdentity() ? 0 : -1;
    };
    QCOMPARE(legacy("0 0"), 0);
    QTest::ignoreMessage(QtWarningMsg, "Lens distortion 0.1 0 is not supported; reading the camera without it.");
    QCOMPARE(legacy("0.1 0"), 0);
}

// End to end on the gargoyle fixture: its four photos are distorted by a known lens, given that
// lens in a project, and loaded. The planes decoded must be the original photos again, but for
// the two bilinear resamplings in between and the transparent border the lens leaves.
void DocumentTests::undistortedPlanesMatchThePhotosBeforeTheLens()
{
    const QString fixture = QStringLiteral(TEST_SOURCE_DIR "/tests/sample_mesh/gargoyle_small/");
    Document original;
    QCOMPARE(original.loadMeshLabProject(fixture + QStringLiteral("gargoyle.mlp")), 0);
    QCOMPARE(original.rasterCount(), 4);

    CameraLens lens;
    lens.k1 = 0.12;
    lens.k2 = -0.03;
    lens.p1 = 0.0008;
    lens.p2 = -0.0005;

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile source(fixture + QStringLiteral("gargoyle.mlp"));
    QVERIFY(source.open(QIODevice::ReadOnly));
    QString project = QString::fromUtf8(source.readAll());
    project.replace(QStringLiteral("filename=\"gargoyle.ply\""),
                    QStringLiteral("filename=\"%1gargoyle.ply\"").arg(fixture));
    project.replace(QStringLiteral(" BinaryData=\"0\""),
                    QStringLiteral(" LensModel=\"brown\" LensParams=\"%1 %2 %3 %4 0 0 0 0\" BinaryData=\"0\"")
                        .arg(lens.k1).arg(lens.k2).arg(lens.p1).arg(lens.p2));

    for (int ri = 0; ri < 4; ++ri) {
        Document::RasterEntry &raster = original.raster(ri);
        Document::ensureRasterPlaneImage(raster, *raster.currentPlane());
        const QImage photo = raster.currentPlane()->image.convertToFormat(QImage::Format_RGBA8888);
        // The photo as this lens would have shot it: each of its pixels holds what the pinhole
        // camera sees at the undistorted point, in the camera's pixels with y down
        const CameraShot &shot = raster.shot;
        const double fx = shot.focalMm() / shot.pixelSizeMm().x();
        const double fy = shot.focalMm() / shot.pixelSizeMm().y();
        const double cx = shot.centerPx().x();
        const double cy = shot.viewportPx().height() - shot.centerPx().y();
        QImage distorted(photo.size(), QImage::Format_RGBA8888);
        for (int y = 0; y < photo.height(); ++y) {
            for (int x = 0; x < photo.width(); ++x) {
                vcg::Point2d n;
                QVERIFY(lens.Undistort(vcg::Point2d((x + 0.5 - cx) / fx, (y + 0.5 - cy) / fy), n));
                const double sx = std::clamp(n[0] * fx + cx - 0.5, 0.0, photo.width() - 1.0);
                const double sy = std::clamp(n[1] * fy + cy - 0.5, 0.0, photo.height() - 1.0);
                const int x0 = std::min(int(sx), photo.width() - 2);
                const int y0 = std::min(int(sy), photo.height() - 2);
                const double ax = sx - x0, ay = sy - y0;
                QColor c;
                const QColor c00 = photo.pixelColor(x0, y0), c10 = photo.pixelColor(x0 + 1, y0);
                const QColor c01 = photo.pixelColor(x0, y0 + 1), c11 = photo.pixelColor(x0 + 1, y0 + 1);
                const auto mix = [&](int (QColor::*channel)() const) {
                    return int(std::lround(((c00.*channel)() * (1 - ax) + (c10.*channel)() * ax) * (1 - ay)
                                           + ((c01.*channel)() * (1 - ax) + (c11.*channel)() * ax) * ay));
                };
                distorted.setPixelColor(x, y, QColor(mix(&QColor::red), mix(&QColor::green), mix(&QColor::blue)));
            }
        }
        const QString name = QFileInfo(raster.currentPlane()->sourcePath).fileName();
        const QString png = QFileInfo(name).completeBaseName() + QStringLiteral(".png");
        QVERIFY(distorted.save(dir.filePath(png)));
        project.replace(QStringLiteral("fileName=\"%1\"").arg(name), QStringLiteral("fileName=\"%1\"").arg(png));
    }
    QFile target(dir.filePath(QStringLiteral("distorted.mlp")));
    QVERIFY(target.open(QIODevice::WriteOnly));
    target.write(project.toUtf8());
    target.close();

    Document doc;
    QCOMPARE(doc.loadMeshLabProject(target.fileName()), 0);
    QCOMPARE(doc.rasterCount(), 4);
    for (int ri = 0; ri < 4; ++ri) {
        Document::RasterEntry &raster = doc.raster(ri);
        QVERIFY(raster.lens == lens);
        Document::ensureRasterPlaneImage(raster, *raster.currentPlane());
        const QImage undistorted = raster.currentPlane()->image;
        const QImage photo = original.raster(ri).currentPlane()->image.convertToFormat(QImage::Format_RGBA8888);
        QCOMPARE(undistorted.size(), photo.size());
        // Away from the border, where the lens pulls in pixels the distorted photo never had
        double squared = 0;
        int count = 0;
        int transparent = 0;
        const int margin = 16;
        for (int y = 0; y < photo.height(); ++y) {
            for (int x = 0; x < photo.width(); ++x) {
                const QColor u = undistorted.pixelColor(x, y);
                transparent += u.alpha() == 0;
                if (x < margin || y < margin || x >= photo.width() - margin || y >= photo.height() - margin)
                    continue;
                QCOMPARE(u.alpha(), 255);
                const QColor p = photo.pixelColor(x, y);
                for (int d : { u.red() - p.red(), u.green() - p.green(), u.blue() - p.blue() })
                    squared += d * d;
                count += 3;
            }
        }
        const double psnr = 10 * std::log10(255.0 * 255.0 / (squared / count));
        qInfo("raster %d: PSNR %.1f dB, %d transparent pixels", ri, psnr, transparent);
        QVERIFY2(psnr > 40, qPrintable(QStringLiteral("raster %1: PSNR %2 dB").arg(ri).arg(psnr)));
        // A pincushion lens (k1 > 0) leaves the corners of the undistorted image uncovered
        QVERIFY(transparent > 0);
    }
}

// Changing the lens changes the image, so it bumps both revisions and drops the decoded photo,
// which comes back through the new lens; undo restores the lens and the image as they were.
void DocumentTests::lensChangeIsOneUndoStepAndRedecodesThePhotos()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QImage image(80, 60, QImage::Format_RGBA8888);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            image.setPixelColor(x, y, QColor(x * 3, y * 4, (x + y) % 256));
    const QString path = dir.filePath(QStringLiteral("photo.png"));
    QVERIFY(image.save(path));

    Document doc;
    QCOMPARE(doc.loadRasterImage(path), 0);
    doc.setRasterShot(0, CameraShot::defaultPerspectiveForImageSize(image.size()));
    const QImage before = doc.raster(0).currentPlane()->image;
    const std::uint64_t imageRevision = doc.raster(0).imageRevision;
    const std::uint64_t cameraRevision = doc.raster(0).cameraRevision;

    CameraLens lens;
    lens.k1 = -0.3;
    doc.setRasterLens(0, lens);
    QVERIFY(doc.raster(0).lens == lens);
    QVERIFY(doc.raster(0).imageRevision > imageRevision);
    QVERIFY(doc.raster(0).cameraRevision > cameraRevision);
    QVERIFY(!doc.raster(0).currentPlane()->hasImage());
    Document::ensureRasterPlaneImage(doc.raster(0), *doc.raster(0).currentPlane());
    const QImage after = doc.raster(0).currentPlane()->image;
    QCOMPARE(after.size(), before.size());
    QVERIFY(after.convertToFormat(QImage::Format_RGBA8888) != before.convertToFormat(QImage::Format_RGBA8888));
    // The centre of the photo is where the lens moves nothing
    QCOMPARE(after.pixelColor(40, 30), before.pixelColor(40, 30));

    QVERIFY(doc.undo());
    QVERIFY(doc.raster(0).lens.IsIdentity());
    QVERIFY(doc.raster(0).currentPlane()->image == before);
    QVERIFY(doc.redo());
    QVERIFY(doc.raster(0).lens == lens);
    Document::ensureRasterPlaneImage(doc.raster(0), *doc.raster(0).currentPlane());
    QVERIFY(doc.raster(0).currentPlane()->image == after);
}

// The gargoyle fixture's four cameras as a COLMAP model, text and binary, in sparse/0 beside it,
// with 201 of the mesh's vertices as points and the pixels where each camera sees them. It was
// written once from gargoyle.mlp by a numpy script, independently of the reader, inverting the
// conversion of the Python converter that preceded it (tools/colmap_to_mlp.py, removed with
// Stage 2 of the lens proposal); so opening it must give the cameras of gargoyle.mlp back.
void DocumentTests::colmapModelOpensAsTheProjectItWasMadeFrom()
{
    const QString fixture = QStringLiteral(TEST_SOURCE_DIR "/tests/sample_mesh/gargoyle_small/");
    Document project;
    QCOMPARE(project.loadMeshLabProject(fixture + QStringLiteral("gargoyle.mlp")), 0);
    const VCGMesh &mesh = project.mesh(0).mesh;

    for (const char *cameras : { "sparse/0/cameras.txt", "sparse/0/cameras.bin" }) {
        const QString path = fixture + QLatin1String(cameras);
        QVERIFY(Document::isProjectFile(path));
        Document doc;
        QCOMPARE(doc.loadMeshLabProject(path), 0);
        QVERIFY(doc.projectFilePath().isEmpty()); // not a project to save over
        QCOMPARE(doc.rasterCount(), 4);
        QCOMPARE(doc.meshCount(), 1);
        QCOMPARE(doc.mesh(0).mesh.VN(), 201);
        QVERIFY(doc.mesh(0).ioMask & vcg::tri::io::Mask::IOM_VERTCOLOR);
        QCOMPARE(doc.mesh(0).mesh.vert[0].C(), vcg::Color4b(200, 180, 120, 255));
        for (int ri = 0; ri < 4; ++ri) {
            const Document::RasterEntry &raster = doc.raster(ri);
            const Document::RasterEntry &expected = project.raster(ri);
            QCOMPARE(raster.name, expected.name);
            QVERIFY(raster.lens.IsIdentity()); // PINHOLE
            QCOMPARE(QFileInfo(raster.currentPlane()->sourcePath).canonicalFilePath(),
                     QFileInfo(expected.currentPlane()->sourcePath).canonicalFilePath());
            QCOMPARE(raster.shot.viewportPx(), expected.shot.viewportPx());
            for (int vi = 0; vi < mesh.VN(); vi += 97) {
                const vcg::Point3f &p = mesh.vert[size_t(vi)].cP();
                const QVector3D q(p[0], p[1], p[2]);
                QVERIFY((raster.shot.project(q) - expected.shot.project(q)).length() < 1e-2f);
            }
        }
        DocumentInternal::ColmapModel model;
        QString error;
        QVERIFY2(DocumentInternal::parseColmapModel(path, model, error), qPrintable(error));
        QCOMPARE(int(model.observations.size()), 4 * 201);
        const std::vector<double> errors = DocumentInternal::colmapReprojectionErrors(model);
        QVERIFY(*std::max_element(errors.begin(), errors.end()) < 1e-2);
    }
}

// Each COLMAP model this reader takes, onto the pinhole intrinsics and the lens; the fisheye
// ones, which the lens cannot represent, are refused rather than read as something else.
void DocumentTests::colmapCameraModelsMapOntoTheLens()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto write = [&](const QString &name, const QByteArray &text) {
        QFile file(dir.filePath(name));
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
    };
    QVERIFY(write(QStringLiteral("cameras.txt"),
        "1 SIMPLE_PINHOLE 100 80 90 50 40\n"
        "2 PINHOLE 100 80 90 95 50 40\n"
        "3 SIMPLE_RADIAL 100 80 90 50 40 0.1\n"
        "4 RADIAL 100 80 90 50 40 0.1 -0.02\n"
        "5 OPENCV 100 80 90 95 50 40 0.1 -0.02 0.001 -0.002\n"
        "6 FULL_OPENCV 100 80 90 95 50 40 0.1 -0.02 0.001 -0.002 0.003 0.2 -0.03 0.004\n"));
    QByteArray images;
    for (int i = 1; i <= 6; ++i)
        images += QByteArray::number(i) + " 1 0 0 0 0 0 5 " + QByteArray::number(i) + " im" + QByteArray::number(i) + ".png\n\n";
    QVERIFY(write(QStringLiteral("images.txt"), images));

    DocumentInternal::ColmapModel model;
    QString error;
    QVERIFY2(DocumentInternal::parseColmapModel(dir.filePath(QStringLiteral("cameras.txt")), model, error),
             qPrintable(error));
    QCOMPARE(int(model.rasters.size()), 6);
    QVERIFY(model.points.empty());
    const auto fxfy = [&](int i) {
        const CameraShot &shot = model.rasters[size_t(i)].shot;
        return QVector2D(shot.focalMm() / shot.pixelSizeMm().x(), shot.focalMm() / shot.pixelSizeMm().y());
    };
    QVERIFY((fxfy(0) - QVector2D(90, 90)).length() < 1e-3f);
    QVERIFY((fxfy(1) - QVector2D(90, 95)).length() < 1e-3f);
    QCOMPARE(model.rasters[1].shot.centerPx(), QVector2D(50, 40)); // 80 - 40: rows from the bottom
    QVERIFY(model.rasters[0].lens.IsIdentity() && model.rasters[1].lens.IsIdentity());
    QCOMPARE(model.rasters[2].lens.k1, 0.1);
    QCOMPARE(model.rasters[3].lens.k2, -0.02);
    const CameraLens &opencv = model.rasters[4].lens;
    QVERIFY(opencv.p1 == 0.001 && opencv.p2 == -0.002 && opencv.k3 == 0);
    const CameraLens &full = model.rasters[5].lens;
    QVERIFY(full.k1 == 0.1 && full.k2 == -0.02 && full.p1 == 0.001 && full.p2 == -0.002
            && full.k3 == 0.003 && full.k4 == 0.2 && full.k5 == -0.03 && full.k6 == 0.004);

    QVERIFY(write(QStringLiteral("cameras.txt"), "1 OPENCV_FISHEYE 100 80 90 95 50 40 0.1 0 0 0\n"));
    QVERIFY(!DocumentInternal::parseColmapModel(dir.filePath(QStringLiteral("cameras.txt")), model, error));
    QCOMPARE(error, QStringLiteral("COLMAP camera model OPENCV_FISHEYE is not supported"));
}

// A RealityScan COLMAP export of 35 photos (3840x2160, FULL_OPENCV lenses up to k3 1.78): its
// points, projected through the cameras and lenses read, land where COLMAP observed them.
void DocumentTests::colmapReprojectsARealScanUnderAPixel()
{
    MESHLAB2_REQUIRE_DATASET(path, "2930Colmap/sparse/0/cameras.txt");
    DocumentInternal::ColmapModel model;
    QString error;
    QVERIFY2(DocumentInternal::parseColmapModel(path, model, error), qPrintable(error));
    QCOMPARE(int(model.rasters.size()), 35);
    std::vector<double> errors = DocumentInternal::colmapReprojectionErrors(model);
    QVERIFY(!errors.empty());
    std::sort(errors.begin(), errors.end());
    qInfo("%zu observations: median %.3f px, 90%% %.3f px, max %.2f px", errors.size(),
          errors[errors.size() / 2], errors[errors.size() * 9 / 10], errors.back());
    QVERIFY(errors[errors.size() / 2] < 1.0);
}

// Reordering the layer list: the position (the index, the # column) changes, the id does not, the
// current layer is still the same layer, listeners hear about it, and it is one undo step.
void DocumentTests::movingALayerChangesItsPositionAndNotItsId()
{
    Document doc;
    for (const char *name : { "a", "b", "c", "d" })
        QVERIFY(addTinyMesh(doc, QString::fromLatin1(name)) >= 0);
    std::vector<std::uint64_t> ids;
    for (int i = 0; i < 4; ++i)
        ids.push_back(doc.mesh(i).meshId);
    const auto names = [&] {
        QStringList list;
        for (int i = 0; i < doc.meshCount(); ++i)
            list << doc.mesh(i).name;
        return list.join(QString());
    };
    doc.setCurrentMeshIndex(1);   // "b"
    doc.mesh(1).transform.translate(5.0f, 0.0f, 0.0f);
    QSignalSpy moved(&doc, &Document::meshMoved);

    // "a" to the end: b, c, d, a. The current layer follows its own layer, "b", now first.
    doc.moveMesh(0, 3);
    QCOMPARE(names(), QStringLiteral("bcda"));
    QCOMPARE(moved.count(), 1);
    QCOMPARE(moved.first().at(0).toInt(), 0);
    QCOMPARE(moved.first().at(1).toInt(), 3);
    QCOMPARE(doc.currentMeshIndex(), 0);
    QCOMPARE(doc.mesh(doc.currentMeshIndex()).name, QStringLiteral("b"));
    // The ids went with their layers, and so did everything else about them.
    QCOMPARE(doc.mesh(3).meshId, ids[0]);
    QCOMPARE(doc.mesh(0).meshId, ids[1]);
    QCOMPARE(doc.indexOfMeshId(ids[2]), 1);
    QCOMPARE(doc.mesh(0).transform(0, 3), 5.0f);

    // Moving to the same place, or out of range, does nothing.
    doc.moveMesh(2, 2);
    doc.moveMesh(-1, 1);
    doc.moveMesh(0, 9);
    QCOMPARE(moved.count(), 1);

    // One step: undo puts the order back, redo moves it again.
    QVERIFY(doc.undo());
    QCOMPARE(names(), QStringLiteral("abcd"));
    QCOMPARE(doc.mesh(0).meshId, ids[0]);
    QVERIFY(doc.redo());
    QCOMPARE(names(), QStringLiteral("bcda"));
}

void DocumentTests::movingARasterChangesItsPositionAndNotItsId()
{
    Document doc;
    QImage image(8, 8, QImage::Format_RGBA8888);
    image.fill(Qt::red);
    for (const char *name : { "r0", "r1", "r2" })
        QVERIFY(doc.addRasterImage(image, QString::fromLatin1(name)) >= 0);
    std::vector<std::uint64_t> ids;
    for (int i = 0; i < 3; ++i)
        ids.push_back(doc.raster(i).rasterId);
    const auto names = [&] {
        QStringList list;
        for (int i = 0; i < doc.rasterCount(); ++i)
            list << doc.raster(i).name;
        return list.join(QLatin1Char(','));
    };
    doc.setCurrentRasterIndex(0);
    QSignalSpy moved(&doc, &Document::rasterMoved);

    doc.moveRaster(0, 2);
    QCOMPARE(names(), QStringLiteral("r1,r2,r0"));
    QCOMPARE(moved.count(), 1);
    QCOMPARE(doc.currentRasterIndex(), 2);   // still "r0"
    QCOMPARE(doc.raster(2).rasterId, ids[0]);
    QCOMPARE(doc.raster(0).rasterId, ids[1]);

    doc.moveRaster(1, 1);
    doc.moveRaster(0, 5);
    QCOMPARE(moved.count(), 1);

    QVERIFY(doc.undo());
    QCOMPARE(names(), QStringLiteral("r0,r1,r2"));
    QVERIFY(doc.redo());
    QCOMPARE(names(), QStringLiteral("r1,r2,r0"));
}

void DocumentTests::undoRedoRestoresMeshList()
{
    Document doc;
    const QString path = QStringLiteral(TEST_SOURCE_DIR "/tests/data/simple.off");

    QCOMPARE(doc.meshCount(), 0);
    QVERIFY(!doc.canUndo());
    QVERIFY(!doc.canRedo());

    QCOMPARE(doc.loadMesh(path), 0);
    QCOMPARE(doc.meshCount(), 1);
    QVERIFY(doc.canUndo());
    QVERIFY(!doc.canRedo());

    QVERIFY(doc.undo());
    QCOMPARE(doc.meshCount(), 0);
    QVERIFY(!doc.canUndo());
    QVERIFY(doc.canRedo());

    QVERIFY(doc.redo());
    QCOMPARE(doc.meshCount(), 1);
    QVERIFY(doc.canUndo());
}

void DocumentTests::undoTreeBranchingPreservesAlternateFuture()
{
    Document doc;
    const QString path = QStringLiteral(TEST_SOURCE_DIR "/tests/data/simple.off");

    // Load two meshes — that creates two undo steps on the main branch.
    QCOMPARE(doc.loadMesh(path), 0);  // node A: 1 mesh
    QCOMPARE(doc.loadMesh(path), 0);  // node B: 2 meshes
    QCOMPARE(doc.meshCount(), 2);

    // Undo once → back to 1 mesh.
    QVERIFY(doc.undo());
    QCOMPARE(doc.meshCount(), 1);
    QVERIFY(doc.canRedo());  // node B is still there

    // Load again from this point → creates a NEW branch child, node C.
    QCOMPARE(doc.loadMesh(path), 0);  // node C: 2 meshes (on alternate branch)
    QCOMPARE(doc.meshCount(), 2);

    // The tree should have at least 4 nodes: root, A, B, C.
    const auto infos = doc.undoTreeInfo();
    QVERIFY(infos.size() >= 4);

    // The original redo branch (node B) must still be in the tree.
    int branchCount = 0;
    for (const auto &info : infos)
        if (!info.label.isEmpty() && !info.isOnCurrentPath)
            ++branchCount;
    QVERIFY(branchCount >= 1);

    // The current node must be C (most recent).
    int currentId = -1;
    for (const auto &info : infos)
        if (info.isCurrent) { currentId = info.nodeId; break; }
    QVERIFY(currentId >= 0);

    // Jump back to node B using jumpToUndoNode.
    int nodeBId = -1;
    for (const auto &info : infos)
        if (!info.isCurrent && !info.isOnCurrentPath && !info.label.isEmpty())
            { nodeBId = info.nodeId; break; }
    QVERIFY(nodeBId >= 0);
    QVERIFY(doc.jumpToUndoNode(nodeBId));
    QCOMPARE(doc.meshCount(), 2);
    QVERIFY(doc.undoCurrentNodeId() == nodeBId);
}

// Node ids are indices into the history, and pruning to the undo limit compacts it, so the
// states that are left are renumbered. Their serials must come through unchanged and still
// name the same states: the Action History keeps each state's thumbnail under its serial.
void DocumentTests::undoSerialsSurviveRenumbering()
{
    Document doc;
    QCOMPARE(doc.loadMesh(QStringLiteral(TEST_SOURCE_DIR "/tests/data/simple.off")), 0);

    // Each rename is a step, and the mesh's name tells its state apart from the others.
    QHash<quint64, QString> nameBySerial;
    QHash<quint64, int> idBySerial;
    for (int k = 0; k < 8; ++k) {
        const QString name = QStringLiteral("state %1").arg(k);
        doc.setMeshName(0, name);
        for (const UndoTreeNodeInfo &info : doc.undoTreeInfo()) {
            if (info.isCurrent) {
                nameBySerial.insert(info.serial, name);
                idBySerial.insert(info.serial, info.nodeId);
            }
        }
    }
    QCOMPARE(nameBySerial.size(), 8);

    doc.setUndoLimit(3);
    bool renumbered = false;
    int checked = 0;
    for (const UndoTreeNodeInfo &info : doc.undoTreeInfo()) {
        if (!nameBySerial.contains(info.serial))
            continue;
        renumbered = renumbered || info.nodeId != idBySerial.value(info.serial);
        QVERIFY(doc.jumpToUndoNode(info.nodeId, false));
        QCOMPARE(doc.mesh(0).name, nameBySerial.value(info.serial));
        ++checked;
    }
    QVERIFY2(renumbered, "pruning was expected to renumber the states it kept");
    QVERIFY(checked >= 3);
}

void DocumentTests::memoryStatsCountCustomAttributes()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 12);
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Attributes")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();

    const auto before = doc.cpuMeshMemoryStats();
    QCOMPARE(before.size(), size_t(1));
    QCOMPARE(before.front().customAttributeBytes, 0);

    vcg::tri::Allocator<VCGMesh>::AddPerVertexAttribute<float>(
        doc.mesh(0).mesh,
        std::string("memory-test"));
    const auto after = doc.cpuMeshMemoryStats();
    const qint64 expected =
        qint64(doc.mesh(0).mesh.vert.capacity()) * qint64(sizeof(float));
    QCOMPARE(after.front().customAttributeBytes, expected);
    QCOMPARE(after.front().totalBytes() - before.front().totalBytes(), expected);
}

// A polyline layer can run the edge-graph algorithms directly: VCGEdge carries the edge
// half of VE adjacency, and the vertex half is an OCF component a triangle mesh never
// pays for. While it is enabled, memory accounting has to see it.
void DocumentTests::polylineLayerWalksItsEdgeGraph()
{
    // r -- j, then j forks into a short straight tip and a long side tip.
    VCGMesh polyline;
    vcg::tri::Allocator<VCGMesh>::AddVertices(polyline, 4);
    polyline.vert[0].P() = vcg::Point3f(0, 0, 0);
    polyline.vert[1].P() = vcg::Point3f(0, 1, 0);
    polyline.vert[2].P() = vcg::Point3f(0, 1.5f, 0);
    polyline.vert[3].P() = vcg::Point3f(3, 2, 0);
    vcg::tri::Allocator<VCGMesh>::AddEdges(polyline, 3);
    const int ends[3][2] = { {0, 1}, {1, 2}, {1, 3} };
    for (int i = 0; i < 3; ++i) {
        polyline.edge[std::size_t(i)].V(0) = &polyline.vert[std::size_t(ends[i][0])];
        polyline.edge[std::size_t(i)].V(1) = &polyline.vert[std::size_t(ends[i][1])];
    }

    Document doc;
    doc.setSuppressUndo(true);
    const int index = doc.addMesh(polyline, QStringLiteral("skeleton"),
                                  vcg::tri::io::Mask::IOM_EDGEINDEX);
    doc.setSuppressUndo(false);
    QVERIFY(index >= 0);
    VCGMesh &m = doc.mesh(index).mesh;
    QVERIFY(!vcg::tri::HasVEAdjacency(m)); // off until someone asks for it
    const qint64 ocfBefore = doc.cpuMeshMemoryStats().front().vertexOcfBytes;

    m.vert.EnableVEAdjacency();
    vcg::tri::UpdateTopology<VCGMesh>::VertexEdge(m);
    QVERIFY(vcg::tri::HasVEAdjacency(m));
    QVERIFY(doc.cpuMeshMemoryStats().front().vertexOcfBytes > ocfBefore);

    using Order = vcg::tri::StreamOrder<VCGMesh>;
    const std::vector<int> angle = Order::Hack(m, &m.vert[0], Order::MinDeviationAngle);
    QCOMPARE(angle[2], 1);
    QCOMPARE(angle[3], 2);
    const std::vector<int> longest = Order::Hack(m, &m.vert[0], Order::LongestPath);
    QCOMPARE(longest[2], 2);
    QCOMPARE(longest[3], 1);
    QCOMPARE(Order::Strahler(m, &m.vert[0])[0], 2);

    m.vert.DisableVEAdjacency();
    QVERIFY(!vcg::tri::HasVEAdjacency(m));
    QCOMPARE(doc.cpuMeshMemoryStats().front().vertexOcfBytes, ocfBefore);
}

void DocumentTests::memoryStatsDeduplicateImagesAndTrackUndoOwnership()
{
    Document doc;
    QImage image(16, 8, QImage::Format_RGBA8888);
    image.fill(Qt::red);

    RasterPlane plane;
    plane.name = QStringLiteral("Shared");
    plane.image = image;
    Document::RasterEntry raster;
    raster.name = QStringLiteral("Raster");
    raster.planes = { plane, plane };
    raster.currentPlaneIndex = 0;
    QCOMPARE(doc.addRaster(raster), 0);

    const Document::CpuImageMemoryStats liveStats = doc.cpuImageMemoryStats();
    QCOMPARE(liveStats.uniqueRasterImages, 1);
    QCOMPARE(liveStats.rasterImageBytes, qint64(image.sizeInBytes()));

    // The checkpoint images share their backing store with the live raster, so
    // clearing history cannot reclaim them and they are excluded from undo bytes.
    QCOMPARE(doc.undoMemoryStats().historyImageBytes, 0);
    QVERIFY(doc.undo());

    // Once the raster is absent from the live document, its redo checkpoint is
    // the document history's only owner and the backing store is counted once.
    const UndoMemoryStats undoStats = doc.undoMemoryStats();
    QCOMPARE(undoStats.uniqueHistoryImageCount, 1);
    QCOMPARE(undoStats.historyImageBytes, qint64(image.sizeInBytes()));
}

// Edge selection goes through the same bit-packed layer as vertices and faces, so a
// polyline layer costs a few words per undo step rather than a whole mesh copy. The
// three sets must also stay independent: restoring one must not disturb the others.
void DocumentTests::selectionDeltaUndoCoversEdges()
{
    Document doc;
    VCGMesh polyline;
    vcg::tri::Allocator<VCGMesh>::AddVertices(polyline, 5);
    for (int i = 0; i < 5; ++i)
        polyline.vert[std::size_t(i)].P() = vcg::Point3f(float(i), 0.0f, 0.0f);
    vcg::tri::Allocator<VCGMesh>::AddEdges(polyline, 4);
    for (int i = 0; i < 4; ++i) {
        polyline.edge[std::size_t(i)].V(0) = &polyline.vert[std::size_t(i)];
        polyline.edge[std::size_t(i)].V(1) = &polyline.vert[std::size_t(i + 1)];
    }
    doc.setSuppressUndo(true);
    const int index = doc.addMesh(polyline, QStringLiteral("Chain"),
                                  vcg::tri::io::Mask::IOM_EDGEINDEX);
    QVERIFY(index >= 0);
    doc.setSuppressUndo(false);

    // A starting state with one vertex and one edge already selected, so undo has
    // something non-empty to restore rather than just clearing everything.
    doc.mesh(index).mesh.vert[0].SetS();
    doc.mesh(index).mesh.edge[0].SetS();
    doc.markMeshSelectionChanged(index);
    doc.clearUndoHistory();

    doc.beginUndoStep(QStringLiteral("Select edges"));
    doc.mesh(index).mesh.edge[2].SetS();
    doc.mesh(index).mesh.edge[3].SetS();
    doc.markMeshSelectionChanged(index);
    doc.endUndoStep(true);

    // Stored as a selection layer beside the one geometry copy, not as a second copy.
    const UndoMemoryStats stats = doc.undoMemoryStats();
    QCOMPARE(stats.steps.size(), std::size_t(1));
    QCOMPARE(stats.uniqueGeometryCount, 1);
    QVERIFY(stats.attributeBytes > 0);

    const auto edgeSelection = [&] {
        QVector<int> on;
        const VCGMesh &m = doc.mesh(index).mesh;
        for (int i = 0; i < m.EN(); ++i)
            if (m.edge[std::size_t(i)].IsS())
                on << i;
        return on;
    };
    QCOMPARE(edgeSelection(), QVector<int>({ 0, 2, 3 }));

    QVERIFY(doc.undo());
    QCOMPARE(edgeSelection(), QVector<int>({ 0 }));
    // The vertex side of the same delta must come back untouched.
    QVERIFY(doc.mesh(index).mesh.vert[0].IsS());
    QVERIFY(!doc.mesh(index).mesh.vert[1].IsS());

    QVERIFY(doc.redo());
    QCOMPARE(edgeSelection(), QVector<int>({ 0, 2, 3 }));
    QVERIFY(doc.mesh(index).mesh.vert[0].IsS());
}

void DocumentTests::attributeLayersStoreOnlyTheElementsThatDifferFromTheCopy()
{
    Document doc;
    VCGMesh mesh;
    auto vi = vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 4);
    vi->P() = { 0, 0, 0 }; (vi + 1)->P() = { 1, 0, 0 };
    (vi + 2)->P() = { 0, 1, 0 }; (vi + 3)->P() = { 0, 0, 1 };
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, &mesh.vert[0], &mesh.vert[1], &mesh.vert[2]);
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, &mesh.vert[0], &mesh.vert[1], &mesh.vert[3]);
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, &mesh.vert[0], &mesh.vert[2], &mesh.vert[3]);
    for (auto &v : mesh.vert)
        v.C() = vcg::Color4b::White;
    for (auto &f : mesh.face)
        f.C() = vcg::Color4b::Red;
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Colors")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();
    VCGMesh &m = doc.mesh(0).mesh;

    // A vertex-only step stores the vertex colors and none of the face colors.
    doc.beginUndoStep(QStringLiteral("Vertex colors"));
    for (auto &v : m.vert)
        v.C() = vcg::Color4b::Blue;
    doc.markMeshColorChanged(0);
    doc.endUndoStep(true);
    QCOMPARE(doc.undoMemoryStats().uniqueGeometryCount, 1);
    QCOMPARE(doc.undoMemoryStats().attributeBytes, qint64(4 * sizeof(std::uint32_t)));

    // Then one face: this state's layer holds both classes, as both now differ.
    doc.beginUndoStep(QStringLiteral("Face color"));
    m.face[0].C() = vcg::Color4b::Green;
    doc.markMeshColorChanged(0);
    doc.endUndoStep(true);
    QCOMPARE(doc.undoMemoryStats().attributeBytes, qint64((4 + 4 + 3) * sizeof(std::uint32_t)));

    // Undo over the kept layer: the face colors the layer left out come back from the copy.
    QVERIFY(doc.undo());
    QCOMPARE(doc.mesh(0).mesh.face[0].cC(), vcg::Color4b(vcg::Color4b::Red));
    QCOMPARE(doc.mesh(0).mesh.vert[0].cC(), vcg::Color4b(vcg::Color4b::Blue));
    QVERIFY(doc.undo());
    QCOMPARE(doc.mesh(0).mesh.vert[0].cC(), vcg::Color4b(vcg::Color4b::White));
    QVERIFY(doc.redo());
    QVERIFY(doc.redo());
    QCOMPARE(doc.mesh(0).mesh.face[0].cC(), vcg::Color4b(vcg::Color4b::Green));
    QCOMPARE(doc.mesh(0).mesh.face[1].cC(), vcg::Color4b(vcg::Color4b::Red));
    QCOMPARE(doc.mesh(0).mesh.vert[3].cC(), vcg::Color4b(vcg::Color4b::Blue));
}

void DocumentTests::memoryStatsIncludeSelectionAndPendingSnapshots()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 65);
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Selection")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();

    doc.beginUndoStep(QStringLiteral("Select one"));
    doc.mesh(0).mesh.vert[0].SetS();
    doc.markMeshSelectionChanged(0);
    doc.endUndoStep(true);

    const UndoMemoryStats selectionStats = doc.undoMemoryStats();
    QVERIFY(selectionStats.attributeBytes > 0);
    QCOMPARE(selectionStats.uniqueGeometryCount, 1);
    QCOMPARE(selectionStats.steps.size(), size_t(1));
    QCOMPARE(selectionStats.steps.front().referencedAttributeBytes, selectionStats.attributeBytes);

    doc.clearUndoHistory();
    doc.beginUndoStep(QStringLiteral("Pending geometry"));
    const UndoMemoryStats pendingStats = doc.undoMemoryStats();
    QVERIFY(pendingStats.pendingGeometryBytes > 0);
    QVERIFY(pendingStats.totalBytes() >= pendingStats.pendingGeometryBytes);
    doc.endUndoStep(false);
    QCOMPARE(doc.undoMemoryStats().pendingBytes(), 0);
}

// States keep the selection apart from the geometry: the full step after a selection shares
// the copy made before it, and every restore -- onto that shared copy or onto the live layer
// -- puts back the selection of its own state, not the one the copy was made with.
void DocumentTests::aSelectionChangeCostsTheNextStateNoCopyOfTheMesh()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 8);
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Shared")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();
    const auto selected = [&doc](int v) { return doc.mesh(0).mesh.vert[size_t(v)].IsS(); };

    doc.beginUndoStep(QStringLiteral("Select v0"));
    doc.mesh(0).mesh.vert[0].SetS();
    doc.markMeshSelectionChanged(0);
    doc.endUndoStep(true);
    doc.setMeshName(0, QStringLiteral("Renamed"));
    QCOMPARE(doc.undoMemoryStats().uniqueGeometryCount, 1);

    doc.beginUndoStep(QStringLiteral("Move v5, select v1"));
    doc.mesh(0).mesh.vert[5].P() = vcg::Point3f(1, 2, 3);
    doc.mesh(0).mesh.vert[0].ClearS();
    doc.mesh(0).mesh.vert[1].SetS();
    doc.markMeshGeometryChanged(0);
    doc.markMeshSelectionChanged(0);
    doc.endUndoStep(true);

    // Back to the rename: a copy of the geometry captured with nothing selected.
    QVERIFY(doc.undo());
    QVERIFY(selected(0));
    QVERIFY(!selected(1));
    QCOMPARE(doc.mesh(0).mesh.vert[5].P(), vcg::Point3f(0, 0, 0));
    QVERIFY(doc.redo());
    QVERIFY(!selected(0));
    QVERIFY(selected(1));
    // Back past the selection delta and the rename to the start, then forward again.
    QVERIFY(doc.undo());
    QVERIFY(doc.undo());
    QVERIFY(doc.undo());
    QVERIFY(!selected(0));
    QVERIFY(doc.redo());
    QVERIFY(doc.redo());
    QVERIFY(selected(0));
    QCOMPARE(doc.mesh(0).name, QStringLiteral("Renamed"));
}

// The per-face edge bits are selection too: a full step that sets them alone shares the
// geometry copy, so the selection it keeps beside that copy must carry them.
void DocumentTests::aFullStepUndoesAFaceEdgeSelection()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 3);
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Edges")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();

    doc.beginUndoStep(QStringLiteral("Select an edge"));
    doc.mesh(0).mesh.face[0].SetFaceEdgeS(1);
    doc.markMeshSelectionChanged(0);
    doc.endUndoStep(true);

    QVERIFY(doc.undo());
    QVERIFY(!doc.mesh(0).mesh.face[0].IsFaceEdgeS(1));
    QVERIFY(doc.redo());
    QVERIFY(doc.mesh(0).mesh.face[0].IsFaceEdgeS(1));
    QVERIFY(!doc.mesh(0).mesh.face[0].IsFaceEdgeS(0));
}

// Colors and scalars are layers beside the geometry copy, as the selection is: changing them
// costs the next state no copy, and every restore -- onto a kept layer or onto a copy made
// with other values -- puts back its own state's.
void DocumentTests::colorAndScalarChangesShareTheGeometryCopy()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 8);
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Layers")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();
    const auto red = [&doc] { return int(doc.mesh(0).mesh.vert[0].cC()[0]); };
    const auto scalar = [&doc] { return doc.mesh(0).mesh.vert[0].cQ(); };
    const auto x = [&doc] { return doc.mesh(0).mesh.vert[0].cP().X(); };

    doc.beginUndoStep(QStringLiteral("Paint"));
    doc.mesh(0).mesh.vert[0].C() = vcg::Color4b(200, 0, 0, 255);
    doc.markMeshColorChanged(0);
    doc.endUndoStep(true);
    doc.beginUndoStep(QStringLiteral("Measure"));
    doc.mesh(0).mesh.vert[0].Q() = 7.0f;
    doc.markMeshScalarChanged(0);
    doc.endUndoStep(true);
    UndoMemoryStats stats = doc.undoMemoryStats();
    QCOMPARE(stats.uniqueGeometryCount, 1);
    QVERIFY(stats.attributeBytes > 0);

    // A geometry step copies the mesh with the colors and scalars it has then.
    doc.beginUndoStep(QStringLiteral("Move"));
    doc.mesh(0).mesh.vert[0].P() = vcg::Point3f(3, 0, 0);
    doc.markMeshGeometryChanged(0);
    doc.endUndoStep(true);
    QCOMPARE(doc.undoMemoryStats().uniqueGeometryCount, 2);

    // Back onto the first copy, which was made before the paint: both layers go on.
    QVERIFY(doc.undo());
    QCOMPARE(x(), 0.0f);
    QCOMPARE(red(), 200);
    QCOMPARE(scalar(), 7.0f);
    // The live layer is kept from here on, and differs in one layer at a time.
    QVERIFY(doc.undo());
    QCOMPARE(red(), 200);
    QCOMPARE(scalar(), 0.0f);
    QVERIFY(doc.undo());
    QCOMPARE(red(), int(vcg::Color4b(vcg::Color4b::White)[0]));
    // A jump to the tip copies the second mesh, which holds the paint and the scalar.
    QVERIFY(doc.jumpToUndoNode(3, false));
    QCOMPARE(x(), 3.0f);
    QCOMPARE(red(), 200);
    QCOMPARE(scalar(), 7.0f);
}

// A jump restores the target once -- or its nearest full snapshot and the deltas below it --
// instead of undoing and redoing through every state on the way, and leaves the redo
// branches pointing back the way it came.
void DocumentTests::jumpingRestoresTheTargetAcrossFullAndDeltaSteps()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 8);
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Jump")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();
    const auto moveTo = [&doc](float x) {
        doc.beginUndoStep(QStringLiteral("Move"));
        doc.mesh(0).mesh.vert[0].P() = vcg::Point3f(x, 0, 0);
        doc.markMeshGeometryChanged(0);
        doc.endUndoStep(true);
        return doc.undoCurrentNodeId();
    };
    const auto select = [&doc](int v) {
        doc.beginUndoStep(QStringLiteral("Select"));
        doc.mesh(0).mesh.vert[size_t(v)].SetS();
        doc.markMeshSelectionChanged(0);
        doc.endUndoStep(true);
        return doc.undoCurrentNodeId();
    };
    const auto check = [&doc](float x, std::initializer_list<int> selectedVerts) {
        const VCGMesh &live = doc.mesh(0).mesh;
        if (live.vert[0].P().X() != x)
            return false;
        for (int v = 0; v < 8; ++v) {
            const bool want = std::find(selectedVerts.begin(), selectedVerts.end(), v) != selectedVerts.end();
            if (live.vert[size_t(v)].IsS() != want)
                return false;
        }
        return true;
    };

    moveTo(1.0f);
    const int b = select(1);
    moveTo(2.0f);
    const int d = select(2);
    QVERIFY(doc.undo());
    QVERIFY(doc.undo());
    const int e = moveTo(5.0f);

    QVERIFY(doc.jumpToUndoNode(d, false));
    QVERIFY(check(2.0f, { 1, 2 }));
    QVERIFY(doc.undo());
    QVERIFY(check(2.0f, { 1 }));
    QVERIFY(doc.jumpToUndoNode(b, false));
    QVERIFY(check(1.0f, { 1 }));
    QVERIFY(doc.jumpToUndoNode(e, false));
    QVERIFY(check(5.0f, { 1 }));
    QVERIFY(doc.jumpToUndoNode(0, false));
    QVERIFY(check(0.0f, {}));
    // Redo retraces the jump: up to B, and on along the branch it came down, to E.
    QVERIFY(doc.redo());
    QVERIFY(doc.redo());
    QVERIFY(doc.redo());
    QCOMPARE(doc.undoCurrentNodeId(), e);
    QVERIFY(check(5.0f, { 1 }));
}

// Pruning to a byte budget keeps as much of the recent history as fits the target (four
// fifths of the budget) and no more: one state further back would not fit.
void DocumentTests::aMemoryBudgetKeepsTheNewestStatesThatFit()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 1000);
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Budget")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();
    for (int step = 1; step <= 6; ++step) {
        doc.beginUndoStep(QStringLiteral("Move"));
        doc.mesh(0).mesh.vert[0].P().X() = float(step);
        doc.markMeshGeometryChanged(0);
        doc.endUndoStep(true);
    }
    const UndoMemoryStats before = doc.undoMemoryStats();
    QCOMPARE(before.uniqueGeometryCount, 7);
    // Every state is one copy of the mesh, which holds its selection too: no layers.
    const qint64 copy = before.steps.back().referencedGeometryBytes;
    QVERIFY(copy > 0);
    QCOMPARE(before.geometryBytes, 7 * copy);
    QCOMPARE(before.attributeBytes, 0);

    const qint64 budget = 5 * copy;
    const qint64 target = budget * 4 / 5;
    const UndoPruneResult result = doc.pruneUndoToMemoryBudget(budget);
    QVERIFY(!result.cleared);
    const int kept = doc.undoMemoryStats().uniqueGeometryCount;
    QVERIFY(kept * copy <= target);
    QVERIFY((kept + 1) * copy > target);
    QCOMPARE(doc.mesh(0).mesh.vert[0].P().X(), 6.0f);
    for (int i = 1; i < kept; ++i)
        QVERIFY(doc.undo());
    QVERIFY(!doc.canUndo());
}

void DocumentTests::undoMemoryBudgetAndPressurePurgeSafely()
{
    Document doc;
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, 32);
    doc.setSuppressUndo(true);
    QCOMPARE(doc.addMesh(mesh, QStringLiteral("Budget")), 0);
    doc.setSuppressUndo(false);
    doc.clearUndoHistory();

    doc.beginUndoStep(QStringLiteral("Move vertex"));
    doc.mesh(0).mesh.vert[0].P().X() += 1.0f;
    doc.markMeshGeometryChanged(0);
    doc.endUndoStep(true);
    QVERIFY(doc.canUndo());
    QVERIFY(doc.undoMemoryStats().totalBytes() > 1);

    doc.setUndoMemoryLimitBytes(1);
    QCOMPARE(doc.undoMemoryLimitBytes(), 1);
    QVERIFY(!doc.canUndo());
    QCOMPARE(doc.undoMemoryStats().totalBytes(), 0);

    // A critical event received during an operation is remembered, not applied
    // to data structures being captured. It is applied immediately after close.
    doc.setUndoMemoryLimitBytes(0);
    doc.beginUndoStep(QStringLiteral("Deferred pressure"));
    doc.mesh(0).mesh.vert[0].P().Y() += 1.0f;
    doc.markMeshGeometryChanged(0);
    doc.handleUndoMemoryPressure(true);
    QVERIFY(doc.undoStepActive());
    QVERIFY(doc.undoMemoryStats().pendingGeometryBytes > 0);
    doc.endUndoStep(true);
    QVERIFY(!doc.canUndo());
    QCOMPARE(doc.undoMemoryStats().totalBytes(), 0);
}

void DocumentTests::processMemoryInfoReportsCurrentProcess()
{
    const ProcessMemoryInfo info = queryCurrentProcessMemoryInfo();
    QVERIFY(info.preferredBytes() > 0);
#if defined(Q_OS_DARWIN)
    QVERIFY(info.physicalFootprintBytes > 0);
#endif
}

void DocumentTests::openDialogFilterContainsKnownFormats()
{
    Document doc;
    const QString filter = doc.openDialogFilter();
    const QStringList filters = filter.split(QStringLiteral(";;"), Qt::SkipEmptyParts);

    QVERIFY(!filters.isEmpty());
    QVERIFY(filters.first().contains(QStringLiteral("*.ply")));
    QVERIFY(filters.first().contains(QStringLiteral("*.obj")));
    QVERIFY(filters.first().contains(QStringLiteral("*.mlp")));
    QVERIFY(filter.contains(QStringLiteral("MeshLab Project (*.mlp)")));
    QVERIFY(filter.contains(QStringLiteral("All Files (*)")));
    QVERIFY(filter.contains(QStringLiteral("3MF Files (*.3mf)")));
}

// Qt sets the C locale from the environment at start-up (setlocale(LC_ALL, "") on Unix), so
// in an Italian or German session strtod, sscanf and printf read and write a comma as the
// decimal separator. A text format must not care: every pair of writer and reader is run
// with one side in a comma locale and the other in "C", which tells a reader that misreads
// from a writer that miswrites.
void DocumentTests::textFormatsIgnoreTheNumericLocale()
{
    const char *commaLocale = nullptr;
    for (const char *name : { "it_IT.UTF-8", "it_IT.utf8", "de_DE.UTF-8", "de_DE.utf8", "it_IT", "de_DE" })
        if (std::setlocale(LC_NUMERIC, name)) { commaLocale = name; break; }
    std::setlocale(LC_NUMERIC, "C");
    if (!commaLocale)
        QSKIP("No locale with a decimal comma is installed.");
    const auto restoreLocale = qScopeGuard([] { std::setlocale(LC_NUMERIC, "C"); });

    VCGMesh mesh;
    const float coords[4][3] = { { 0.5f, 0.25f, -1.75f }, { 2.125f, 0.5f, 0.0f },
                                 { 0.75f, 3.5f, 1.5f }, { 2.25f, 3.0625f, -0.5f } };
    for (const auto &c : coords)
        vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(c[0], c[1], c[2]));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(1), size_t(3), size_t(2));

    Document probe;
    QStringList previous;
    const QStringList extensions = { "ply", "obj", "stl", "off", "gltf", "3mf", "e57", "usda" };
    for (const QString &ext : extensions)
        previous << probe.preferredImportPluginForExtension(ext);
    const auto restorePreferences = qScopeGuard([&] {
        for (int i = 0; i < extensions.size(); ++i)
            probe.setPreferredImportPluginForExtension(extensions[i], previous[i]);
    });

    // canWrite is false where the save would not reach the plugin under test: rapidobj has
    // no writer (the save falls back to io_vcg), and TrueForm's OBJ writer formats with
    // snprintf on Apple clang, which lacks floating-point std::to_chars.
#if defined(__apple_build_version__)
    const bool trueFormObjWrites = false;
#else
    const bool trueFormObjWrites = true;
#endif
    struct Case { QString ext; QString plugin; bool canWrite; };
    const QList<Case> cases = {
        { "ply", "io_vcg", true }, { "obj", "io_vcg", true }, { "obj", "io_obj_rapidobj", false },
        { "obj", "meshlab2.io.trueform", trueFormObjWrites }, { "stl", "io_vcg", true },
        { "stl", "meshlab2.io.trueform", true }, { "off", "io_vcg", true }, { "gltf", "io_gltf", true },
        { "3mf", "io_3mf", true }, { "e57", "io_e57", true }, { "usda", "io_usd", true },
    };
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QStringList failures;
    for (const Case &c : cases) {
        for (const bool commaWrites : { false, true }) {
            if (commaWrites && !c.canWrite)
                continue;
            const QString path = dir.filePath(QStringLiteral("%1_%2.%3")
                                                  .arg(c.plugin, commaWrites ? "w" : "r", c.ext));
            MeshIOSaveOptions options;
            options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX;
            options.binary = false;
            Document source;
            source.setPreferredImportPluginForExtension(c.ext, c.plugin);
            source.addMesh(mesh, QStringLiteral("quad"), options.mask);
            std::setlocale(LC_NUMERIC, commaWrites ? commaLocale : "C");
            const int saved = source.saveMesh(0, path, options);
            std::setlocale(LC_NUMERIC, commaWrites ? "C" : commaLocale);
            Document loaded;
            loaded.setPreferredImportPluginForExtension(c.ext, c.plugin);
            QString error;
            const int read = saved == 0 ? loaded.loadMesh(path, &error) : -1;
            std::setlocale(LC_NUMERIC, "C");
            const QString side = commaWrites ? QStringLiteral("writer") : QStringLiteral("reader");
            const QString label = QStringLiteral("%1 %2 (%3)").arg(c.plugin, c.ext, side);
            if (saved != 0) { failures << label + QStringLiteral(": save failed"); continue; }
            if (read != 0 || loaded.meshCount() != 1) { failures << label + QStringLiteral(": load failed: ") + error; continue; }
            vcg::Box3f box;
            for (const VCGVertex &v : loaded.mesh(0).mesh.vert)
                if (!v.IsD())
                    box.Add(v.cP());
            const bool ok = std::abs(box.min.X() - 0.5f) < 1e-4f && std::abs(box.max.X() - 2.25f) < 1e-4f
                && std::abs(box.min.Y() - 0.25f) < 1e-4f && std::abs(box.max.Y() - 3.5f) < 1e-4f
                && std::abs(box.min.Z() + 1.75f) < 1e-4f && std::abs(box.max.Z() - 1.5f) < 1e-4f;
            if (!ok)
                failures << label;
        }
    }
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QStringLiteral("; "))));
}

void DocumentTests::saveAndLoad3MFRoundTrip()
{
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(2.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0.0f, 3.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(2.0f, 3.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(1), size_t(3), size_t(2));
    mesh.face[0].C() = vcg::Color4b(255, 0, 0, 255);
    mesh.face[1].C() = vcg::Color4b(0, 0, 255, 128);

    Document source;
    const int meshIndex = source.addMesh(
        mesh, QStringLiteral("triangles"), vcg::tri::io::Mask::IOM_FACECOLOR);
    QVERIFY(meshIndex >= 0);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("roundtrip.3mf"));
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
        | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_FACECOLOR;
    QCOMPARE(source.saveMesh(meshIndex, path, options), 0);
    QVERIFY(QFileInfo(path).size() > 0);

    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    QCOMPARE(loaded.meshCount(), 1);
    QCOMPARE(loaded.mesh(0).mesh.VN(), 4);
    QCOMPARE(loaded.mesh(0).mesh.FN(), 2);
    QVERIFY(loaded.mesh(0).ioMask & vcg::tri::io::Mask::IOM_FACECOLOR);
    const VCGMesh &result = loaded.mesh(0).mesh;
    QCOMPARE(result.vert[1].cP().X(), 2.0f);
    QCOMPARE(result.vert[2].cP().Y(), 3.0f);
    QCOMPARE(result.face[0].cC(), vcg::Color4b(255, 0, 0, 255));
    QCOMPARE(result.face[1].cC(), vcg::Color4b(0, 0, 255, 128));
}

// 3MF colors the corners of a triangle, so vertex colors are written as every corner taking its
// vertex's color, and read back exactly: the writer used to write face colors only, and a layer
// colored per vertex came back white.
void DocumentTests::threeMFVertexColorsRoundTrip()
{
    VCGMesh mesh;
    for (const auto &p : { VCGMesh::CoordType(0, 0, 0), VCGMesh::CoordType(1, 0, 0), VCGMesh::CoordType(0, 1, 0),
                           VCGMesh::CoordType(1, 1, 0) })
        vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, p);
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(1), size_t(3), size_t(2));
    const vcg::Color4b colors[] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 128 }, { 10, 20, 30, 255 } };
    for (int i = 0; i < 4; ++i)
        mesh.vert[size_t(i)].C() = colors[i];

    using M = vcg::tri::io::Mask;
    Document source;
    const int index = source.addMesh(mesh, QStringLiteral("colored"), M::IOM_VERTCOLOR);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colored.3mf"));
    QCOMPARE(source.saveMesh(index, path), 0);

    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    const Document::MeshEntry &entry = loaded.mesh(0);
    QVERIFY(entry.ioMask & M::IOM_VERTCOLOR);
    QVERIFY(!(entry.ioMask & M::IOM_FACECOLOR));
    QCOMPARE(entry.mesh.VN(), 4);
    for (int i = 0; i < 4; ++i)
        QCOMPARE(entry.mesh.vert[size_t(i)].cC(), colors[i]);
}

// When a vertex has one color on one triangle and another on the next, no layer can hold that:
// the triangles keep the average of their corners as face colors, rather than the first corner
// as they used to, and the vertices are not colored.
void DocumentTests::threeMFCornerColorsThatDisagreeBecomeFaceColors()
{
#if !__has_include(<lib3mf_implicit.hpp>)
    QSKIP("This build has no lib3mf.");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("corners.3mf"));
    {
        const auto wrapper = Lib3MF::CWrapper::loadLibrary();
        const auto model = wrapper->CreateModel();
        const auto colors = model->AddColorGroup();
        const Lib3MF_uint32 red = colors->AddColor({ 255, 0, 0, 255 });
        const Lib3MF_uint32 green = colors->AddColor({ 0, 255, 0, 255 });
        const Lib3MF_uint32 blue = colors->AddColor({ 0, 0, 255, 255 });
        const auto object = model->AddMeshObject();
        // Two triangles sharing the edge 1-2; vertex 1 is green on the first and red on the second.
        const std::vector<Lib3MF::sPosition> vertices = { { { 0, 0, 0 } }, { { 1, 0, 0 } }, { { 0, 1, 0 } },
                                                          { { 1, 1, 0 } } };
        const std::vector<Lib3MF::sTriangle> triangles = { { { 0, 1, 2 } }, { { 1, 3, 2 } } };
        object->SetGeometry(vertices, triangles);
        const Lib3MF_uint32 group = colors->GetUniqueResourceID();
        object->SetObjectLevelProperty(group, red);
        const std::vector<Lib3MF::sTriangleProperties> properties = { { group, { red, green, blue } },
                                                                      { group, { red, red, blue } } };
        object->SetAllTriangleProperties(properties);
        model->AddBuildItem(object.get(), wrapper->GetIdentityTransform());
        model->QueryWriter("3mf")->WriteToFile(path.toStdString());
    }

    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    const Document::MeshEntry &entry = loaded.mesh(0);
    using M = vcg::tri::io::Mask;
    QVERIFY(entry.ioMask & M::IOM_FACECOLOR);
    QVERIFY(!(entry.ioMask & M::IOM_VERTCOLOR));
    QCOMPARE(entry.mesh.face[0].cC(), vcg::Color4b(85, 85, 85, 255));
    QCOMPARE(entry.mesh.face[1].cC(), vcg::Color4b(170, 0, 85, 255));
#endif
}

// A 3MF file's build items are layers: Export Visible Layers writes one object and build item per
// visible layer, named by it and placed by its matrix, and Import Layers reads them back as they
// were -- the open used to merge every item, and the export refused the format. An image two
// layers use is stored once. Opened, the file is still one layer with every item placed.
void DocumentTests::threeMFScenesRoundTripVisibleLayers()
{
    const auto makeQuad = [](VCGMesh &quad, bool textured) {
        for (const auto &p : { VCGMesh::CoordType(0, 0, 0), VCGMesh::CoordType(2, 0, 0), VCGMesh::CoordType(0, 3, 0),
                               VCGMesh::CoordType(2, 3, 0) })
            vcg::tri::Allocator<VCGMesh>::AddVertex(quad, p);
        vcg::tri::Allocator<VCGMesh>::AddFace(quad, size_t(0), size_t(1), size_t(2));
        vcg::tri::Allocator<VCGMesh>::AddFace(quad, size_t(1), size_t(3), size_t(2));
        if (!textured)
            return;
        quad.face.EnableWedgeTexCoord();
        for (VCGFace &f : quad.face)
            for (int corner = 0; corner < 3; ++corner) {
                f.WT(corner).U() = f.cP(corner).X() / 2.0f;
                f.WT(corner).V() = f.cP(corner).Y() / 3.0f;
                f.WT(corner).N() = 0;
            }
    };
    VCGMesh quad, colored;
    makeQuad(quad, true);
    makeQuad(colored, false);
    colored.face[0].C() = vcg::Color4b(255, 0, 0, 255);
    colored.face[1].C() = vcg::Color4b(0, 0, 255, 255);
    QImage checker(4, 4, QImage::Format_RGBA8888);
    checker.fill(Qt::yellow);
    checker.setPixelColor(0, 0, Qt::black);

    using M = vcg::tri::io::Mask;
    Document source;
    source.addMesh(quad, QStringLiteral("Left"), M::IOM_WEDGTEXCOORD);
    source.addMesh(quad, QStringLiteral("Right"), M::IOM_WEDGTEXCOORD);
    source.addMesh(colored, QStringLiteral("Painted"), M::IOM_FACECOLOR);
    source.addMesh(quad, QStringLiteral("Hidden"), M::IOM_VERTCOORD | M::IOM_FACEINDEX);
    for (int i = 0; i < 2; ++i)
        TextureAssociationUtils::resetTextureAssociations(source.mesh(i),
            { TextureAssociationUtils::makeTextureAssetFromImage(checker, QStringLiteral("checker.png")) });
    source.mesh(1).transform.translate(10, 0, 0);
    source.mesh(2).transform.rotate(90, 0, 0, 1);
    source.mesh(2).transform.translate(0, 0, 5);
    source.setMeshVisible(3, false);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("scene.3mf"));
    QVERIFY(source.savesScenes(path));
    QString error;
    QVERIFY2(source.exportVisibleLayers(path, &error) == 0, qPrintable(error));

    Document imported;
    QVERIFY2(imported.importLayers(path, &error) == 0, qPrintable(error));
    QCOMPARE(imported.meshCount(), 3);
    const QStringList names = { QStringLiteral("Left"), QStringLiteral("Right"), QStringLiteral("Painted") };
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(imported.mesh(i).name, names[i]);
        QVERIFY(qFuzzyCompare(imported.mesh(i).transform, source.mesh(i).transform));
        QCOMPARE(imported.mesh(i).mesh.FN(), 2);
        QVERIFY((imported.mesh(i).mesh.vert[3].cP() - VCGMesh::CoordType(2, 3, 0)).Norm() < 1e-6f);
    }
    for (int i = 0; i < 2; ++i) {
        const Document::MeshEntry &entry = imported.mesh(i);
        QVERIFY(entry.ioMask & M::IOM_WEDGTEXCOORD);
        QCOMPARE(entry.mesh.face[1].cWT(1).U(), 1.0f);
        QImage image;
        QVERIFY2(TextureAssociationUtils::loadAssociatedTextureImage(entry, 0, image, error), qPrintable(error));
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(image.pixelColor(1, 1), QColor(Qt::yellow));
    }
    QVERIFY(imported.mesh(2).ioMask & M::IOM_FACECOLOR);
    QCOMPARE(imported.mesh(2).mesh.face[1].cC(), vcg::Color4b(0, 0, 255, 255));
    QVERIFY(imported.undo());
    QCOMPARE(imported.meshCount(), 0);

#if __has_include(<lib3mf_implicit.hpp>)
    {
        const auto wrapper = Lib3MF::CWrapper::loadLibrary();
        const auto model = wrapper->CreateModel();
        model->QueryReader("3mf")->ReadFromFile(path.toStdString());
        int textures = 0;
        for (auto it = model->GetTexture2Ds(); it->MoveNext();)
            ++textures;
        QCOMPARE(textures, 1);
    }
#endif

    // Opened, the scene is one layer, every item placed by its transform.
    Document flat;
    QCOMPARE(flat.loadMesh(path), 0);
    QCOMPARE(flat.meshCount(), 1);
    QCOMPARE(flat.mesh(0).mesh.FN(), 6);
    bool movedCorner = false;
    for (const VCGVertex &v : flat.mesh(0).mesh.vert)
        movedCorner |= (v.cP() - VCGMesh::CoordType(12, 3, 0)).Norm() < 1e-5f;
    QVERIFY(movedCorner);
}

// TrueForm is a second, independent OBJ/STL reader-writer. It exists precisely so a file
// one parser rejects can be opened by another, so the test forces it to be the reader for
// both extensions rather than accepting whichever plugin happens to be registered first.
//
// It carries geometry only — no UVs, normals or materials — and STL import welds
// coincident vertices while loading, which is what the vertex-count assertions check.
// A PLY may hang a variable-length list property off the vertex element. vcglib does
// not store such a property, so it skips it -- and the skip used to read the whole list
// into a 512 byte stack buffer in one go. A uchar count reaches 255, so a uint32 list
// longer than 128 entries smashed the stack: a valid file, straight from a scanner,
// aborting the application. Only vertices past that threshold trigger it, so a file can
// be millions of points long and fail on exactly one of them.
// Exporting a polygonal mesh walks the faux-edge chain around each polygon to rebuild it
// (PolygonSupport::ExtractPolygon). The walk stops when it returns to where it started --
// which never happens if the chain does not close, and an OBJ face that lists the same
// vertex several times produces exactly that. With asserts compiled out, as in a release
// build, the walk then appends to its output vector forever: the reported symptom was the
// application wedged with a 40 GB footprint, not a crash.
void DocumentTests::polygonalOffExportSurvivesMalformedFaces()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString objPath = dir.filePath(QStringLiteral("malformed.obj"));

    {
        QFile obj(objPath);
        QVERIFY(obj.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream out(&obj);
        // A small patch of clean quads for the walk to wander into...
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x)
                out << "v " << x << " " << y << " 0\n";
        // ...plus one more vertex so the bad face has somewhere else to point.
        out << "v 0.5 0.5 1\n";
        out << "f 1 2 5 4\n";
        out << "f 2 3 6 5\n";
        out << "f 4 5 8 7\n";
        out << "f 5 6 9 8\n";
        // Twelve corners, five distinct vertices, each repeated -- the shape of the
        // faces that triggered this, straight out of a real scanner export.
        out << "f 1 2 3 5 10 2 1 5 3 2 10 5\n";
        obj.close();
    }

    Document doc;
    const int index = doc.loadMesh(objPath);
    QVERIFY2(index >= 0, "the malformed OBJ did not load at all");

    const QString offPath = dir.filePath(QStringLiteral("out.off"));
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
        | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_BITPOLYGONAL;

    // Before the fix this never returned.
    QElapsedTimer timer;
    timer.start();
    const int saveErr = doc.saveMesh(index, offPath, options);
    QCOMPARE(saveErr, 0);
    QVERIFY2(timer.elapsed() < 10000,
             qPrintable(QStringLiteral("polygonal OFF export took %1 ms").arg(timer.elapsed())));

    // The polygon count in the header is computed before the walk, so a walk that gives
    // up must still emit a polygon -- otherwise the file is inconsistent and will not
    // load back.
    Document reloaded;
    QVERIFY2(reloaded.loadMesh(offPath) >= 0,
             "the exported OFF could not be read back");
    QVERIFY(reloaded.mesh(0).mesh.VN() > 0);
    QVERIFY(reloaded.mesh(0).mesh.FN() > 0);
}

// The companion to the test above: the malformed-face guards must cost a clean mesh
// nothing. A quad grid has a boundary and plenty of interior diagonals, which is where
// the walk does its work.
void DocumentTests::polygonalOffExportKeepsEveryWellFormedQuad()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString objPath = dir.filePath(QStringLiteral("grid.obj"));

    constexpr int kSide = 12;
    constexpr int kQuads = (kSide - 1) * (kSide - 1);
    {
        QFile obj(objPath);
        QVERIFY(obj.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream out(&obj);
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x)
                out << "v " << x << " " << y << " 0\n";
        for (int y = 0; y < kSide - 1; ++y) {
            for (int x = 0; x < kSide - 1; ++x) {
                const int a = y * kSide + x + 1;
                out << "f " << a << " " << a + 1 << " " << a + kSide + 1 << " "
                    << a + kSide << "\n";
            }
        }
    }

    Document doc;
    const int index = doc.loadMesh(objPath);
    QVERIFY(index >= 0);
    QCOMPARE(doc.mesh(index).polygonFaceCount, kQuads);

    const QString offPath = dir.filePath(QStringLiteral("grid.off"));
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
        | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_BITPOLYGONAL;
    QCOMPARE(doc.saveMesh(index, offPath, options), 0);

    // Every quad survives as a quad: a guard that gave up early would emit the seed
    // triangle instead, and both counts would drop.
    Document reloaded;
    QVERIFY(reloaded.loadMesh(offPath) >= 0);
    QCOMPARE(reloaded.mesh(0).polygonFaceCount, kQuads);
    QCOMPARE(reloaded.mesh(0).mesh.FN(), kQuads * 2);
    QCOMPARE(reloaded.mesh(0).mesh.VN(), kSide * kSide);
}

// Per-edge scalars had no place in the PLY mask until IOM_EDGEQUALITY existed, so they
// were memory-only and lost on save. This is the proof that they now survive a file.
void DocumentTests::plyEdgeScalarsRoundTrip()
{
    using Mask = vcg::tri::io::Mask;

    VCGMesh polyline;
    vcg::tri::Allocator<VCGMesh>::AddVertices(polyline, 4);
    for (int i = 0; i < 4; ++i)
        polyline.vert[std::size_t(i)].P() = vcg::Point3f(float(i), 0.0f, 0.0f);
    vcg::tri::Allocator<VCGMesh>::AddEdges(polyline, 3);
    // Deliberately awkward values: negative, zero, and fractional.
    const float expected[3] = { -2.5f, 0.0f, 17.25f };
    for (int i = 0; i < 3; ++i) {
        polyline.edge[std::size_t(i)].V(0) = &polyline.vert[std::size_t(i)];
        polyline.edge[std::size_t(i)].V(1) = &polyline.vert[std::size_t(i + 1)];
        polyline.edge[std::size_t(i)].Q() = expected[i];
        polyline.edge[std::size_t(i)].C() = vcg::Color4b(9 * i, 1, 2, 255);
    }
    vcg::tri::UpdateBounding<VCGMesh>::Box(polyline);

    Document doc;
    const int index = doc.addMesh(
        polyline, QStringLiteral("scalars"),
        Mask::IOM_EDGEINDEX | Mask::IOM_EDGECOLOR | Mask::IOM_EDGEQUALITY);
    QVERIFY(index >= 0);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const bool binary : { false, true }) {
        const QString path = dir.filePath(
            binary ? QStringLiteral("edge_scalars_binary.ply")
                   : QStringLiteral("edge_scalars_ascii.ply"));
        MeshIOSaveOptions options;
        options.binary = binary;
        options.mask = Mask::IOM_VERTCOORD | Mask::IOM_EDGEINDEX
            | Mask::IOM_EDGECOLOR | Mask::IOM_EDGEQUALITY;
        QCOMPARE(doc.saveMesh(index, path, options), 0);

        Document reloaded;
        const int reloadedIndex = reloaded.loadMesh(path);
        QVERIFY2(reloadedIndex >= 0, qPrintable(path));
        const Document::MeshEntry &entry = reloaded.mesh(reloadedIndex);
        QVERIFY(entry.ioMask & Mask::IOM_EDGEQUALITY);
        QCOMPARE(entry.mesh.EN(), 3);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(entry.mesh.edge[std::size_t(i)].cQ(), expected[i]);
        // Colour must still survive alongside it.
        QVERIFY(entry.ioMask & Mask::IOM_EDGECOLOR);
        QCOMPARE(int(entry.mesh.edge[1].cC()[0]), 9);
    }

    // Saving without the bit must leave it out of the file, not write it anyway.
    const QString bare = dir.filePath(QStringLiteral("edge_no_scalars.ply"));
    MeshIOSaveOptions plain;
    plain.binary = false;
    plain.mask = Mask::IOM_VERTCOORD | Mask::IOM_EDGEINDEX;
    QCOMPARE(doc.saveMesh(index, bare, plain), 0);
    Document bareDoc;
    const int bareIndex = bareDoc.loadMesh(bare);
    QVERIFY(bareIndex >= 0);
    QVERIFY(!(bareDoc.mesh(bareIndex).ioMask & Mask::IOM_EDGEQUALITY));
}

namespace {
// The header of a PLY file, up to end_header.
QString plyHeader(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QString header;
    while (!file.atEnd()) {
        const QString line = QString::fromLatin1(file.readLine());
        header += line;
        if (line.startsWith(QLatin1String("end_header")))
            break;
    }
    return header;
}

// Relative: ASCII PLY writes floats with 7 significant digits, however small.
bool closeTo(float a, float b)
{
    return std::abs(a - b) <= 1e-6f * std::max(std::abs(a), std::abs(b));
}
}

// A layer's scalars survive a PLY save, binary and ASCII: the current ones in `quality`, with
// the names a header comment records, and the stored ones as properties of their own -- `quality`
// among them, written under another name because VCGLib reads `quality` as the current one.
void DocumentTests::plyScalarsRoundTrip()
{
    using Mask = vcg::tri::io::Mask;
    using MeshScalars::Element;

    VCGMesh tetra;
    vcg::tri::Tetrahedron(tetra);
    Document doc;
    const int index = doc.addMesh(tetra, QStringLiteral("scalars"),
        Mask::IOM_VERTCOORD | Mask::IOM_FACEINDEX | Mask::IOM_VERTQUALITY | Mask::IOM_FACEQUALITY);
    QVERIFY(index >= 0);
    Document::MeshEntry &entry = doc.mesh(index);
    // Deliberately awkward values: tiny, negative, large, zero.
    const std::vector<float> curvature { 1e-7f, -3.25f, 12345.678f, 0.0f };
    const std::vector<float> quality { 0.5f, 1.5f, 2.5f, 3.5f };
    const std::vector<float> thickness { -1e-6f, 2e-8f, 7.0f, 1e6f };
    const std::vector<float> escapedLooking { 9.0f, 8.0f, 7.0f, 6.0f };
    const std::vector<float> faceCurrent { 0.25f, -0.25f, 4.0f, 8.0f };
    const std::vector<float> region { 1.0f, 2.0f, 3.0f, 4.0f };
    MeshScalars::setCurrentValues(entry.mesh, Element::Vertex, curvature);
    MeshScalars::nameCurrent(entry, Element::Vertex, QStringLiteral("curvature"));
    MeshScalars::store(entry.mesh, Element::Vertex, "quality", quality);
    MeshScalars::store(entry.mesh, Element::Vertex, "thickness", thickness);
    // A name that would read as an escaped one
    MeshScalars::store(entry.mesh, Element::Vertex, "scalar_radius", escapedLooking);
    MeshScalars::setCurrentValues(entry.mesh, Element::Face, faceCurrent);
    MeshScalars::store(entry.mesh, Element::Face, "region", region);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const bool binary : { false, true }) {
        const QString path = dir.filePath(binary ? QStringLiteral("binary.ply") : QStringLiteral("ascii.ply"));
        MeshIOSaveOptions options;
        options.binary = binary;
        QCOMPARE(doc.saveMesh(index, path, options), 0);

        const QString header = plyHeader(path);
        QVERIFY2(header.contains(QLatin1String("comment current_vertex_scalar curvature\n")), qPrintable(header));
        QVERIFY2(!header.contains(QLatin1String("current_face_scalar")), qPrintable(header));
        QVERIFY2(header.contains(QLatin1String("property float scalar_quality\n")), qPrintable(header));
        QVERIFY2(header.contains(QLatin1String("property float scalar_scalar_radius\n")), qPrintable(header));
        QVERIFY2(header.contains(QLatin1String("property float thickness\n")), qPrintable(header));

        Document reloaded;
        const int reloadedIndex = reloaded.loadMesh(path);
        QVERIFY2(reloadedIndex >= 0, qPrintable(path));
        const Document::MeshEntry &loaded = reloaded.mesh(reloadedIndex);
        QCOMPARE(MeshScalars::names(loaded, Element::Vertex),
                 QStringList({ "curvature", "quality", "scalar_radius", "thickness" }));
        QCOMPARE(MeshScalars::names(loaded, Element::Face), QStringList({ "quality", "region" }));
        const auto same = [](const std::vector<float> &got, const std::vector<float> &want) {
            if (got.size() != want.size())
                return false;
            for (size_t i = 0; i < got.size(); ++i)
                if (!closeTo(got[i], want[i]))
                    return false;
            return true;
        };
        QVERIFY(same(MeshScalars::currentValues(loaded.mesh, Element::Vertex), curvature));
        QVERIFY(same(MeshScalars::storedValues(loaded.mesh, Element::Vertex, "quality"), quality));
        QVERIFY(same(MeshScalars::storedValues(loaded.mesh, Element::Vertex, "thickness"), thickness));
        QVERIFY(same(MeshScalars::storedValues(loaded.mesh, Element::Vertex, "scalar_radius"), escapedLooking));
        QVERIFY(same(MeshScalars::currentValues(loaded.mesh, Element::Face), faceCurrent));
        QVERIFY(same(MeshScalars::storedValues(loaded.mesh, Element::Face, "region"), region));
    }
}

// Other tools' PLY files carry their per-element values as properties of any numeric type and
// any name: each one VCGLib leaves alone is read, as float, into a stored scalar. A name that is
// not an identifier is made one, giving way to the names that already are.
void DocumentTests::plyReadsOtherToolsProperties()
{
    using MeshScalars::Element;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("foreign.ply"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("ply\n"
                   "format binary_little_endian 1.0\n"
                   "comment current_face_scalar not-a-name\n"
                   "element vertex 3\n"
                   "property float x\n"
                   "property float y\n"
                   "property float z\n"
                   "property double temperature\n"
                   "property uint label\n"
                   "property uchar flow-rate\n"
                   "property short flow_rate\n"
                   "property float quality\n"
                   "element face 1\n"
                   "property list uchar int vertex_indices\n"
                   "property float quality\n"
                   "property ushort 2nd\n"
                   "property uchar fi\n"
                   "end_header\n");
        QDataStream out(&file);
        out.setByteOrder(QDataStream::LittleEndian);
        out.setFloatingPointPrecision(QDataStream::SinglePrecision);
        const double temperature[3] = { 21.5, -40.25, 1e10 };
        const quint32 label[3] = { 7u, 4000000000u, 0u };
        const quint8 flowDash[3] = { 1, 2, 255 };
        const qint16 flowUnderscore[3] = { -300, 0, 300 };
        for (int i = 0; i < 3; ++i) {
            out << float(i) << float(i == 1) << float(i == 2);
            out.setFloatingPointPrecision(QDataStream::DoublePrecision);
            out << temperature[i];
            out.setFloatingPointPrecision(QDataStream::SinglePrecision);
            out << label[i] << flowDash[i] << flowUnderscore[i] << float(10 * i);
        }
        out << quint8(3) << qint32(0) << qint32(1) << qint32(2) << 0.75f << quint16(65000) << quint8(9);
    }

    Document doc;
    const int index = doc.loadMesh(path);
    QVERIFY(index >= 0);
    const Document::MeshEntry &entry = doc.mesh(index);
    QCOMPARE(MeshScalars::names(entry, Element::Vertex),
             QStringList({ "quality", "flow_rate", "flow_rate_2", "label", "temperature" }));
    QCOMPARE(MeshScalars::currentValues(entry.mesh, Element::Vertex), std::vector<float>({ 0.0f, 10.0f, 20.0f }));
    QCOMPARE(MeshScalars::storedValues(entry.mesh, Element::Vertex, "temperature"),
             std::vector<float>({ 21.5f, -40.25f, 1e10f }));
    QCOMPARE(MeshScalars::storedValues(entry.mesh, Element::Vertex, "label"),
             std::vector<float>({ 7.0f, float(4000000000u), 0.0f }));
    // flow_rate is an identifier already, and keeps its name; flow-rate is made one, and yields.
    QCOMPARE(MeshScalars::storedValues(entry.mesh, Element::Vertex, "flow_rate"),
             std::vector<float>({ -300.0f, 0.0f, 300.0f }));
    QCOMPARE(MeshScalars::storedValues(entry.mesh, Element::Vertex, "flow_rate_2"),
             std::vector<float>({ 1.0f, 2.0f, 255.0f }));
    // The face's current scalar is named by a comment that cannot name one: it keeps the default.
    // fi is an identifier, but an expression variable too: it is made a name as 2nd is.
    QCOMPARE(MeshScalars::names(entry, Element::Face), QStringList({ "quality", "_2nd", "fi_" }));
    QCOMPARE(MeshScalars::currentValues(entry.mesh, Element::Face), std::vector<float>({ 0.75f }));
    QCOMPARE(MeshScalars::storedValues(entry.mesh, Element::Face, "_2nd"), std::vector<float>({ 65000.0f }));
    QCOMPARE(MeshScalars::storedValues(entry.mesh, Element::Face, "fi_"), std::vector<float>({ 9.0f }));
}

// Every vertex scalar goes to USD as a primvar of its name, the one current included; a name
// that is a standard primvar's is written as scalar_<name>.
void DocumentTests::usdWritesEachVertexScalarByName()
{
    using MeshScalars::Element;
    VCGMesh tetra;
    vcg::tri::Tetrahedron(tetra);
    Document doc;
    const int index = doc.addMesh(tetra, QStringLiteral("scalars"),
        vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX | vcg::tri::io::Mask::IOM_VERTQUALITY);
    Document::MeshEntry &entry = doc.mesh(index);
    MeshScalars::setCurrentValues(entry.mesh, Element::Vertex, { 1, 2, 3, 4 });
    MeshScalars::nameCurrent(entry, Element::Vertex, QStringLiteral("curvature"));
    MeshScalars::store(entry.mesh, Element::Vertex, "thickness", { 5, 6, 7, 8 });
    MeshScalars::store(entry.mesh, Element::Vertex, "st", { 9, 9, 9, 9 });
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("scalars.usda"));
    if (doc.saveMaskCapability(path) == 0)
        QSKIP("This build has no USD support.");
    QCOMPARE(doc.saveMesh(index, path), 0);
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString usda = QString::fromUtf8(file.readAll());
    QVERIFY2(usda.contains(QLatin1String("float[] primvars:curvature = [1, 2, 3, 4]")), qPrintable(usda));
    QVERIFY2(usda.contains(QLatin1String("float[] primvars:thickness = [5, 6, 7, 8]")), qPrintable(usda));
    QVERIFY2(usda.contains(QLatin1String("float[] primvars:scalar_st = [9, 9, 9, 9]")), qPrintable(usda));
    QVERIFY(!usda.contains(QLatin1String("primvars:scalar ")));
}

void DocumentTests::plyEdgeColorsLoadAndRoundTrip()
{
    using Mask = vcg::tri::io::Mask;

    const QString fixture =
        QStringLiteral(TEST_SOURCE_DIR "/tests/sample_mesh/EdgeColor.ply");
    Document doc;
    const int index = doc.loadMesh(fixture);
    QVERIFY2(index >= 0, "Edge-colored PLY failed to load");

    const auto verifyColors = [](const Document::MeshEntry &entry) {
        QCOMPARE(entry.mesh.VN(), 3);
        QCOMPARE(entry.mesh.EN(), 2);
        QVERIFY(entry.ioMask & Mask::IOM_VERTCOLOR);
        QVERIFY(entry.ioMask & Mask::IOM_EDGEINDEX);
        QVERIFY(entry.ioMask & Mask::IOM_EDGECOLOR);
        QVERIFY(vcg::tri::HasPerEdgeColor(entry.mesh));

        const vcg::Color4b expected[] = {
            vcg::Color4b(255, 255, 0, 255),
            vcg::Color4b(0, 255, 255, 255)
        };
        for (int i = 0; i < entry.mesh.EN(); ++i) {
            const vcg::Color4b actual = entry.mesh.edge[size_t(i)].cC();
            for (int channel = 0; channel < 4; ++channel)
                QCOMPARE(int(actual[channel]), int(expected[i][channel]));
        }
    };
    verifyColors(doc.mesh(index));

    const int duplicate = doc.duplicateMesh(index, QStringLiteral("Edge colors copy"));
    QVERIFY(duplicate >= 0);
    verifyColors(doc.mesh(duplicate));

    doc.clearUndoHistory();
    doc.beginUndoStep(QStringLiteral("Change edge color"));
    doc.mesh(index).mesh.edge[0].C() = vcg::Color4b(1, 2, 3, 4);
    doc.markMeshGeometryChanged(index);
    doc.endUndoStep(true);
    QCOMPARE(int(doc.mesh(index).mesh.edge[0].cC()[0]), 1);
    QVERIFY(doc.undo());
    verifyColors(doc.mesh(index));
    QVERIFY(doc.redo());
    QCOMPARE(int(doc.mesh(index).mesh.edge[0].cC()[0]), 1);
    QVERIFY(doc.undo());
    verifyColors(doc.mesh(index));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const bool binary : { false, true }) {
        const QString outputPath = dir.filePath(
            binary ? QStringLiteral("edge_colors_binary.ply")
                   : QStringLiteral("edge_colors_ascii.ply"));
        MeshIOSaveOptions options;
        options.binary = binary;
        options.mask = Mask::IOM_VERTCOORD
            | Mask::IOM_VERTCOLOR
            | Mask::IOM_EDGEINDEX
            | Mask::IOM_EDGECOLOR;
        QCOMPARE(doc.saveMesh(index, outputPath, options), 0);

        Document reloaded;
        const int reloadedIndex = reloaded.loadMesh(outputPath);
        QVERIFY2(reloadedIndex >= 0, qPrintable(outputPath));
        verifyColors(reloaded.mesh(reloadedIndex));
    }
}

void DocumentTests::plyWithLongPerVertexListLoads()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("listprop.ply"));

    constexpr int kVertices = 4;
    // 200 > 512/4, so the old one-shot skip overran by 288 bytes.
    constexpr int kListLength = 200;

    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray header =
            "ply\n"
            "format binary_little_endian 1.0\n"
            "element vertex 4\n"
            "property float32 x\n"
            "property float32 y\n"
            "property float32 z\n"
            "property uint8 red\n"
            "property uint8 green\n"
            "property uint8 blue\n"
            "property list uint8 uint32 view_indices\n"
            "end_header\n";
        file.write(header);

        QByteArray body;
        QDataStream out(&body, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out.setFloatingPointPrecision(QDataStream::SinglePrecision);
        for (int i = 0; i < kVertices; ++i) {
            out << float(i) << float(2 * i) << float(3 * i);
            out << quint8(10 * i) << quint8(20 * i) << quint8(30 * i);
            out << quint8(kListLength);
            for (int k = 0; k < kListLength; ++k)
                out << quint32(k);
        }
        file.write(body);
        file.close();
    }

    Document doc;
    const int index = doc.loadMesh(path);
    QVERIFY2(index >= 0, "PLY with a long per-vertex list property failed to load");
    QCOMPARE(doc.meshCount(), 1);

    // Positions must survive intact: a mis-sized skip desynchronizes the stream and
    // every later vertex decodes from the wrong offset.
    const VCGMesh &mesh = doc.mesh(index).mesh;
    QCOMPARE(mesh.VN(), kVertices);
    for (int i = 0; i < kVertices; ++i) {
        QCOMPARE(mesh.vert[i].cP().X(), float(i));
        QCOMPARE(mesh.vert[i].cP().Y(), float(2 * i));
        QCOMPARE(mesh.vert[i].cP().Z(), float(3 * i));
    }
}

// RealityScan, among others, writes the vertex color as float red/green/blue in [0,1] rather
// than uchar; the reader once matched only uchar and dropped the color without a word.
void DocumentTests::plyFloatVertexColorsLoad()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("floatcolor.ply"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("ply\n"
                   "format ascii 1.0\n"
                   "element vertex 3\n"
                   "property float x\n"
                   "property float y\n"
                   "property float z\n"
                   "property float red\n"
                   "property float green\n"
                   "property float blue\n"
                   "element face 1\n"
                   "property list uchar int vertex_indices\n"
                   "end_header\n"
                   "0 0 0 0 0.2 1\n"
                   "1 0 0 0.8023533 0.5 0.99999994\n"
                   "0 1 0 -0.1 1.5 0.0039215689\n"
                   "3 0 1 2\n");
    }

    Document doc;
    const int index = doc.loadMesh(path);
    QVERIFY(index >= 0);
    const Document::MeshEntry &entry = doc.mesh(index);
    QVERIFY(entry.ioMask & vcg::tri::io::Mask::IOM_VERTCOLOR);
    // Rounded, so c/255 reads back as c; out of range is clamped; no alpha means opaque.
    const vcg::Color4b expected[] = { vcg::Color4b(0, 51, 255, 255), vcg::Color4b(205, 128, 255, 255),
                                      vcg::Color4b(0, 255, 1, 255) };
    for (int i = 0; i < 3; ++i) {
        for (int channel = 0; channel < 4; ++channel)
            QCOMPARE(int(entry.mesh.vert[i].cC()[channel]), int(expected[i][channel]));
    }
}

void DocumentTests::trueFormRoundTripsObjAndStl()
{
    Document probe;
    const QString trueFormId = QStringLiteral("meshlab2.io.trueform");
    if (!probe.openDialogFilter().contains(QStringLiteral("TrueForm")))
        QSKIP("TrueForm I/O plugin is not available in this build.");

    // A quad split into two triangles: 4 shared vertices, 2 faces.
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(2.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0.0f, 3.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(2.0f, 3.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(1), size_t(3), size_t(2));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX;

    // setPreferredImportPluginForExtension persists to QSettings, so it is process-wide
    // and outlives this test — it would otherwise redirect every later .obj/.stl load and
    // save, here and in the user's own application. Capture and restore.
    const QString previousObj = probe.preferredImportPluginForExtension(QStringLiteral("obj"));
    const QString previousStl = probe.preferredImportPluginForExtension(QStringLiteral("stl"));
    struct PreferenceRestorer {
        Document *doc;
        QString obj;
        QString stl;
        ~PreferenceRestorer()
        {
            doc->setPreferredImportPluginForExtension(QStringLiteral("obj"), obj);
            doc->setPreferredImportPluginForExtension(QStringLiteral("stl"), stl);
        }
    } restorer{ &probe, previousObj, previousStl };

    for (const QString &ext : { QStringLiteral("obj"), QStringLiteral("stl") }) {
        Document source;
        const int meshIndex = source.addMesh(mesh, QStringLiteral("quad"), options.mask);
        QVERIFY(meshIndex >= 0);
        source.setPreferredImportPluginForExtension(ext, trueFormId);

        const QString path = dir.filePath(QStringLiteral("roundtrip.") + ext);
        QCOMPARE(source.saveMesh(meshIndex, path, options), 0);
        QVERIFY2(QFileInfo(path).size() > 0, qPrintable(ext));

        Document loaded;
        loaded.setPreferredImportPluginForExtension(ext, trueFormId);
        QCOMPARE(loaded.loadMesh(path), 0);
        QCOMPARE(loaded.meshCount(), 1);

        const VCGMesh &result = loaded.mesh(0).mesh;
        QCOMPARE(result.FN(), 2);
        // STL stores an unshared triangle soup; TrueForm welds it back to 4 on import.
        QVERIFY2(result.VN() == 4, qPrintable(QStringLiteral("%1: VN=%2").arg(ext).arg(result.VN())));

        vcg::Box3f box;
        for (const VCGVertex &v : result.vert)
            box.Add(v.cP());
        QVERIFY2(std::abs(box.DimX() - 2.0f) < 1e-3f, qPrintable(ext));
        QVERIFY2(std::abs(box.DimY() - 3.0f) < 1e-3f, qPrintable(ext));
    }
}

void DocumentTests::stlOpensWithDuplicateVerticesMerged()
{
    // STL stores every triangle with its own three corners, so this quad is written as six
    // vertices. Opening it merges them back to four unless the mergeDuplicateVertices load
    // option of io_vcg's STL reader says not to.
    VCGMesh quad;
    vcg::tri::Allocator<VCGMesh>::AddVertex(quad, VCGMesh::CoordType(0.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(quad, VCGMesh::CoordType(2.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(quad, VCGMesh::CoordType(0.0f, 3.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(quad, VCGMesh::CoordType(2.0f, 3.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddFace(quad, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(quad, size_t(1), size_t(3), size_t(2));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("quad.stl"));
    QCOMPARE(vcg::tri::io::ExporterSTL<VCGMesh>::Save(quad, path.toStdString().c_str(), true), 0);

    // vcglib's reader, which returns the soup as stored. TrueForm's merges by itself and
    // would pass the first half for the wrong reason. The choice persists in QSettings,
    // shared with the user's own application, so it is put back.
    Document probe;
    const QString previousStl = probe.preferredImportPluginForExtension(QStringLiteral("stl"));
    const auto restore = qScopeGuard([&] {
        probe.setPreferredImportPluginForExtension(QStringLiteral("stl"), previousStl);
    });
    probe.setPreferredImportPluginForExtension(QStringLiteral("stl"), QStringLiteral("io_vcg"));
    const QString merge = QStringLiteral("mergeDuplicateVertices");
    QCOMPARE(probe.loadParameters(path).size(), size_t(1));
    QCOMPARE(probe.loadParameters(path).front().id, merge);

    // By default, merged; the layer keeps the options it was read with.
    Document merged;
    QCOMPARE(merged.loadMesh(path), 0);
    QCOMPARE(merged.mesh(0).mesh.FN(), 2);
    QCOMPARE(merged.mesh(0).mesh.VN(), 4);
    QCOMPARE(merged.mesh(0).loadOptions.value(merge).toBool(), true);

    // Asked not to, the soup as stored; plain Reload repeats the options.
    Document soup;
    QCOMPARE(soup.loadMesh(path, nullptr, QString(), nullptr, { { merge, false } }), 0);
    QCOMPARE(soup.mesh(0).mesh.FN(), 2);
    QCOMPARE(soup.mesh(0).mesh.VN(), 6);
    QCOMPARE(soup.reloadMesh(0), 0);
    QCOMPARE(soup.mesh(0).mesh.VN(), 6);

    // Reload with Options reads it again with others, as one undo step that takes them back.
    const MeshFilterParameterValues on { { merge, true } };
    QCOMPARE(soup.reloadMesh(0, &on), 0);
    QCOMPARE(soup.mesh(0).mesh.VN(), 4);
    QCOMPARE(soup.mesh(0).loadOptions.value(merge).toBool(), true);
    // The history records the options that differ from the defaults, which a generated script
    // passes: none for the reload back to them, false for the load.
    const auto recorded = [&soup](const QString &kind) {
        for (const UndoTreeNodeInfo &node : soup.undoTreeInfo())
            for (const ScriptAction &action : soup.undoNodeScriptActions(node.nodeId))
                if (action.kind == kind)
                    return std::optional<QVariantMap>(action.params);
        return std::optional<QVariantMap>();
    };
    QVERIFY(recorded(QStringLiteral("load_mesh")) == (QVariantMap { { merge, false } }));
    QVERIFY(recorded(QStringLiteral("reload_mesh")) == QVariantMap());
    QVERIFY(soup.undo());
    QCOMPARE(soup.mesh(0).mesh.VN(), 6);
    QCOMPARE(soup.mesh(0).loadOptions.value(merge).toBool(), false);

    // A remembered value comes before the declared default, and a given one before both.
    Document remembering;
    remembering.setRememberedLoadOptions(QStringLiteral("io_vcg"), { { merge, false } });
    QCOMPARE(remembering.loadMesh(path), 0);
    QCOMPARE(remembering.mesh(0).mesh.VN(), 6);
    QCOMPARE(remembering.loadMesh(path, nullptr, QString(), nullptr, { { merge, true } }), 0);
    QCOMPARE(remembering.mesh(1).mesh.VN(), 4);

    // An option the format does not declare, or a value that does not fit, refuses the load.
    Document refusing;
    QString error;
    QVERIFY(refusing.loadMesh(path, &error, QString(), nullptr, { { QStringLiteral("mergeVertices"), false } }) != 0);
    QVERIFY2(error.contains(merge), qPrintable(error));
    QVERIFY(refusing.loadMesh(path, &error, QString(), nullptr, { { merge, QStringLiteral("perhaps") } }) != 0);
    QCOMPARE(refusing.meshCount(), 0);
}

void DocumentTests::stlFaceColorsLoadInBothConventions()
{
    // Binary STL keeps a face color in its 16-bit attribute in two incompatible ways.
    // VisCAM/SolidView (what MeshLab writes): blue in the low bits, bit 15 set = valid.
    // Materialise Magics: "COLOR=" + the object's RGBA in the label, red in the low bits,
    // bit 15 set = no color of its own, take the object's. "MATERIAL=" is optional: a
    // Magics file without it used to load as VisCAM, red and blue swapped, and colors
    // were dropped altogether because Importer::LoadMask never asked for them.
    Document probe;
    const QString previousStl = probe.preferredImportPluginForExtension(QStringLiteral("stl"));
    const auto restore = qScopeGuard([&] {
        probe.setPreferredImportPluginForExtension(QStringLiteral("stl"), previousStl);
    });
    probe.setPreferredImportPluginForExtension(QStringLiteral("stl"), QStringLiteral("io_vcg"));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString magicsPath = dir.filePath(QStringLiteral("magics.stl"));
    {
        QFile file(magicsPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QByteArray label("COLOR=\xaa\xaa\xaa\xff", 10);
        label.append(QByteArray(80 - label.size(), '\0'));
        QDataStream out(&file);
        out.setByteOrder(QDataStream::LittleEndian);
        out.setFloatingPointPrecision(QDataStream::SinglePrecision);
        out.writeRawData(label.constData(), label.size());
        out << quint32(2);
        const quint16 attrs[2] = { 31, 0x8000 }; // pure red; the object's color
        for (int f = 0; f < 2; ++f) {
            // normal, then three corners; the second face is lifted so the two differ
            for (const float v : { 0.f, 0.f, 1.f,  0.f, 0.f, 0.f,  1.f, 0.f, 0.f,  0.f, 1.f, float(f) })
                out << v;
            out << attrs[f];
        }
    }
    Document magics;
    QCOMPARE(magics.loadMesh(magicsPath), 0);
    QVERIFY(magics.mesh(0).ioMask & vcg::tri::io::Mask::IOM_FACECOLOR);
    QCOMPARE(magics.mesh(0).mesh.face[0].C(), vcg::Color4b(248, 0, 0, 255));
    QCOMPARE(magics.mesh(0).mesh.face[1].C(), vcg::Color4b(170, 170, 170, 255));

    VCGMesh tri;
    vcg::tri::Allocator<VCGMesh>::AddVertex(tri, VCGMesh::CoordType(0.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(tri, VCGMesh::CoordType(1.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(tri, VCGMesh::CoordType(0.0f, 1.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddFace(tri, size_t(0), size_t(1), size_t(2));
    tri.face[0].C() = vcg::Color4b(248, 0, 0, 255);
    const QString viscamPath = dir.filePath(QStringLiteral("viscam.stl"));
    QCOMPARE(vcg::tri::io::ExporterSTL<VCGMesh>::Save(tri, viscamPath.toStdString().c_str(), true,
                                                       vcg::tri::io::Mask::IOM_FACECOLOR), 0);
    Document viscam;
    QCOMPARE(viscam.loadMesh(viscamPath), 0);
    QVERIFY(viscam.mesh(0).ioMask & vcg::tri::io::Mask::IOM_FACECOLOR);
    QCOMPARE(viscam.mesh(0).mesh.face[0].C(), vcg::Color4b(248, 0, 0, 255));
}

void DocumentTests::saveAndLoadEmbeddedGLBTexture()
{
    // Embedded images must remain in memory across export and import.
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0, 0, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(1, 0, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0, 1, 0));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    mesh.face.EnableWedgeTexCoord();
    mesh.textures.push_back("embedded.png");
    for (int corner = 0; corner < 3; ++corner)
        mesh.face[0].WT(corner).N() = 0;

    Document source;
    const int meshIndex = source.addMesh(
        mesh, QStringLiteral("textured"), vcg::tri::io::Mask::IOM_WEDGTEXCOORD);
    QImage image(2, 1, QImage::Format_RGBA8888);
    image.setPixelColor(0, 0, Qt::red);
    image.setPixelColor(1, 0, Qt::green);
    MeshIOTextureAsset asset;
    asset.name = QStringLiteral("embedded.png");
    asset.image = image;
    source.mesh(meshIndex).textureAssets = { asset };
    source.mesh(meshIndex).materialSet.entries.resize(1);
    source.mesh(meshIndex).materialSet.entries[0].baseColorTexture.fileName = asset.name;
    source.mesh(meshIndex).materialSet.entries[0].baseColorTexture.assetIndex = 0;

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("embedded.glb"));
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
        | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_WEDGTEXCOORD;
    options.embedTextures = true;
    QCOMPARE(source.saveMesh(meshIndex, path, options), 0);

    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    const MeshIOTextureAsset *loadedAsset = Document::meshTextureAsset(loaded.mesh(0), 0);
    QVERIFY(loadedAsset);
    QCOMPARE(loadedAsset->image.size(), QSize(2, 1));
    QCOMPARE(loadedAsset->image.pixelColor(0, 0), QColor(Qt::red));
    QCOMPARE(loadedAsset->image.pixelColor(1, 0), QColor(Qt::green));
}

// A Draco-compressed glb of a 20 x 20 grid with normals and per-corner UVs equal to the position,
// at compression levels 0, 7 and 10, reads back with every face, every vertex on the grid and
// every corner's UV matching its position, within Draco's quantization. Every save used to crash
// inside Draco's attribute encoders: the Draco mesh was given no point count, so they read and
// wrote through empty buffers.
void DocumentTests::saveAndLoadDracoGLB()
{
    const int n = 20;
    VCGMesh mesh;
    vcg::tri::Grid<VCGMesh>(mesh, n + 1, n + 1, 1.0f, 1.0f);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFace(mesh);
    mesh.face.EnableWedgeTexCoord();
    for (VCGFace &f : mesh.face)
        for (int corner = 0; corner < 3; ++corner) {
            f.WT(corner).U() = f.cP(corner).X();
            f.WT(corner).V() = f.cP(corner).Y();
            f.WT(corner).N() = 0;
        }
    const int faces = mesh.FN();
    Document source;
    const int meshIndex = source.addMesh(mesh, QStringLiteral("grid"),
                                         vcg::tri::io::Mask::IOM_VERTNORMAL | vcg::tri::io::Mask::IOM_WEDGTEXCOORD);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (int level : { 0, 7, 10 }) {
        const QString path = dir.filePath(QStringLiteral("draco%1.glb").arg(level));
        MeshIOSaveOptions options;
        options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX
            | vcg::tri::io::Mask::IOM_VERTNORMAL | vcg::tri::io::Mask::IOM_WEDGTEXCOORD;
        options.dracoCompression = true;
        options.dracoCompressionLevel = level;
        QCOMPARE(source.saveMesh(meshIndex, path, options), 0);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        if (!file.readAll().contains("KHR_draco_mesh_compression"))
            QSKIP("This build saves glTF without Draco.");

        Document loaded;
        QCOMPARE(loaded.loadMesh(path), 0);
        const VCGMesh &m = loaded.mesh(0).mesh;
        QCOMPARE(m.FN(), faces);
        QCOMPARE(m.VN(), (n + 1) * (n + 1)); // corners sharing vertex and UV stay one vertex
        QVERIFY(m.face.IsWedgeTexCoordEnabled());
        // Draco quantizes positions to 14 bits and UVs to 12 over their ranges: a 1/20 grid is
        // far coarser than either.
        const float tolerance = 1e-3f;
        for (const VCGFace &f : m.face)
            for (int corner = 0; corner < 3; ++corner) {
                const vcg::Point3f &p = f.cV(corner)->cP();
                QVERIFY(std::abs(p.X() * n - std::round(p.X() * n)) < tolerance * n);
                QVERIFY(std::abs(p.Y() * n - std::round(p.Y() * n)) < tolerance * n);
                QVERIFY(std::abs(p.Z()) < tolerance);
                QVERIFY(std::abs(f.cWT(corner).U() - p.X()) < tolerance);
                QVERIFY(std::abs(f.cWT(corner).V() - p.Y()) < tolerance);
            }
    }
}

// A grid of quads (two triangles each, the diagonal faux) with one triangle deleted, compacted,
// saved as polygons. The surviving half kept its faux diagonal, now on a border: OBJ, OFF and PLY
// wrote it as a quad with a repeated corner, OFF and PLY under a face count one short, and OBJ
// and OFF lost faces reading it back (48 became 46 and 44 on a 5 x 5 grid).
void DocumentTests::polygonExportKeepsAQuadWithItsOtherHalfDeleted()
{
    VCGMesh mesh;
    vcg::tri::Grid<VCGMesh>(mesh, 6, 6, 1.0f, 1.0f);
    vcg::tri::Allocator<VCGMesh>::DeleteFace(mesh, mesh.face[3]);
    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(mesh);
    const int faces = mesh.FN();
    Document source;
    const int index = source.addMesh(mesh, QStringLiteral("quads"), vcg::tri::io::Mask::IOM_BITPOLYGONAL);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const QString ext : { QStringLiteral("obj"), QStringLiteral("off"), QStringLiteral("ply") }) {
        const QString path = dir.filePath(QStringLiteral("quads.") + ext);
        MeshIOSaveOptions options;
        options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX
            | vcg::tri::io::Mask::IOM_BITPOLYGONAL;
        options.binary = false;
        QCOMPARE(source.saveMesh(index, path, options), 0);
        Document loaded;
        QCOMPARE(loaded.loadMesh(path), 0);
        QVERIFY2(loaded.mesh(0).mesh.FN() == faces,
                 qPrintable(QStringLiteral("%1: %2 faces read back of %3").arg(ext).arg(loaded.mesh(0).mesh.FN()).arg(faces)));
    }
}

// A mask asking for texture coordinates a mesh does not have: the glTF writer read the
// unallocated per-wedge coordinates and crashed. Document::saveMesh now drops those bits.
void DocumentTests::savingIgnoresTextureCoordinatesTheMeshLacks()
{
    VCGMesh mesh;
    vcg::tri::Grid<VCGMesh>(mesh, 3, 3, 1.0f, 1.0f);
    QVERIFY(!mesh.face.IsWedgeTexCoordEnabled());
    Document source;
    const int index = source.addMesh(mesh, QStringLiteral("plain"), 0);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("plain.glb"));
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_WEDGTEXCOORD | vcg::tri::io::Mask::IOM_VERTTEXCOORD;
    QCOMPARE(source.saveMesh(index, path, options), 0);
    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    QCOMPARE(loaded.mesh(0).mesh.FN(), 8);
    QCOMPARE(loaded.mesh(0).mesh.VN(), 9); // not one vertex per face corner
}

// The glTF writer saves a polyline as a LINES primitive, which the reader used to skip, so the
// file it had just written could not be opened ("no supported geometry").
void DocumentTests::gltfPolylineRoundTrips()
{
    VCGMesh mesh;
    for (int i = 0; i < 10; ++i)
        vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(float(i), float(i % 2), 0));
    for (int i = 0; i + 1 < 10; ++i)
        vcg::tri::Allocator<VCGMesh>::AddEdge(mesh, size_t(i), size_t(i + 1));
    Document source;
    const int index = source.addMesh(mesh, QStringLiteral("polyline"), vcg::tri::io::Mask::IOM_EDGEINDEX);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("polyline.glb"));
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_EDGEINDEX;
    QCOMPARE(source.saveMesh(index, path, options), 0);
    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    QCOMPARE(loaded.mesh(0).mesh.EN(), 9);
    QCOMPARE(loaded.mesh(0).mesh.VN(), 10); // not two vertices per edge
    QVERIFY(loaded.mesh(0).ioMask & vcg::tri::io::Mask::IOM_EDGEINDEX);
}

// glTF is Y-up by definition: read as it is by default, turned Z-up only when asked.
void DocumentTests::gltfKeepsItsFrameUnlessAskedToRotate()
{
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0, 0, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(1, 0, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0, 2, 0));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    Document source;
    source.addMesh(mesh, QStringLiteral("triangle"), vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("triangle.glb"));
    QCOMPARE(source.saveMesh(0, path), 0);

    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    QVERIFY((loaded.mesh(0).mesh.vert[2].cP() - vcg::Point3f(0, 2, 0)).Norm() < 1e-6f);
    QCOMPARE(loaded.mesh(0).loadOptions.value(QString::fromLatin1(UpAxisOption::kId)).toBool(), false);
    QCOMPARE(loaded.loadMesh(path, nullptr, QString(), nullptr,
                 { { QString::fromLatin1(UpAxisOption::kId), true } }), 0);
    QVERIFY((loaded.mesh(1).mesh.vert[2].cP() - vcg::Point3f(0, 0, 2)).Norm() < 1e-6f);
}

namespace {
// The unit normal of a triangle, from its winding.
vcg::Point3f windingNormal(const VCGFace &f)
{
    return ((f.cP(1) - f.cP(0)) ^ (f.cP(2) - f.cP(0))).Normalize();
}
}

// A quad and two triangles, the quad bound by a GeomSubset to a material whose diffuse color is
// a texture, the triangles to one whose diffuse color is red. The quad must come back as two
// triangles sharing a faux diagonal, with the texture as its slot and faceVarying st per
// corner; the triangles with no slot and the material's color as face color.
void DocumentTests::usdReadsPolygonsSubsetsAndTextures()
{
    Document doc;
    const QString path = QStringLiteral(TEST_SOURCE_DIR "/tests/data/usd/two_materials.usda");
    if (doc.saveMaskCapability(path) == 0)
        QSKIP("This build has no USD support.");
    QCOMPARE(doc.loadMesh(path), 0);
    const Document::MeshEntry &entry = doc.mesh(0);
    QCOMPARE(entry.mesh.VN(), 6);
    QCOMPARE(entry.mesh.FN(), 4);
    QVERIFY(entry.ioMask & vcg::tri::io::Mask::IOM_BITPOLYGONAL);
    QVERIFY(entry.ioMask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD);
    QVERIFY(entry.ioMask & vcg::tri::io::Mask::IOM_FACECOLOR);
    QCOMPARE(entry.polygonFaceCount, 3);
    QCOMPARE(doc.unit(), LengthUnit::Millimeter);

    QCOMPARE(int(entry.materialSet.entries.size()), 1);
    QCOMPARE(entry.textureFilePaths.size(), 1);
    QVERIFY(entry.textureFilePaths.first().endsWith(QStringLiteral("checker.png")));
    QCOMPARE(entry.materialSet.entries[0].roughnessFactor, 0.5f);

    int quadTriangles = 0, fauxEdges = 0;
    for (const VCGFace &f : entry.mesh.face) {
        QVERIFY(windingNormal(f).Z() > 0.99f);
        if (f.cWT(0).N() == 0) {
            ++quadTriangles;
            // The quad's st equals its x and y, corner by corner.
            for (int k = 0; k < 3; ++k) {
                QCOMPARE(f.cWT(k).U(), f.cP(k).X());
                QCOMPARE(f.cWT(k).V(), f.cP(k).Y());
                fauxEdges += f.IsF(k) ? 1 : 0;
            }
        } else {
            QCOMPARE(f.cWT(0).N(), -1);
            QCOMPARE(f.cC(), vcg::Color4b(255, 0, 0, 255));
            QVERIFY(!f.IsF(0) && !f.IsF(1) && !f.IsF(2));
        }
    }
    QCOMPARE(quadTriangles, 2);
    QCOMPARE(fauxEdges, 2);
}

// A Y-up stage keeps its frame unless the Rotate Y-up to Z-up load option asks, a leftHanded
// mesh keeps the front its winding names, a stage with no metersPerUnit is in centimeters by
// the specification, an invisible prim is not read, and the log says all of it.
void DocumentTests::usdReadsYUpLeftHandedAndUnauthoredUnit()
{
    Document doc;
    const QString path = QStringLiteral(TEST_SOURCE_DIR "/tests/data/usd/y_up_left_handed.usda");
    if (doc.saveMaskCapability(path) == 0)
        QSKIP("This build has no USD support.");
    const auto logged = [&doc](const QString &text) {
        return std::any_of(doc.logMessages().begin(), doc.logMessages().end(),
            [&text](const Document::LogEntry &e) { return e.message.contains(text); });
    };
    const auto hasVertex = [](const VCGMesh &mesh, const vcg::Point3f &p) {
        return std::any_of(mesh.vert.begin(), mesh.vert.end(),
            [&p](const VCGVertex &v) { return (v.cP() - p).Norm() < 1e-6f; });
    };

    // As the file has it: (0, 2, 0) is the top, and the left-handed triangle faces +Z.
    QCOMPARE(doc.loadMesh(path), 0);
    const VCGMesh &kept = doc.mesh(0).mesh;
    QCOMPARE(kept.VN(), 3);
    QCOMPARE(kept.FN(), 1);
    QCOMPARE(doc.unit(), LengthUnit::Centimeter);
    QVERIFY(hasVertex(kept, vcg::Point3f(0, 2, 0)));
    for (const VCGVertex &v : kept.vert)
        QCOMPARE(v.cC(), vcg::Color4b(0, 255, 0, 255));
    QVERIFY(windingNormal(kept.face[0]).Z() > 0.99f);
    QVERIFY(logged(QStringLiteral("its coordinates are kept as they are")));
    QVERIFY(logged(QStringLiteral("no metersPerUnit")));
    QVERIFY(logged(QStringLiteral("skipped 1 invisible prim")));

    // Asked to, turned Z-up: the top is (0, 0, 2) and the front -Y; the log says so.
    QCOMPARE(doc.loadMesh(path, nullptr, QString(), nullptr,
                 { { QString::fromLatin1(UpAxisOption::kId), true } }), 0);
    const VCGMesh &rotated = doc.mesh(1).mesh;
    QVERIFY(hasVertex(rotated, vcg::Point3f(0, 0, 2)));
    QVERIFY(windingNormal(rotated.face[0]).Y() < -0.99f);
    QVERIFY(logged(QStringLiteral("rotated by +90 degrees about X to Z-up")));
}

// A triangle in another file, referenced twice: once translated by 10 in x, once mirrored
// in x as an instance. The mirror reverses the winding, so the importer reverses it back:
// both triangles face +Z, as their authored normals do.
void DocumentTests::usdReadsReferencesAndMirroredInstances()
{
    Document doc;
    const QString path = QStringLiteral(TEST_SOURCE_DIR "/tests/data/usd/instanced.usda");
    if (doc.saveMaskCapability(path) == 0)
        QSKIP("This build has no USD support.");
    QCOMPARE(doc.loadMesh(path), 0);
    const VCGMesh &mesh = doc.mesh(0).mesh;
    QCOMPARE(mesh.VN(), 6);
    QCOMPARE(mesh.FN(), 2);
    QCOMPARE(doc.unit(), LengthUnit::Meter);
    vcg::Box3f translated, mirrored;
    for (const VCGFace &f : mesh.face) {
        QVERIFY(windingNormal(f).Z() > 0.99f);
        for (int k = 0; k < 3; ++k) {
            QVERIFY(f.cV(k)->cN().Z() > 0.99f);
            (f.cP(0).X() > 0 ? translated : mirrored).Add(f.cP(k));
        }
    }
    QCOMPARE(translated.min.X(), 11.0f);
    QCOMPARE(translated.max.X(), 12.0f);
    QCOMPARE(mirrored.min.X(), -2.0f);
    QCOMPARE(mirrored.max.X(), -1.0f);
}

// A layer written as .usda, .usdc and .usdz and read back: a quad kept as one polygon and
// bound to a material whose base color is an image with no file, a triangle with no material,
// face colors, per-corner texture coordinates and the document's unit. The image is written
// next to a .usda or .usdc, and packed inside a .usdz.
void DocumentTests::usdRoundTripsALayer()
{
    VCGMesh mesh;
    mesh.face.EnableWedgeTexCoord();
    for (const auto &p : { vcg::Point3f(0, 0, 0), vcg::Point3f(2, 0, 0), vcg::Point3f(2, 1, 0),
                           vcg::Point3f(0, 1, 0), vcg::Point3f(3, 0, 0) })
        vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, p);
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(2), size_t(3));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(1), size_t(4), size_t(2));
    mesh.face[0].SetF(2);
    mesh.face[1].SetF(0);
    for (VCGFace &f : mesh.face) {
        const bool quad = &f != &mesh.face[2];
        f.C() = quad ? vcg::Color4b(10, 20, 30, 255) : vcg::Color4b(200, 100, 50, 255);
        for (int k = 0; k < 3; ++k) {
            f.WT(k).U() = f.cP(k).X() / 2;
            f.WT(k).V() = f.cP(k).Y();
            f.WT(k).N() = quad ? 0 : -1;
        }
    }
    using M = vcg::tri::io::Mask;
    const int mask = M::IOM_VERTCOORD | M::IOM_FACEINDEX | M::IOM_FACECOLOR | M::IOM_WEDGTEXCOORD | M::IOM_BITPOLYGONAL;
    Document source;
    const int index = source.addMesh(mesh, QStringLiteral("strip"), mask);
    source.setUnit(LengthUnit::Millimeter);
    QImage image(2, 1, QImage::Format_RGBA8888);
    image.setPixelColor(0, 0, Qt::red);
    image.setPixelColor(1, 0, Qt::green);
    MeshIOTextureAsset asset;
    asset.name = QStringLiteral("painted.png");
    asset.image = image;
    source.mesh(index).textureAssets = { asset };
    source.mesh(index).materialSet.entries.resize(1);
    source.mesh(index).materialSet.entries[0].name = QStringLiteral("Painted");
    source.mesh(index).materialSet.entries[0].baseColorTexture.fileName = asset.name;
    source.mesh(index).materialSet.entries[0].baseColorTexture.assetIndex = 0;
    source.mesh(index).materialSet.entries[0].roughnessFactor = 0.3f;

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    if (source.saveMaskCapability(dir.filePath(QStringLiteral("t.usda"))) == 0)
        QSKIP("This build has no USD support.");
    for (const QString suffix : { QStringLiteral("usda"), QStringLiteral("usdc"), QStringLiteral("usdz") }) {
        const QString path = dir.filePath(QStringLiteral("strip.") + suffix);
        MeshIOSaveOptions options;
        options.mask = mask;
        QCOMPARE(source.saveMesh(index, path, options), 0);

        Document loaded;
        QCOMPARE(loaded.loadMesh(path), 0);
        const Document::MeshEntry &entry = loaded.mesh(0);
        QCOMPARE(entry.mesh.VN(), 5);
        QCOMPARE(entry.mesh.FN(), 3);
        QCOMPARE(entry.polygonFaceCount, 2);
        QCOMPARE(loaded.unit(), LengthUnit::Millimeter);
        // Written Y-up, as MeshLab's view shows it, and read back as it is.
        QVERIFY(std::any_of(loaded.logMessages().begin(), loaded.logMessages().end(), [](const Document::LogEntry &e) {
            return e.message.contains(QStringLiteral("Y-up; its coordinates are kept"));
        }));
        QCOMPARE(int(entry.materialSet.entries.size()), 1);
        QCOMPARE(entry.materialSet.entries[0].name, QStringLiteral("Painted"));
        QCOMPARE(entry.materialSet.entries[0].roughnessFactor, 0.3f);
        int quadTriangles = 0;
        for (const VCGFace &f : entry.mesh.face) {
            const bool quad = f.cWT(0).N() == 0;
            quadTriangles += quad ? 1 : 0;
            QCOMPARE(f.cC(), quad ? vcg::Color4b(10, 20, 30, 255) : vcg::Color4b(200, 100, 50, 255));
            for (int k = 0; k < 3; ++k) {
                QCOMPARE(f.cWT(k).U(), f.cP(k).X() / 2);
                QCOMPARE(f.cWT(k).V(), f.cP(k).Y());
            }
        }
        QCOMPARE(quadTriangles, 2);

        QImage back;
        if (suffix == QLatin1String("usdz")) {
            const MeshIOTextureAsset *packed = Document::meshTextureAsset(entry, 0);
            QVERIFY(packed && packed->hasImage());
            back = packed->image;
        } else {
            QCOMPARE(entry.textureFilePaths.size(), 1);
            QVERIFY(QFileInfo(entry.textureFilePaths.first()).absolutePath() == QFileInfo(path).absolutePath());
            back.load(entry.textureFilePaths.first());
        }
        QCOMPARE(back.size(), QSize(2, 1));
        QCOMPARE(back.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(back.pixelColor(1, 0), QColor(Qt::green));
    }
}

// A save with no mask -- a project save, Python's save_current_mesh -- writes what the layer
// holds, as the Save dialog proposes. Each exporter used to take it as "everything the format
// can hold": a layer of face colors came back with white vertex colors and a zero scalar too,
// and in USD the vertex colors displaced the face colors.
void DocumentTests::savingWithoutAMaskWritesWhatTheLayerHolds()
{
    VCGMesh mesh;
    for (const auto &p : { vcg::Point3f(0, 0, 0), vcg::Point3f(1, 0, 0), vcg::Point3f(0, 1, 0), vcg::Point3f(1, 1, 0) })
        vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, p);
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(1), size_t(3), size_t(2));
    mesh.face[0].C() = vcg::Color4b(255, 0, 0, 255);
    mesh.face[1].C() = vcg::Color4b(0, 0, 255, 255);
    using M = vcg::tri::io::Mask;
    Document source;
    const int index = source.addMesh(mesh, QStringLiteral("colored"), M::IOM_VERTCOORD | M::IOM_FACEINDEX | M::IOM_FACECOLOR);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const QString name : { QStringLiteral("colored.ply"), QStringLiteral("colored.usda") }) {
        const QString path = dir.filePath(name);
        if (source.saveMaskCapability(path) == 0)
            continue;
        QCOMPARE(source.saveMesh(index, path), 0);
        Document loaded;
        QCOMPARE(loaded.loadMesh(path), 0);
        const Document::MeshEntry &entry = loaded.mesh(0);
        QVERIFY2(entry.ioMask & M::IOM_FACECOLOR, qPrintable(name));
        QVERIFY2(!(entry.ioMask & (M::IOM_VERTCOLOR | M::IOM_VERTQUALITY)), qPrintable(name));
        QCOMPARE(entry.mesh.face[0].cC(), vcg::Color4b(255, 0, 0, 255));
        QCOMPARE(entry.mesh.face[1].cC(), vcg::Color4b(0, 0, 255, 255));
    }
}

// Points of one color: the E57 writer declared each channel's limits as the data's own range,
// which collapsed to a single value, and libE57Format refused to write it.
void DocumentTests::e57SavesAConstantColor()
{
    VCGMesh mesh;
    for (int i = 0; i < 5; ++i)
        vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(float(i), 0, 0))->C() = vcg::Color4b::White;
    Document source;
    const int index = source.addMesh(mesh, QStringLiteral("white"), vcg::tri::io::Mask::IOM_VERTCOLOR);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("white.e57"));
    if (source.saveMaskCapability(path) == 0)
        QSKIP("This build has no E57 support.");
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_VERTCOLOR;
    QCOMPARE(source.saveMesh(index, path, options), 0);
    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    QCOMPARE(loaded.mesh(0).mesh.VN(), 5);
}

// Colors, normals and intensity (vertex quality) written to E57 come back, with the load mask
// saying so: the reader used to read positions only and report a mask of 0.
void DocumentTests::e57RoundTripsPointAttributes()
{
    VCGMesh mesh;
    for (int i = 0; i < 5; ++i) {
        auto v = vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(float(i), 1, 2));
        v->C() = vcg::Color4b(50 * i, 255 - 50 * i, 7, 255);
        v->N() = vcg::Point3f(0, i % 2, 1 - i % 2);
        v->Q() = 0.25f * i;
    }
    Document source;
    const int index = source.addMesh(mesh, QStringLiteral("attributes"),
        vcg::tri::io::Mask::IOM_VERTCOLOR | vcg::tri::io::Mask::IOM_VERTNORMAL | vcg::tri::io::Mask::IOM_VERTQUALITY);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("attributes.e57"));
    if (source.saveMaskCapability(path) == 0)
        QSKIP("This build has no E57 support.");
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_VERTCOLOR
        | vcg::tri::io::Mask::IOM_VERTNORMAL | vcg::tri::io::Mask::IOM_VERTQUALITY;
    QCOMPARE(source.saveMesh(index, path, options), 0);
    Document loaded;
    QCOMPARE(loaded.loadMesh(path), 0);
    const auto &entry = loaded.mesh(0);
    QCOMPARE(entry.mesh.VN(), 5);
    QCOMPARE(entry.ioMask & options.mask, options.mask);
    for (int i = 0; i < 5; ++i) {
        const VCGVertex &v = entry.mesh.vert[size_t(i)];
        QCOMPARE(v.cP(), mesh.vert[size_t(i)].cP());
        QCOMPARE(v.cC(), mesh.vert[size_t(i)].cC());
        QCOMPARE(v.cN(), mesh.vert[size_t(i)].cN());
        QCOMPARE(v.cQ(), mesh.vert[size_t(i)].cQ());
    }
    QCOMPARE(MeshScalars::currentName(entry, MeshScalars::Element::Vertex), QStringLiteral("intensity"));

    // The scalar called intensity is written as intensity, whichever scalar is current; values
    // that do not reach down to 0 included.
    Document::MeshEntry &edited = source.mesh(index);
    MeshScalars::nameCurrent(edited, MeshScalars::Element::Vertex, QStringLiteral("curvature"));
    MeshScalars::store(edited.mesh, MeshScalars::Element::Vertex, "intensity", { 10, 20, 30, 40, 50 });
    const QString byName = dir.filePath(QStringLiteral("by_name.e57"));
    QCOMPARE(source.saveMesh(index, byName, options), 0);
    Document reloaded;
    QCOMPARE(reloaded.loadMesh(byName), 0);
    QCOMPARE(MeshScalars::currentValues(reloaded.mesh(0).mesh, MeshScalars::Element::Vertex),
             std::vector<float>({ 10, 20, 30, 40, 50 }));
}

// A posed scan with one pinhole photo, itself posed relative to the scan (tilted 30 degrees
// about x, 1 m up): opening the file adds the photo as a raster whose camera sends file points
// to the pixels the E57 pinhole model gives, under the convention measured on a Leica file,
// p_cam = R_image (R_scan^T (p - t_scan) - t_image), +z forward, rows from the top.
void DocumentTests::e57PinholeImagesBecomeRasters()
{
#if !__has_include(<E57SimpleWriter.h>)
    QSKIP("This build has no E57 support.");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("photo.e57"));
    const double half = std::sqrt(0.5), c15 = std::cos(M_PI / 12), s15 = std::sin(M_PI / 12);
    const int width = 64, height = 48;
    const double focal = 0.01, pixel = 0.0001, cx = 31.5, cy = 23.5;
    {
        e57::Writer writer(path.toStdString(), e57::WriterOptions{});
        e57::Data3D scan;
        scan.guid = "scan";
        scan.pointCount = 3;
        scan.pointFields.cartesianXField = scan.pointFields.cartesianYField = scan.pointFields.cartesianZField = true;
        scan.pose.rotation = { half, 0, 0, half };
        scan.pose.translation = { 5, 0, 0 };
        double x[3] = { 0, 1, 2 }, y[3] = { 0, 1, 0 }, z[3] = { 0, 0, 1 };
        e57::Data3DPointsDouble points;
        points.cartesianX = x;
        points.cartesianY = y;
        points.cartesianZ = z;
        writer.WriteData3DData(scan, points);

        QImage image(width, height, QImage::Format_RGB32);
        image.fill(Qt::red);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        QVERIFY(image.save(&buffer, "JPG"));
        e57::Image2D photo;
        photo.guid = "photo";
        photo.name = "photo";
        photo.associatedData3DGuid = "scan";
        photo.pose.rotation = { c15, s15, 0, 0 };
        photo.pose.translation = { 0, 0, 1 };
        photo.pinholeRepresentation.jpegImageSize = jpeg.size();
        photo.pinholeRepresentation.imageWidth = width;
        photo.pinholeRepresentation.imageHeight = height;
        photo.pinholeRepresentation.focalLength = focal;
        photo.pinholeRepresentation.pixelWidth = photo.pinholeRepresentation.pixelHeight = pixel;
        photo.pinholeRepresentation.principalPointX = cx;
        photo.pinholeRepresentation.principalPointY = cy;
        const int64_t index = writer.NewImage2D(photo);
        writer.WriteImage2DData(index, e57::ImageJPEG, e57::ProjectionPinhole, jpeg.data(), 0, jpeg.size());
        writer.Close();
    }

    Document document;
    QCOMPARE(document.loadMesh(path), 0);
    QCOMPARE(document.rasterCount(), 1);
    const Document::RasterEntry &raster = document.raster(0);
    QCOMPARE(raster.name, QStringLiteral("photo"));
    QVERIFY(raster.currentPlane() && raster.currentPlane()->image.size() == QSize(width, height));

    // The E57 pixel of a file point, by the convention above.
    const vcg::Quaterniond scanRotation(half, 0, 0, half), photoRotation(c15, s15, 0, 0);
    auto e57Pixel = [&](const vcg::Point3d &p) {
        vcg::Quaterniond inverse = scanRotation;
        inverse.Invert();
        const vcg::Point3d cam = photoRotation.Rotate(inverse.Rotate(p - vcg::Point3d(5, 0, 0)) - vcg::Point3d(0, 0, 1));
        return vcg::Point2d(cx + focal / pixel * cam[0] / cam[2], cy + focal / pixel * cam[1] / cam[2]);
    };
    const CameraShot::VcgShot shot = raster.shot.toVcgShot();
    for (const vcg::Point3d &p : { vcg::Point3d(3, 0, 4.46), vcg::Point3d(2.8, 0.3, 4.2), vcg::Point3d(3.3, -0.2, 4.9) }) {
        const vcg::Point2d expected = e57Pixel(p);
        QVERIFY2(expected[0] > 0 && expected[0] < width && expected[1] > 0 && expected[1] < height, "test point out of view");
        const vcg::Point2f vcgPixel = shot.Project(vcg::Point3f::Construct(p));
        // vcg puts pixel centres at k + 0.5 and counts rows from the bottom.
        QVERIFY(std::abs((vcgPixel[0] - 0.5) - expected[0]) < 1e-3);
        QVERIFY(std::abs((height - vcgPixel[1] - 0.5) - expected[1]) < 1e-3);
    }
#endif
}

// Two panoramas of solid color blocks: a full sphere turned 30 degrees about z, and a 45-degree
// band whose frame is also pitched 10 degrees down about its x axis, as a Leica file has its
// bands. Opening the file resamples each into pinhole views; the centre of every block, as the
// mapping measured on real files places it, must land on that block's color in a view that
// sees it. The mapping: azimuth theta (from the image's x, about the scanner's up) and
// elevation give col = W/2 - (theta - 90 deg) / pixelWidth and row = H/2 - (elevation -
// pitch of the image's +y) / pixelHeight.
void DocumentTests::e57PanoramasBecomePinholeViews()
{
#if !__has_include(<E57SimpleWriter.h>)
    QSKIP("This build has no E57 support.");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("panoramas.e57"));
    const int block = 8, blocksX = 16;
    auto blockColor = [](int bx, int by) { return qRgb(15 * bx, 60 + 40 * by, 255 - 15 * bx); };
    struct Panorama {
        const char *guid;
        int blocksY;
        double bandDegrees;
        e57::Quaternion rotation;
        bool expectViews = true;
    };
    const double pitch = -10 * M_PI / 180;
    const Panorama panoramas[] = {
        { "sphere", 8, 180, { std::cos(M_PI / 12), 0, 0, std::sin(M_PI / 12) } },
        // Turned 30 degrees about z, then pitched about the turned x: q = q_z * q_x
        { "band", 4, 45, { std::cos(M_PI / 12) * std::cos(pitch / 2), std::cos(M_PI / 12) * std::sin(pitch / 2),
                            std::sin(M_PI / 12) * std::sin(pitch / 2), std::sin(M_PI / 12) * std::cos(pitch / 2) } },
        // A small band with uneven angular sampling exceeds the output budget.
        { "over-budget band", 4, 4, { 1, 0, 0, 0 }, false },
    };
    const vcg::Point3d centre(2, 3, 1);
    {
        e57::Writer writer(path.toStdString(), e57::WriterOptions{});
        e57::Data3D scan;
        scan.guid = "scan";
        scan.pointCount = 1;
        scan.pointFields.cartesianXField = scan.pointFields.cartesianYField = scan.pointFields.cartesianZField = true;
        scan.pose.translation = { centre[0], centre[1], centre[2] };
        double x = 0, y = 0, z = 0;
        e57::Data3DPointsDouble points;
        points.cartesianX = &x;
        points.cartesianY = &y;
        points.cartesianZ = &z;
        writer.WriteData3DData(scan, points);
        for (const Panorama &p : panoramas) {
            QImage image(blocksX * block, p.blocksY * block, QImage::Format_RGB32);
            for (int by = 0; by < p.blocksY; ++by)
                for (int bx = 0; bx < blocksX; ++bx)
                    for (int j = 0; j < block; ++j)
                        for (int i = 0; i < block; ++i)
                            image.setPixel(bx * block + i, by * block + j, blockColor(bx, by));
            QByteArray png;
            QBuffer buffer(&png);
            QVERIFY(image.save(&buffer, "PNG"));
            e57::Image2D header;
            header.guid = std::string(p.guid);
            header.name = std::string(p.guid);
            header.associatedData3DGuid = "scan";
            header.pose.rotation = p.rotation;
            header.pose.translation = { centre[0], centre[1], centre[2] };
            e57::SphericalRepresentation &sphere = header.sphericalRepresentation;
            sphere.pngImageSize = png.size();
            sphere.imageWidth = image.width();
            sphere.imageHeight = image.height();
            sphere.pixelWidth = 2 * M_PI / image.width();
            sphere.pixelHeight = p.bandDegrees * M_PI / 180 / image.height();
            const int64_t index = writer.NewImage2D(header);
            writer.WriteImage2DData(index, e57::ImagePNG, e57::ProjectionSpherical, png.data(), 0, png.size());
        }
        writer.Close();
    }

    Document document;
    QCOMPARE(document.loadMesh(path), 0);
    QCOMPARE(document.mesh(0).mesh.VN(), 1);
    QCOMPARE(document.rasterCount(), 10); // six cube faces and four band views
    for (const Panorama &p : panoramas) {
        if (!p.expectViews)
            continue;
        const QString name = QString::fromLatin1(p.guid);
        // The level frame: the scanner's up is z, the image's +y gives the heading and the pitch.
        const vcg::Quaterniond q(p.rotation.w, p.rotation.x, p.rotation.y, p.rotation.z);
        const vcg::Point3d forward = q.Rotate(vcg::Point3d(0, 1, 0)), up(0, 0, 1);
        const double bandPitch = std::asin(forward * up);
        const vcg::Point3d heading = (forward - up * (forward * up)).Normalize(), side = heading ^ up;
        const double pixelWidth = 2 * M_PI / (blocksX * block);
        const double pixelHeight = p.bandDegrees * M_PI / 180 / (p.blocksY * block);
        int checked = 0;
        for (int by = 0; by < p.blocksY; ++by) {
            for (int bx = 0; bx < blocksX; ++bx) {
                const double col = (bx + 0.5) * block, row = (by + 0.5) * block;
                const double theta = M_PI / 2 - (col - blocksX * block / 2.0) * pixelWidth;
                const double elevation = bandPitch + (p.blocksY * block / 2.0 - row) * pixelHeight;
                const vcg::Point3d direction = (side * std::cos(theta) + heading * std::sin(theta)) * std::cos(elevation)
                    + up * std::sin(elevation);
                const vcg::Point3f target = vcg::Point3f::Construct(centre + direction * 10.0);
                bool seen = false;
                for (int r = 0; r < document.rasterCount() && !seen; ++r) {
                    const Document::RasterEntry &raster = document.raster(r);
                    if (!raster.name.startsWith(name))
                        continue;
                    const CameraShot::VcgShot shot = raster.shot.toVcgShot();
                    if (shot.ConvertWorldToCameraCoordinates(target)[2] <= 0)
                        continue;   // behind this view (vcg turns camera z to point forward here)
                    const vcg::Point2f px = shot.Project(target);
                    const QImage &image = raster.currentPlane()->image;
                    const int i = int(px[0]), j = int(image.height() - px[1]);
                    if (i < 2 || j < 2 || i >= image.width() - 2 || j >= image.height() - 2)
                        continue;
                    seen = true;
                    const QRgb got = image.pixel(i, j), want = blockColor(bx, by);
                    QVERIFY2(qAbs(qRed(got) - qRed(want)) <= 2 && qAbs(qGreen(got) - qGreen(want)) <= 2
                                 && qAbs(qBlue(got) - qBlue(want)) <= 2 && qAlpha(got) == 255,
                             qPrintable(QStringLiteral("%1 block (%2, %3) in %4").arg(name).arg(bx).arg(by).arg(raster.name)));
                }
                QVERIFY2(seen, qPrintable(QStringLiteral("%1 block (%2, %3) is in no view").arg(name).arg(bx).arg(by)));
                ++checked;
            }
        }
        QCOMPARE(checked, blocksX * p.blocksY);
    }
#endif
}

#if __has_include(<E57SimpleWriter.h>)
namespace {
// Where the grid lies: a UTM-like easting and northing, where float keeps multiples of 3 cm
// and 0.5 m.
const vcg::Point3d kSurveyPlace(500000.25, 5000000.75, 100.5);

// A 100 x 100 grid of points 1 mm apart at kSurveyPlace, in double precision: in the
// coordinates, or at zero and placed by the scan pose, with a photo taken 1 m above it.
void writeSurveyGrid(const QString &path, bool byPose)
{
    e57::Writer writer(path.toStdString(), e57::WriterOptions{});
    e57::Data3D scan;
    scan.guid = "grid";
    scan.pointCount = 100 * 100;
    scan.pointFields.cartesianXField = scan.pointFields.cartesianYField = scan.pointFields.cartesianZField = true;
    scan.pointFields.pointRangeNodeType = e57::NumericalNodeType::Double;
    scan.pose.rotation = { 1, 0, 0, 0 };
    const vcg::Point3d base = byPose ? vcg::Point3d(0, 0, 0) : kSurveyPlace;
    if (byPose)
        scan.pose.translation = { kSurveyPlace[0], kSurveyPlace[1], kSurveyPlace[2] };
    std::vector<double> x, y, z;
    for (int i = 0; i < 100; ++i)
        for (int j = 0; j < 100; ++j) {
            x.push_back(base[0] + i * 0.001);
            y.push_back(base[1] + j * 0.001);
            z.push_back(base[2]);
        }
    e57::Data3DPointsDouble points;
    points.cartesianX = x.data();
    points.cartesianY = y.data();
    points.cartesianZ = z.data();
    writer.WriteData3DData(scan, points);
    if (byPose) {
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(Qt::red);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        image.save(&buffer, "JPG");
        e57::Image2D photo;
        photo.guid = "photo";
        photo.name = "photo";
        photo.associatedData3DGuid = "grid";
        photo.pose.rotation = { 1, 0, 0, 0 };
        photo.pose.translation = { 0, 0, 1 };
        photo.pinholeRepresentation.jpegImageSize = jpeg.size();
        photo.pinholeRepresentation.imageWidth = photo.pinholeRepresentation.imageHeight = 16;
        photo.pinholeRepresentation.focalLength = 0.01;
        photo.pinholeRepresentation.pixelWidth = photo.pinholeRepresentation.pixelHeight = 0.0001;
        photo.pinholeRepresentation.principalPointX = photo.pinholeRepresentation.principalPointY = 7.5;
        const int64_t index = writer.NewImage2D(photo);
        writer.WriteImage2DData(index, e57::ImageJPEG, e57::ProjectionPinhole, jpeg.data(), 0, jpeg.size());
    }
    writer.Close();
}
}
#endif

// The grid measured in docs/design/history/las_support.md §2: read without an origin, its
// 10,000 points came back as 4 columns and 1 row, up to 99 mm off. With one, every point is
// where the file puts it, to well under 0.01 mm, and a save writes the true coordinates back.
void DocumentTests::e57FarFromZeroKeepsItsPrecision()
{
#if !__has_include(<E57SimpleWriter.h>)
    QSKIP("This build has no E57 support.");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const vcg::Point3d expectedOrigin(500000, 5000000, 100);   // the grid's corner, rounded down
    for (const bool byPose : { false, true }) {
        const QString path = dir.filePath(byPose ? QStringLiteral("posed.e57") : QStringLiteral("absolute.e57"));
        writeSurveyGrid(path, byPose);

        Document doc;
        QCOMPARE(doc.loadMesh(path), 0);
        QVERIFY(doc.origin().has_value());
        QVERIFY(*doc.origin() == expectedOrigin);
        const VCGMesh &mesh = doc.mesh(0).mesh;
        QCOMPARE(mesh.VN(), 100 * 100);
        std::set<std::pair<long, long>> cells;
        double worst = 0;
        for (const auto &v : mesh.vert) {
            const vcg::Point3d p = *doc.origin() + vcg::Point3d::Construct(v.cP()) - kSurveyPlace;
            const long i = std::lround(p[0] / 0.001), j = std::lround(p[1] / 0.001);
            cells.insert({ i, j });
            worst = std::max({ worst, (p - vcg::Point3d(i * 0.001, j * 0.001, 0)).Norm() });
        }
        QCOMPARE(cells.size(), size_t(100 * 100));
        QVERIFY2(worst < 1e-5, qPrintable(QString::number(worst)));
        // The photo's camera is relative to the same origin, 1 m above the grid's corner.
        if (byPose) {
            QCOMPARE(doc.rasterCount(), 1);
            const QVector3D eye = doc.raster(0).shot.viewPoint();
            const vcg::Point3d trueEye = *doc.origin() + vcg::Point3d(eye.x(), eye.y(), eye.z());
            QVERIFY2((trueEye - (kSurveyPlace + vcg::Point3d(0, 0, 1))).Norm() < 1e-5,
                qPrintable(QStringLiteral("%1 %2 %3").arg(eye.x()).arg(eye.y()).arg(eye.z())));
        }

        // Saved, the file holds true coordinates, and reads back to the same floats.
        const QString saved = dir.filePath(QStringLiteral("saved.e57"));
        QCOMPARE(doc.saveMesh(0, saved), 0);
        {
            e57::Reader reader(saved.toStdString(), {});
            e57::Data3D header;
            QVERIFY(reader.ReadData3D(0, header));
            QVERIFY(std::abs(header.cartesianBounds.xMinimum - kSurveyPlace[0]) < 1e-6);
            QVERIFY(std::abs(header.cartesianBounds.yMinimum - kSurveyPlace[1]) < 1e-6);
        }
        Document reread;
        QCOMPARE(reread.loadMesh(saved), 0);
        QVERIFY(reread.origin() == doc.origin());
        QVERIFY(reread.mesh(0).mesh.vert[17].cP() == mesh.vert[17].cP());

        // The origin came with the load, and goes with it.
        QVERIFY(doc.undo());
        QVERIFY(!doc.origin().has_value());
    }

    // A file near zero sets none.
    {
        const QString nearPath = dir.filePath(QStringLiteral("near.e57"));
        e57::Writer writer(nearPath.toStdString(), e57::WriterOptions{});
        e57::Data3D scan;
        scan.guid = "near";
        scan.pointCount = 2;
        scan.pointFields.cartesianXField = scan.pointFields.cartesianYField = scan.pointFields.cartesianZField = true;
        scan.pose.rotation = { 1, 0, 0, 0 };
        double x[2] = { 1, 2 }, y[2] = { 1, 2 }, z[2] = { 0, 1 };
        e57::Data3DPointsDouble points;
        points.cartesianX = x;
        points.cartesianY = y;
        points.cartesianZ = z;
        writer.WriteData3DData(scan, points);
        writer.Close();
        Document doc;
        QCOMPARE(doc.loadMesh(nearPath), 0);
        QVERIFY(!doc.origin().has_value());
        QVERIFY(std::abs(doc.mesh(0).mesh.vert[1].cP()[0] - 2.0f) < 1e-6);

        // Nor does a far one joining it: the document, whose layer is in the file's
        // coordinates, could hold it only to a quarter of a meter, so it is refused, saying
        // why, and the document is as it was.
        const QString farPath = dir.filePath(QStringLiteral("far.e57"));
        writeSurveyGrid(farPath, false);
        QString why;
        QVERIFY(doc.loadMesh(farPath, &why) != 0);
        QVERIFY2(why.contains(QStringLiteral("File > New")), qPrintable(why));
        QCOMPARE(doc.meshCount(), 1);
        QVERIFY(!doc.origin().has_value());
    }
#endif
}

namespace {
// Whether any line of the document's log contains text.
bool logContains(const Document &doc, const QString &text)
{
    return std::any_of(doc.logMessages().begin(), doc.logMessages().end(),
        [&](const Document::LogEntry &e) { return e.message.contains(text); });
}

} // namespace

#if __has_include(<laszip/laszip_api.h>)
namespace {

// The survey grid as a LAS file, written with LASzip itself: 100 x 100 points 1 mm apart at
// kSurveyPlace, at scale 0.001 so that each is exact in the file. LAS 1.2 point format 3 (GPS
// time and RGB), or LAS 1.4 format 7. Point k = 100 j + i has classification k % 3 + 1 (+ 40 in
// 1.4, which only 1.4 can hold), intensity k, red (k % 256) * 257, GPS time 3e8 + k / 100 s;
// every hundredth point is marked withheld. The 1.2 file's coordinate system, a GeoTIFF key
// directory, says its unit is the US survey foot; the 1.4 file's, a WKT, says the meter.
const vcg::Point3d kLasOffset(500000, 5000000, 0);

laszip_I32 lasInteger(double value, double offset)
{
    return laszip_I32(std::lround((value - offset) / 0.001));
}

bool writeLasGrid(const QString &path, bool las14)
{
    laszip_POINTER writer = nullptr;
    laszip_header_struct *header = nullptr;
    laszip_point_struct *point = nullptr;
    if (laszip_create(&writer) != 0 || laszip_get_header_pointer(writer, &header) != 0
        || laszip_get_point_pointer(writer, &point) != 0)
        return false;
    header->version_major = 1;
    header->version_minor = las14 ? 4 : 2;
    header->header_size = header->offset_to_point_data = las14 ? 375 : 227;
    header->point_data_format = las14 ? 7 : 3;
    header->point_data_record_length = las14 ? 36 : 34;
    header->x_scale_factor = header->y_scale_factor = header->z_scale_factor = 0.001;
    header->x_offset = kLasOffset[0];
    header->y_offset = kLasOffset[1];
    header->z_offset = kLasOffset[2];
    if (las14) {
        const char wkt[] = "PROJCS[\"WGS 84 / UTM zone 32N\",GEOGCS[\"WGS 84\",UNIT[\"degree\",0.0174532925199433]],"
                           "UNIT[\"metre\",1]]";
        header->global_encoding = 16;   // the coordinate system is WKT
        laszip_add_vlr(writer, "LASF_Projection", 2112, sizeof(wkt), "", reinterpret_cast<const laszip_U8 *>(wkt));
    } else {
        const laszip_U16 keys[] = { 1, 1, 0, 1, 3076, 0, 1, 9003 };   // ProjLinearUnitsGeoKey
        laszip_add_vlr(writer, "LASF_Projection", 34735, sizeof(keys), "", reinterpret_cast<const laszip_U8 *>(keys));
    }
    auto failed = [writer]() {
        laszip_CHAR *message = nullptr;
        laszip_get_error(writer, &message);
        qWarning("LASzip: %s", message ? message : "");
        return false;
    };
    if (laszip_open_writer(writer, QFile::encodeName(path).constData(), path.endsWith(QLatin1String(".laz"))) != 0)
        return failed();
    for (int k = 0; k < 100 * 100; ++k) {
        const vcg::Point3d p = kSurveyPlace + vcg::Point3d((k % 100) * 0.001, (k / 100) * 0.001, 0);
        point->X = lasInteger(p[0], kLasOffset[0]);
        point->Y = lasInteger(p[1], kLasOffset[1]);
        point->Z = lasInteger(p[2], kLasOffset[2]);
        point->intensity = laszip_U16(k);
        point->rgb[0] = laszip_U16((k % 256) * 257);
        point->gps_time = 3e8 + k * 0.01;
        point->scan_direction_flag = (k / 100) % 2; // each row a scanline, the mirror turning between them
        if (las14) {
            point->extended_point_type = 1;
            point->extended_classification = laszip_U8(k % 3 + 41);
            point->extended_classification_flags = k % 100 == 0 ? 4 : 0;
        } else {
            point->classification = laszip_U8(k % 3 + 1);
        }
        point->withheld_flag = k % 100 == 0;   // LASzip wants it to agree with the 1.4 flags
        if (laszip_write_point(writer) != 0 || laszip_update_inventory(writer) != 0)
            return failed();
    }
    if (laszip_close_writer(writer) != 0)
        return failed();
    return laszip_destroy(writer) == 0;
}

// The point index k of a vertex of the grid, from its true position.
int lasGridIndex(const vcg::Point3d &origin, const vcg::Point3f &p, double *error = nullptr)
{
    const vcg::Point3d local = origin + vcg::Point3d::Construct(p) - kSurveyPlace;
    const long i = std::lround(local[0] / 0.001), j = std::lround(local[1] / 0.001);
    if (error)
        *error = (local - vcg::Point3d(i * 0.001, j * 0.001, 0)).Norm();
    return int(j * 100 + i);
}

} // namespace
#endif

// LAS (docs/design/data_model.md#las-and-laz): the survey grid, far from zero, keeps
// every point to the file's precision through load, save as LAZ and load again, with its
// fields. LAS 1.2 is written back as 1.2; the 1.4 file's classifications above 31 need 1.4.
void DocumentTests::lasFarFromZeroKeepsItsPrecision()
{
#if !__has_include(<laszip/laszip_api.h>)
    QSKIP("This build has no LAS support.");
#else
    using Alloc = vcg::tri::Allocator<VCGMesh>;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const bool las14 : { false, true }) {
        const QString path = dir.filePath(las14 ? QStringLiteral("grid14.laz") : QStringLiteral("grid12.las"));
        QVERIFY(writeLasGrid(path, las14));

        Document doc;
        QCOMPARE(doc.loadMesh(path), 0);
        QVERIFY(doc.origin().has_value());
        QVERIFY(*doc.origin() == vcg::Point3d(500000, 5000000, 100));
        const VCGMesh &mesh = doc.mesh(0).mesh;
        QCOMPARE(mesh.VN(), 100 * 100 - 100);   // the withheld ones are not read
        const auto classification = Alloc::FindPerVertexAttribute<int>(mesh, "classification");
        QVERIFY(Alloc::IsValidHandle(mesh, classification));
        const auto scanDirection = Alloc::FindPerVertexAttribute<int>(mesh, "scan_direction");
        QVERIFY(Alloc::IsValidHandle(mesh, scanDirection));
        // Fields that are zero on every point make no attribute; GPS time is not kept by default.
        QVERIFY(!Alloc::IsValidHandle(mesh, Alloc::FindPerVertexAttribute<int>(mesh, "user_data")));
        QVERIFY(!Alloc::IsValidHandle(mesh, Alloc::FindPerVertexAttribute<float>(mesh, "scan_angle")));
        QVERIFY(!Alloc::IsValidHandle(mesh, Alloc::FindPerVertexAttribute<float>(mesh, "gps_time")));
        QVERIFY(logContains(doc, QStringLiteral("GPS time is not kept")));
        QCOMPARE(doc.unit(), las14 ? LengthUnit::Meter : LengthUnit::Foot);
        QCOMPARE(logContains(doc, QStringLiteral("US survey feet")), !las14);
        std::set<int> seen;
        double worst = 0;
        for (const auto &v : mesh.vert) {
            double error = 0;
            const int k = lasGridIndex(*doc.origin(), v.cP(), &error);
            worst = std::max(worst, error);
            seen.insert(k);
            QCOMPARE(classification[v], k % 3 + (las14 ? 41 : 1));
            QCOMPARE(scanDirection[v], (k / 100) % 2);
            QCOMPARE(v.cQ(), float(k));
            QCOMPARE(int(v.cC()[0]), k % 256);
        }
        QCOMPARE(seen.size(), size_t(100 * 100 - 100));
        QVERIFY2(worst < 1e-6, qPrintable(QString::number(worst)));

        // Saved as LAZ: true coordinates, the same integers, the fields back in place.
        const QString saved = dir.filePath(QStringLiteral("saved.laz"));
        QCOMPARE(doc.saveMesh(0, saved), 0);
        {
            laszip_POINTER reader = nullptr;
            laszip_BOOL compressed = 0;
            QCOMPARE(laszip_create(&reader), 0);
            QCOMPARE(laszip_open_reader(reader, QFile::encodeName(saved).constData(), &compressed), 0);
            QVERIFY(compressed);
            laszip_header_struct *header = nullptr;
            laszip_point_struct *point = nullptr;
            laszip_get_header_pointer(reader, &header);
            laszip_get_point_pointer(reader, &point);
            const laszip_I64 count = las14 ? laszip_I64(header->extended_number_of_point_records)
                                           : laszip_I64(header->number_of_point_records);
            QCOMPARE(int(header->version_minor), las14 ? 4 : 2);
            QCOMPARE(int(header->point_data_format), las14 ? 7 : 2);
            QCOMPARE(count, laszip_I64(100 * 100 - 100));
            for (laszip_I64 n = 0; n < count; ++n) {
                QCOMPARE(laszip_read_point(reader), 0);
                const vcg::Point3d p(point->X * header->x_scale_factor + header->x_offset,
                    point->Y * header->y_scale_factor + header->y_offset,
                    point->Z * header->z_scale_factor + header->z_offset);
                const vcg::Point3d local = p - kSurveyPlace;
                const long i = std::lround(local[0] / 0.001), j = std::lround(local[1] / 0.001);
                const int index = int(j * 100 + i);
                QVERIFY((local - vcg::Point3d(i * 0.001, j * 0.001, 0)).Norm() < 1e-9);
                QCOMPARE(las14 ? int(point->extended_classification) : int(point->classification),
                    index % 3 + (las14 ? 41 : 1));
                QCOMPARE(int(point->intensity), index);
                QCOMPARE(int(point->rgb[0]), (index % 256) * 257);
                QCOMPARE(int(point->scan_direction_flag), (index / 100) % 2);
            }
            laszip_close_reader(reader);
            laszip_destroy(reader);
        }
        Document reread;
        QCOMPARE(reread.loadMesh(saved), 0);
        QVERIFY(reread.origin() == doc.origin());
        QVERIFY(reread.mesh(0).mesh.vert[17].cP() == mesh.vert[17].cP());
    }
#endif
}

// The load options: a point budget reads an even stride of the file, and Keep GPS time keeps
// each point's time, relative to the earliest one read, which then makes the save point format
// 3 (GPS time and color). The per-field options leave fields out: the scalar, the color and a
// named attribute.
void DocumentTests::lasLoadOptions()
{
#if !__has_include(<laszip/laszip_api.h>)
    QSKIP("This build has no LAS support.");
#else
    using Alloc = vcg::tri::Allocator<VCGMesh>;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("grid.las"));
    QVERIFY(writeLasGrid(path, false));

    Document doc;
    // The budget, ten fields and GPS time.
    QCOMPARE(doc.loadParameters(path).size(), size_t(12));
    const MeshFilterParameterValues options { { QStringLiteral("maxPoints"), 1000 },
        { QStringLiteral("keepGpsTime"), true } };
    QCOMPARE(doc.loadMesh(path, nullptr, QString(), nullptr, options), 0);
    const VCGMesh &mesh = doc.mesh(0).mesh;
    // Every tenth point, of which every tenth is withheld.
    QCOMPARE(mesh.VN(), 1000 - 100);
    QVERIFY(logContains(doc, QStringLiteral("point budget")));
    const auto gps = Alloc::FindPerVertexAttribute<float>(mesh, "gps_time");
    QVERIFY(Alloc::IsValidHandle(mesh, gps));
    for (const auto &v : mesh.vert) {
        const int k = lasGridIndex(*doc.origin(), v.cP());
        QCOMPARE(k % 10, 0);
        QVERIFY(std::abs(gps[v] - (k - 10) * 0.01f) < 1e-4f);   // point 10 is the earliest read
    }

    const QString saved = dir.filePath(QStringLiteral("saved.las"));
    QCOMPARE(doc.saveMesh(0, saved), 0);
    laszip_POINTER reader = nullptr;
    laszip_BOOL compressed = 1;
    QCOMPARE(laszip_create(&reader), 0);
    QCOMPARE(laszip_open_reader(reader, QFile::encodeName(saved).constData(), &compressed), 0);
    QVERIFY(!compressed);
    laszip_header_struct *header = nullptr;
    laszip_get_header_pointer(reader, &header);
    QCOMPARE(int(header->version_minor), 2);
    QCOMPARE(int(header->point_data_format), 3);
    laszip_close_reader(reader);
    laszip_destroy(reader);

    const MeshFilterParameterValues without { { QStringLiteral("keepIntensity"), false },
        { QStringLiteral("keepColor"), false }, { QStringLiteral("keepClassification"), false },
        { QStringLiteral("keepNearInfrared"), false } };   // the format has none: not refused
    QCOMPARE(doc.loadMesh(path, nullptr, QString(), nullptr, without), 0);
    const Document::MeshEntry &bare = doc.mesh(1);
    QCOMPARE(bare.mesh.VN(), 9900);
    QVERIFY(!(bare.ioMask & vcg::tri::io::Mask::IOM_VERTCOLOR));
    QVERIFY(!(bare.ioMask & vcg::tri::io::Mask::IOM_VERTQUALITY));
    QVERIFY(!Alloc::IsValidHandle(bare.mesh, Alloc::FindPerVertexAttribute<int>(bare.mesh, "classification")));
    QVERIFY(bare.mesh.vert[123].cQ() == 0.0f);
    QVERIFY(bare.mesh.vert[123].cC() == vcg::Color4b(vcg::Color4b::White));
#endif
}

// A LAS file's intensity is the current scalar, named so; the fields kept as scalars go back
// to their fields by name, whichever of them is current: making GPS time current to look at it
// does not write it as intensity, nor leave it out.
void DocumentTests::lasScalarsKeepTheirFields()
{
#if !__has_include(<laszip/laszip_api.h>)
    QSKIP("This build has no LAS support.");
#else
    using MeshScalars::Element;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("grid.las"));
    QVERIFY(writeLasGrid(path, false));
    const MeshFilterParameterValues keepGps { { QStringLiteral("keepGpsTime"), true } };
    Document doc;
    QCOMPARE(doc.loadMesh(path, nullptr, QString(), nullptr, keepGps), 0);
    Document::MeshEntry &entry = doc.mesh(0);
    QCOMPARE(MeshScalars::names(entry, Element::Vertex), QStringList({ "intensity", "gps_time" }));
    const std::vector<float> gps = MeshScalars::storedValues(entry.mesh, Element::Vertex, "gps_time");
    QString error;
    QVERIFY2(MeshScalars::makeCurrent(entry, Element::Vertex, QStringLiteral("gps_time"), &error), qPrintable(error));

    const QString saved = dir.filePath(QStringLiteral("saved.las"));
    QCOMPARE(doc.saveMesh(0, saved), 0);
    Document reloaded;
    QCOMPARE(reloaded.loadMesh(saved, nullptr, QString(), nullptr, keepGps), 0);
    const Document::MeshEntry &back = reloaded.mesh(0);
    QCOMPARE(back.mesh.VN(), entry.mesh.VN());
    QCOMPARE(MeshScalars::names(back, Element::Vertex), QStringList({ "intensity", "gps_time" }));
    const std::vector<float> gpsBack = MeshScalars::storedValues(back.mesh, Element::Vertex, "gps_time");
    for (size_t i = 0; i < back.mesh.vert.size(); ++i) {
        // the grid's intensity is its point index
        QCOMPARE(back.mesh.vert[i].cQ(), float(lasGridIndex(*reloaded.origin(), back.mesh.vert[i].cP())));
        QVERIFY(std::abs(gpsBack[i] - gps[i]) < 1e-4f);
    }
#endif
}

// A document with an origin refuses a layer that float could not hold precisely there, as a
// file in true coordinates: it would land the origin away from where it belongs, and be
// rounded to a quarter of a meter. A layer saved relative to the origin, even a small one
// some distance from it, loads.
void DocumentTests::layersFloatCannotHoldAreRefused()
{
#if !__has_include(<laszip/laszip_api.h>)
    QSKIP("This build has no LAS support.");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString las = dir.filePath(QStringLiteral("grid.las"));
    QVERIFY(writeLasGrid(las, false));
    // A triangle spanning 1 m in each axis, in true coordinates or 100 m from the origin,
    // saved from a document of its own, which has no origin. The limit is about 84 diagonals
    // from zero (kFarFromZeroTolerance): this crop is 58 diagonals out.
    const auto writeTriangle = [&dir](const QString &name, const vcg::Point3f &corner) {
        Document scratch;
        VCGMesh m;
        vcg::tri::Allocator<VCGMesh>::AddVertices(m, 3);
        m.vert[0].P() = corner;
        m.vert[1].P() = corner + vcg::Point3f(1, 0, 0);
        m.vert[2].P() = corner + vcg::Point3f(0, 1, 1);
        vcg::tri::Allocator<VCGMesh>::AddFace(m, 0, 1, 2);
        scratch.addMesh(m, name, vcg::tri::io::Mask::IOM_VERTCOORD);
        const QString path = dir.filePath(name);
        return scratch.saveMesh(0, path) == 0 ? path : QString();
    };
    const QString trueCoordinates = writeTriangle(QStringLiteral("true.ply"), vcg::Point3f::Construct(kSurveyPlace));
    const QString relative = writeTriangle(QStringLiteral("crop.ply"), vcg::Point3f(100, 0, 0));
    QVERIFY(!trueCoordinates.isEmpty() && !relative.isEmpty());

    Document doc;
    QCOMPARE(doc.loadMesh(las), 0);
    QVERIFY(doc.origin().has_value());
    QVERIFY(std::any_of(doc.logMessages().begin(), doc.logMessages().end(), [](const Document::LogEntry &e) {
        return e.level == Document::LogLevel::Warning && e.message.contains(QStringLiteral("document origin is now"));
    }));

    QString why;
    QVERIFY(doc.loadMesh(trueCoordinates, &why) != 0);
    QVERIFY2(why.contains(QStringLiteral("true coordinates")), qPrintable(why));
    QCOMPARE(doc.meshCount(), 1);
    QCOMPARE(doc.loadMesh(relative, &why), 0);
    QCOMPARE(doc.meshCount(), 2);
#endif
}

// FBX, through ufbx: an ASCII file written here, Y-up in meters (UnitScaleFactor 100 cm), with
// a textured quad moved 10 units along X and a red triangle. Imported, each node is a layer
// placed by its matrix; opened, one layer with the quad moved; the quad keeps its polygon, its
// UVs and its texture, the triangle takes its material's color as a face color.
void DocumentTests::fbxImportsLayersAndMaterials()
{
    Document probe;
    if (!probe.holdsScenes(QStringLiteral("probe.fbx")))
        QSKIP("This build has no FBX support.");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QImage checker(4, 4, QImage::Format_RGB32);
    checker.fill(Qt::blue);
    QVERIFY(checker.save(dir.filePath(QStringLiteral("checker.png"))));
    const QString path = dir.filePath(QStringLiteral("scene.fbx"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write(R"(; FBX 7.4.0 project file
FBXHeaderExtension:  {
	FBXHeaderVersion: 1003
	FBXVersion: 7400
}
GlobalSettings:  {
	Version: 1000
	Properties70:  {
		P: "UpAxis", "int", "Integer", "",1
		P: "UpAxisSign", "int", "Integer", "",1
		P: "FrontAxis", "int", "Integer", "",2
		P: "FrontAxisSign", "int", "Integer", "",1
		P: "CoordAxis", "int", "Integer", "",0
		P: "CoordAxisSign", "int", "Integer", "",1
		P: "UnitScaleFactor", "double", "Number", "",100
	}
}
Objects:  {
	Geometry: 1001, "Geometry::Quad", "Mesh" {
		Vertices: *12 {
			a: 0,0,0,1,0,0,1,1,0,0,1,0
		}
		PolygonVertexIndex: *4 {
			a: 0,1,2,-4
		}
		GeometryVersion: 124
		LayerElementUV: 0 {
			Version: 101
			Name: "map1"
			MappingInformationType: "ByPolygonVertex"
			ReferenceInformationType: "IndexToDirect"
			UV: *8 {
				a: 0,0,1,0,1,1,0,1
			}
			UVIndex: *4 {
				a: 0,1,2,3
			}
		}
		LayerElementMaterial: 0 {
			Version: 101
			Name: ""
			MappingInformationType: "AllSame"
			ReferenceInformationType: "IndexToDirect"
			Materials: *1 {
				a: 0
			}
		}
		Layer: 0 {
			Version: 100
			LayerElement:  {
				Type: "LayerElementUV"
				TypedIndex: 0
			}
			LayerElement:  {
				Type: "LayerElementMaterial"
				TypedIndex: 0
			}
		}
	}
	Geometry: 1002, "Geometry::Tri", "Mesh" {
		Vertices: *9 {
			a: 0,0,0,1,0,0,0,1,0
		}
		PolygonVertexIndex: *3 {
			a: 0,1,-3
		}
		GeometryVersion: 124
	}
	Model: 2001, "Model::Quad", "Mesh" {
		Version: 232
		Properties70:  {
			P: "Lcl Translation", "Lcl Translation", "", "A",10,0,0
		}
	}
	Model: 2002, "Model::Tri", "Mesh" {
		Version: 232
	}
	Material: 3001, "Material::Textured", "" {
		Version: 102
		ShadingModel: "phong"
		Properties70:  {
			P: "DiffuseColor", "Color", "", "A",0.8,0.8,0.8
		}
	}
	Material: 3002, "Material::Red", "" {
		Version: 102
		ShadingModel: "phong"
		Properties70:  {
			P: "DiffuseColor", "Color", "", "A",1,0,0
			P: "DiffuseFactor", "Number", "", "A",1
		}
	}
	Texture: 4001, "Texture::Checker", "" {
		Type: "TextureVideoClip"
		Version: 202
		TextureName: "Texture::Checker"
		FileName: "checker.png"
		RelativeFilename: "checker.png"
	}
}
Connections:  {
	C: "OO",2001,0
	C: "OO",1001,2001
	C: "OO",3001,2001
	C: "OP",4001,3001, "DiffuseColor"
	C: "OO",2002,0
	C: "OO",1002,2002
	C: "OO",3002,2002
}
)");
    }

    Document imported;
    QString error;
    QVERIFY2(imported.importLayers(path, &error) == 0, qPrintable(error));
    QCOMPARE(imported.meshCount(), 2);
    QCOMPARE(imported.mesh(0).name, QStringLiteral("Quad"));
    QCOMPARE(imported.mesh(1).name, QStringLiteral("Tri"));
    QCOMPARE(imported.unit(), LengthUnit::Meter);
    QVERIFY(qFuzzyCompare(imported.mesh(0).transform.column(3), QVector4D(10, 0, 0, 1)));
    const VCGMesh &quad = imported.mesh(0).mesh;
    QCOMPARE(quad.VN(), 4);
    QCOMPARE(quad.FN(), 2);
    QCOMPARE(imported.mesh(0).polygonFaceCount, 1);
    QVERIFY(imported.mesh(0).ioMask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD);
    QCOMPARE(imported.mesh(0).materialSet.entries.size(), size_t(1));
    QVERIFY(imported.mesh(0).materialSet.entries[0].baseColorTexture.filePath.endsWith(QStringLiteral("checker.png")));
    for (const VCGFace &f : quad.face)
        for (int k = 0; k < 3; ++k) {
            QCOMPARE(int(f.cWT(k).N()), 0);
            const VCGMesh::CoordType p = f.cV(k)->cP();
            QVERIFY(std::abs(f.cWT(k).U() - p[0]) < 1e-6f && std::abs(f.cWT(k).V() - p[1]) < 1e-6f);
        }
    QVERIFY(imported.mesh(1).mesh.face[0].cC() == vcg::Color4b(255, 0, 0, 255));
    QVERIFY(std::any_of(imported.logMessages().begin(), imported.logMessages().end(), [](const Document::LogEntry &e) {
        return e.message.contains(QStringLiteral("Y-up"));
    }));

    Document flat;
    QCOMPARE(flat.loadMesh(path), 0);
    QCOMPARE(flat.meshCount(), 1);
    QCOMPARE(flat.mesh(0).mesh.FN(), 3);
    QVERIFY(logContains(flat, QStringLiteral("holds 2 meshes, merged into this layer")));
    bool movedCorner = false;
    for (const VCGVertex &v : flat.mesh(0).mesh.vert)
        movedCorner |= (v.cP() - VCGMesh::CoordType(11, 1, 0)).Norm() < 1e-5f;
    QVERIFY(movedCorner);
}

// Texture names a file states slightly wrong are found (findTextureFile): an absolute path
// from another machine, a missing "textures/" or "../maps/" prefix, the case of a name
// written on Windows, another image extension. A name that matches nothing stays missing, and
// a guess is logged.
void DocumentTests::misnamedTexturesAreFound()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(root.mkpath(QStringLiteral("model/textures")) && root.mkpath(QStringLiteral("maps")));
    QImage image(2, 2, QImage::Format_RGB32);
    image.fill(Qt::green);
    for (const QString name : { QStringLiteral("model/here.png"), QStringLiteral("model/textures/sub.png"),
             QStringLiteral("maps/up.png"), QStringLiteral("model/Case.PNG"), QStringLiteral("model/textures/converted.png") })
        QVERIFY(image.save(root.filePath(name)));
    const QString mesh = root.filePath(QStringLiteral("model/mesh.obj"));
    const auto find = [&](const QString &stated, bool expectGuess) {
        bool guessed = !expectGuess;
        const QString found = findTextureFile(mesh, stated, &guessed);
        return guessed == expectGuess ? QDir(dir.path()).relativeFilePath(found) : QStringLiteral("<guess flag wrong>");
    };
    QCOMPARE(find(QStringLiteral("here.png"), false), QStringLiteral("model/here.png"));
    QCOMPARE(find(QStringLiteral("textures/sub.png"), false), QStringLiteral("model/textures/sub.png"));
    QCOMPARE(find(QStringLiteral("C:\\Users\\someone\\scan\\maps\\up.png"), true), QStringLiteral("maps/up.png"));
    QCOMPARE(find(QStringLiteral("/home/someone/scan/textures/sub.png"), true), QStringLiteral("model/textures/sub.png"));
    QCOMPARE(find(QStringLiteral("sub.png"), true), QStringLiteral("model/textures/sub.png"));
    QCOMPARE(find(QStringLiteral("up.png"), true), QStringLiteral("maps/up.png"));
    // On a case-insensitive file system (macOS, Windows) the name is found as it is, not guessed.
    QCOMPARE(QFileInfo(findTextureFile(mesh, QStringLiteral("case.png"))).canonicalFilePath(),
        QFileInfo(root.filePath(QStringLiteral("model/Case.PNG"))).canonicalFilePath());
    QCOMPARE(find(QStringLiteral("converted.tga"), true), QStringLiteral("model/textures/converted.png"));
    QVERIFY(findTextureFile(mesh, QStringLiteral("absent.png")).isEmpty());

    // Through a load: the OBJ's material names the texture by an absolute path from elsewhere.
    {
        QFile mtl(root.filePath(QStringLiteral("model/mesh.mtl")));
        QVERIFY(mtl.open(QIODevice::WriteOnly | QIODevice::Text));
        mtl.write("newmtl skin\nmap_Kd D:\\work\\textures\\sub.png\n");
        QFile obj(mesh);
        QVERIFY(obj.open(QIODevice::WriteOnly | QIODevice::Text));
        obj.write("mtllib mesh.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nusemtl skin\nf 1/1 2/2 3/3\n");
    }
    Document doc;
    QCOMPARE(doc.loadMesh(mesh), 0);
    QCOMPARE(doc.mesh(0).textureFilePaths.size(), 1);
    QCOMPARE(QFileInfo(doc.mesh(0).textureFilePaths[0]).canonicalFilePath(),
        QFileInfo(root.filePath(QStringLiteral("model/textures/sub.png"))).canonicalFilePath());
    QVERIFY(std::any_of(doc.logMessages().begin(), doc.logMessages().end(), [](const Document::LogEntry &e) {
        return e.level == Document::LogLevel::Warning && e.message.contains(QStringLiteral("was not where the file says"));
    }));
}

// glTF node matrices are column-major: a node translated by its matrix moves its mesh. A node
// that mirrors (negative determinant) keeps its triangles facing out, as their normals say.
// Imported as separate layers, each mesh node is a layer placed by its matrix.
// Measured on a Sketchfab export whose nodes carry matrices: read row-major, its cans were
// sheared and scattered, and its one mirrored can was inside out.
void DocumentTests::gltfNodeMatricesAndMirroring()
{
    QByteArray bin;
    const float data[] = { 0, 0, 0, 1, 0, 0, 0, 1, 0,   // positions
        0, 0, 1, 0, 0, 1, 0, 0, 1 };                    // normals
    bin.append(reinterpret_cast<const char *>(data), sizeof(data));
    const QString json = QStringLiteral(R"({
  "asset": { "version": "2.0" },
  "scene": 0,
  "scenes": [ { "nodes": [ 0, 1 ] } ],
  "nodes": [
    { "mesh": 0, "matrix": [ 1,0,0,0, 0,1,0,0, 0,0,1,0, 10,20,30,1 ] },
    { "mesh": 0, "matrix": [ -1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 ] }
  ],
  "meshes": [ { "primitives": [ { "attributes": { "POSITION": 0, "NORMAL": 1 } } ] } ],
  "accessors": [
    { "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0,0,0], "max": [1,1,0] },
    { "bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3" }
  ],
  "bufferViews": [
    { "buffer": 0, "byteOffset": 0, "byteLength": 36 },
    { "buffer": 0, "byteOffset": 36, "byteLength": 36 }
  ],
  "buffers": [ { "byteLength": 72, "uri": "data:application/octet-stream;base64,%1" } ]
})").arg(QString::fromLatin1(bin.toBase64()));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("nodes.gltf"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write(json.toUtf8());
    }
    Document doc;
    QCOMPARE(doc.loadMesh(path), 0);
    const VCGMesh &mesh = doc.mesh(0).mesh;
    QCOMPARE(mesh.FN(), 2);
    // Opened, its two meshes are merged, and the log says where to read them apart.
    QVERIFY(logContains(doc, QStringLiteral("holds 2 meshes, merged into this layer: File > Import Layers")));
    bool translatedCorner = false, mirroredCorner = false;
    for (const VCGVertex &v : mesh.vert) {
        translatedCorner |= (v.cP() - VCGMesh::CoordType(11, 20, 30)).Norm() < 1e-5f;
        mirroredCorner |= (v.cP() - VCGMesh::CoordType(-1, 0, 0)).Norm() < 1e-5f;
    }
    QVERIFY(translatedCorner);
    QVERIFY(mirroredCorner);
    for (const VCGFace &f : mesh.face) {
        const VCGMesh::CoordType geometric = (f.cV(1)->cP() - f.cV(0)->cP()) ^ (f.cV(2)->cP() - f.cV(0)->cP());
        QVERIFY(geometric * f.cV(0)->cN() > 0);
    }

    // Imported as layers: one per mesh node, its mesh in its own coordinates (the mirror is in
    // the layer matrix, so its triangles keep their winding), its world matrix the layer's.
    Document layered;
    // Read as layers, not written as them: glTF's writer saves one mesh.
    QVERIFY(layered.holdsScenes(path));
    QVERIFY(!layered.savesScenes(path));
    QString error;
    QVERIFY2(layered.importLayers(path, &error) == 0, qPrintable(error));
    QCOMPARE(layered.meshCount(), 2);
    QVERIFY(qFuzzyCompare(layered.mesh(0).transform.column(3), QVector4D(10, 20, 30, 1)));
    QVERIFY(layered.mesh(1).transform.determinant() < 0);
    for (int i = 0; i < 2; ++i) {
        const VCGMesh &local = layered.mesh(i).mesh;
        QCOMPARE(local.FN(), 1);
        QVERIFY((local.vert[1].cP() - VCGMesh::CoordType(1, 0, 0)).Norm() < 1e-6f);
        const VCGFace &f = local.face[0];
        QVERIFY(((f.cV(1)->cP() - f.cV(0)->cP()) ^ (f.cV(2)->cP() - f.cV(0)->cP())) * f.cV(0)->cN() > 0);
    }

    // An acyclic hierarchy just past the importer limit must fail without
    // publishing the first root's geometry. This fixture has only 130 nodes.
    QJsonObject deepScene = QJsonDocument::fromJson(json.toUtf8()).object();
    QJsonArray nodes = deepScene.value(QStringLiteral("nodes")).toArray();
    for (int child = 1; child <= 128; ++child)
        nodes.append(QJsonObject{{QStringLiteral("children"), QJsonArray{child}}});
    deepScene.insert(QStringLiteral("nodes"), nodes);
    deepScene.insert(QStringLiteral("scenes"), QJsonArray{
        QJsonObject{{QStringLiteral("nodes"), QJsonArray{0, 129}}}});
    QFile deepFile(dir.filePath(QStringLiteral("deep.gltf")));
    QVERIFY(deepFile.open(QIODevice::WriteOnly));
    const QByteArray deepJson = QJsonDocument(deepScene).toJson();
    QCOMPARE(deepFile.write(deepJson), deepJson.size());
    deepFile.close();
    Document refused;
    QVERIFY(refused.loadMesh(deepFile.fileName()) != 0);
    QCOMPARE(refused.meshCount(), 0);
}

void DocumentTests::gltfAccessorsRespectBufferViews()
{
    const float positions[] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    QByteArray bin(reinterpret_cast<const char *>(positions), sizeof(positions));
    bin.append("\x00\x01\x02\x00", 4);
    const QString fixture = QStringLiteral(R"({
  "asset": { "version": "2.0" },
  "scenes": [ { "nodes": [0] } ],
  "nodes": [ { "mesh": 0 } ],
  "meshes": [ { "primitives": [ { "attributes": { "POSITION": 0 }, "indices": 1 } ] } ],
  "accessors": [
    { "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0,0,0], "max": [1,1,0] },
    { "bufferView": 1, "componentType": 5121, "count": 3, "type": "SCALAR" }
  ],
  "bufferViews": [
    { "buffer": 0, "byteLength": %1, "byteStride": 16 },
    { "buffer": 0, "byteOffset": 44, "byteLength": %2 }
  ],
  "buffers": [ { "byteLength": 48, "uri": "data:application/octet-stream;base64,%3" } ]
})");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("triangle.gltf"));
    // The positions have no padding after the last element. All the actual
    // reads fit the backing buffer even when a declared view is shortened.
    const struct { int positions, indices; bool valid; } cases[] = {
        {44, 3, true}, {43, 3, false}, {44, 2, false}, {44, 5, false}
    };
    for (const auto &test : cases) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray json = fixture.arg(test.positions).arg(test.indices)
                                    .arg(QString::fromLatin1(bin.toBase64())).toUtf8();
        QCOMPARE(file.write(json), json.size());
        file.close();

        Document doc;
        const int result = doc.loadMesh(path);
        if (test.valid) {
            QCOMPARE(result, 0);
            QCOMPARE(doc.mesh(0).mesh.FN(), 1);
        } else {
            QVERIFY(result != 0);
            QCOMPARE(doc.meshCount(), 0);
        }
    }
}

// A project keeps the origin its layers are relative to: a PLY layer, saved relative to it,
// reopens where it was, and a georeferenced file loaded next lands on it.
void DocumentTests::theDocumentOriginTravelsWithTheProject()
{
#if !__has_include(<E57SimpleWriter.h>)
    QSKIP("This build has no E57 support.");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString grid = dir.filePath(QStringLiteral("grid.e57"));
    writeSurveyGrid(grid, false);

    Document doc;
    QCOMPARE(doc.loadMesh(grid), 0);
    QVERIFY(doc.origin().has_value());
    const vcg::Point3f first = doc.mesh(0).mesh.vert[123].cP();
    QCOMPARE(doc.saveMesh(0, dir.filePath(QStringLiteral("grid.ply"))), 0);
    QVERIFY(std::any_of(doc.logMessages().begin(), doc.logMessages().end(), [](const Document::LogEntry &e) {
        return e.message.contains(QStringLiteral("relative to the document origin"));
    }));
    QString error;
    const QString project = dir.filePath(QStringLiteral("survey.mlp"));
    QVERIFY2(doc.saveMeshLabProject(project, {}, &error), qPrintable(error));

    Document reopened;
    QCOMPARE(reopened.loadMeshLabProject(project), 0);
    QVERIFY(reopened.origin() == doc.origin());
    QVERIFY(reopened.mesh(0).mesh.vert[123].cP() == first);
    QCOMPARE(reopened.loadMesh(grid), 0);
    QVERIFY(reopened.mesh(1).mesh.vert[123].cP() == first);
#endif
}

// Export Visible Layers writes each visible layer as a prim with its label and matrix, Import
// Layers reads them back as layers: the same labels, matrices and coordinates, polylines as
// edges with shared vertices (a closed one too); a hidden layer is not written. Plain Open still
// flattens the scene, each prim placed by its matrix.
void DocumentTests::usdScenesRoundTripVisibleLayers()
{
    VCGMesh quad;
    for (const auto &p : { VCGMesh::CoordType(0, 0, 0), VCGMesh::CoordType(2, 0, 0), VCGMesh::CoordType(0, 3, 0),
                           VCGMesh::CoordType(2, 3, 0) })
        vcg::tri::Allocator<VCGMesh>::AddVertex(quad, p);
    vcg::tri::Allocator<VCGMesh>::AddFace(quad, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(quad, size_t(1), size_t(3), size_t(2));
    VCGMesh path;
    for (int i = 0; i < 5; ++i)
        vcg::tri::Allocator<VCGMesh>::AddVertex(path, VCGMesh::CoordType(float(i), float(i % 2), 0));
    for (int i = 0; i + 1 < 5; ++i)
        vcg::tri::Allocator<VCGMesh>::AddEdge(path, size_t(i), size_t(i + 1));
    VCGMesh loop;
    for (const auto &p : { VCGMesh::CoordType(0, 0, 1), VCGMesh::CoordType(1, 0, 1), VCGMesh::CoordType(1, 1, 1),
                           VCGMesh::CoordType(0, 1, 1) })
        vcg::tri::Allocator<VCGMesh>::AddVertex(loop, p);
    for (int i = 0; i < 4; ++i)
        vcg::tri::Allocator<VCGMesh>::AddEdge(loop, size_t(i), size_t((i + 1) % 4));

    Document source;
    if (!source.holdsScenes(QStringLiteral("probe.usda")))
        QSKIP("This build has no USD support.");
    using M = vcg::tri::io::Mask;
    source.addMesh(quad, QStringLiteral("Base plate"), M::IOM_VERTCOORD | M::IOM_FACEINDEX);
    source.addMesh(path, QStringLiteral("Path"), M::IOM_VERTCOORD | M::IOM_EDGEINDEX);
    source.addMesh(loop, QStringLiteral("Loop"), M::IOM_VERTCOORD | M::IOM_EDGEINDEX);
    source.addMesh(quad, QStringLiteral("Hidden"), M::IOM_VERTCOORD | M::IOM_FACEINDEX);
    source.mesh(0).transform.translate(10, 0, 0);
    source.mesh(1).transform.rotate(90, 0, 0, 1);
    source.setMeshVisible(3, false);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const QString suffix : { QStringLiteral("usda"), QStringLiteral("usdc"), QStringLiteral("usdz") }) {
        const QString path = dir.filePath(QStringLiteral("scene.") + suffix);
        QString error;
        QVERIFY2(source.exportVisibleLayers(path, &error) == 0, qPrintable(error));

        Document imported;
        QVERIFY2(imported.importLayers(path, &error) == 0, qPrintable(error));
        QCOMPARE(imported.meshCount(), 3);
        QCOMPARE(imported.mesh(0).name, QStringLiteral("Base plate"));
        QCOMPARE(imported.mesh(1).name, QStringLiteral("Path"));
        QCOMPARE(imported.mesh(2).name, QStringLiteral("Loop"));
        for (int i = 0; i < 3; ++i) {
            QVERIFY(qFuzzyCompare(imported.mesh(i).transform, source.mesh(i).transform));
            QVERIFY(imported.mesh(i).sourcePath.isEmpty());
        }
        QCOMPARE(imported.mesh(0).mesh.FN(), 2);
        QVERIFY((imported.mesh(0).mesh.vert[3].cP() - VCGMesh::CoordType(2, 3, 0)).Norm() < 1e-6f);
        QCOMPARE(imported.mesh(1).mesh.VN(), 5);   // shared, not two vertices per edge
        QCOMPARE(imported.mesh(1).mesh.EN(), 4);
        QCOMPARE(imported.mesh(2).mesh.VN(), 4);   // the loop closes on its first vertex
        QCOMPARE(imported.mesh(2).mesh.EN(), 4);
        // One undo step takes them all back.
        QVERIFY(imported.undo());
        QCOMPARE(imported.meshCount(), 0);

        // Opened, the scene is one layer, every prim placed by its matrix.
        Document flat;
        QCOMPARE(flat.loadMesh(path), 0);
        QCOMPARE(flat.meshCount(), 1);
        QCOMPARE(flat.mesh(0).mesh.FN(), 2);
        QCOMPARE(flat.mesh(0).mesh.EN(), 8);
        bool movedCorner = false;
        for (const VCGVertex &v : flat.mesh(0).mesh.vert)
            movedCorner |= (v.cP() - VCGMesh::CoordType(12, 3, 0)).Norm() < 1e-5f;
        QVERIFY(movedCorner);
    }

    // A polyline saved alone is written as curves, no longer dropped.
    const QString single = dir.filePath(QStringLiteral("path.usda"));
    QCOMPARE(source.saveMesh(1, single), 0);
    Document reread;
    QCOMPARE(reread.loadMesh(single), 0);
    QCOMPARE(reread.mesh(0).mesh.EN(), 4);
    QCOMPARE(reread.mesh(0).mesh.VN(), 5);
}

// A material's channel textures other than the base color (here a normal map) are listed with
// the layer's textures when it is loaded, and again when it is reloaded: reload used to read
// only the base color list, so a reloaded layer lost its normal, occlusion and roughness maps.
void DocumentTests::reloadKeepsMaterialChannelTextures()
{
    Document doc;
    if (doc.saveMaskCapability(QStringLiteral("probe.usda")) == 0)
        QSKIP("This build has no USD support.");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString checker = QStringLiteral(TEST_SOURCE_DIR "/tests/data/usd/checker.png");
    QVERIFY(QFile::copy(checker, dir.filePath(QStringLiteral("base.png"))));
    QVERIFY(QFile::copy(checker, dir.filePath(QStringLiteral("normal.png"))));
    const QString path = dir.filePath(QStringLiteral("normal_mapped.usda"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write(R"(#usda 1.0
(
    defaultPrim = "World"
)
def Xform "World"
{
    def Mesh "Triangle" (
        prepend apiSchemas = ["MaterialBindingAPI"]
    )
    {
        point3f[] points = [(0, 0, 0), (1, 0, 0), (0, 1, 0)]
        int[] faceVertexCounts = [3]
        int[] faceVertexIndices = [0, 1, 2]
        texCoord2f[] primvars:st = [(0, 0), (1, 0), (0, 1)] (
            interpolation = "vertex"
        )
        rel material:binding = </World/Looks/Mapped>
    }
    def Scope "Looks"
    {
        def Material "Mapped"
        {
            token outputs:surface.connect = </World/Looks/Mapped/Surface.outputs:surface>
            def Shader "Surface"
            {
                uniform token info:id = "UsdPreviewSurface"
                color3f inputs:diffuseColor.connect = </World/Looks/Mapped/Base.outputs:rgb>
                normal3f inputs:normal.connect = </World/Looks/Mapped/Normal.outputs:rgb>
                token outputs:surface
            }
            def Shader "Base"
            {
                uniform token info:id = "UsdUVTexture"
                asset inputs:file = @base.png@
                float3 outputs:rgb
            }
            def Shader "Normal"
            {
                uniform token info:id = "UsdUVTexture"
                asset inputs:file = @normal.png@
                float3 outputs:rgb
            }
        }
    }
}
)");
    file.close();

    const auto listsNormalMap = [&doc] {
        for (const QString &texture : doc.mesh(0).textureFilePaths)
            if (texture.endsWith(QStringLiteral("normal.png")))
                return true;
        return false;
    };
    QCOMPARE(doc.loadMesh(path), 0);
    QVERIFY(listsNormalMap());
    QCOMPARE(doc.reloadMesh(0), 0);
    QVERIFY(listsNormalMap());
}

// Three glTF materials: the first and the third share one base color image, only the third has
// a normal map, the second has no base color texture. Each face must name its own material's
// slot: the importer used to number its faces' slots by base color image, so the third
// material's faces read the first's slot, without its normal map, and the second's took slot 0.
void DocumentTests::gltfFacesUseTheirOwnMaterial()
{
    Document doc;
    QCOMPARE(doc.loadMesh(QStringLiteral(TEST_SOURCE_DIR "/tests/data/gltf/shared_materials.gltf")), 0);
    const Document::MeshEntry &entry = doc.mesh(0);
    QCOMPARE(int(entry.materialSet.entries.size()), 2);   // the untextured material has no slot
    QCOMPARE(entry.materialSet.entries[0].name, QStringLiteral("First"));
    QCOMPARE(entry.materialSet.entries[1].name, QStringLiteral("Third"));
    QVERIFY(!entry.materialSet.entries[0].normalTexture.isValid());
    QVERIFY(entry.materialSet.entries[1].normalTexture.isValid());
    // The triangles are written side by side, one per material, at x = 0, 2 and 4.
    QCOMPARE(entry.mesh.FN(), 3);
    for (const VCGFace &f : entry.mesh.face) {
        const int material = int(std::lround(f.cP(0)[0] / 2.0f));
        const int expectedSlot = material == 0 ? 0 : (material == 1 ? -1 : 1);
        QCOMPARE(int(f.cWT(0).N()), expectedSlot);
        // The untextured material's faces take its base color.
        if (material == 1)
            QCOMPARE(f.cV(0)->cC(), vcg::Color4b(0, 0, 255, 255));
    }
}

namespace {
// The image a material texture reference names in a loaded layer.
QImage referencedImage(const Document::MeshEntry &entry, const MeshIOMaterialTextureRef &ref)
{
    if (ref.assetIndex >= 0 && ref.assetIndex < int(entry.textureAssets.size())) {
        const MeshIOTextureAsset &asset = entry.textureAssets[size_t(ref.assetIndex)];
        if (asset.hasImage())
            return asset.image;
        if (!asset.sourcePath.isEmpty())
            return QImage(asset.sourcePath);
    }
    return QImage(ref.filePath);
}
}

// Every input glTF and USD share comes back from both: the base color factor (alpha as the
// opacity), roughness and metallic packed in green and blue of one image, their factors, the
// normal map and its scale, occlusion, emissive, and a masked alpha with its cutoff. A
// roughness map read from red, with no metallic map, goes to glTF repacked into green.
void DocumentTests::materialsRoundTripThroughGltfAndUsd()
{
    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0, 0, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(1, 0, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0, 1, 0));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    mesh.face.EnableWedgeTexCoord();
    mesh.textures.push_back("base.png");
    for (int corner = 0; corner < 3; ++corner) {
        mesh.face[0].WT(corner).N() = 0;
        mesh.face[0].WT(corner).U() = corner == 1 ? 1.0f : 0.0f;
        mesh.face[0].WT(corner).V() = corner == 2 ? 1.0f : 0.0f;
    }
    const auto solid = [](QColor c) {
        QImage image(2, 2, QImage::Format_RGBA8888);
        image.fill(c);
        return image;
    };
    const auto asset = [](const QString &name, const QImage &image) {
        MeshIOTextureAsset a;
        a.name = name;
        a.image = image;
        return a;
    };
    const auto ref = [](int index, const QString &name, MeshIOTextureChannel channel) {
        MeshIOMaterialTextureRef r;
        r.assetIndex = index;
        r.fileName = name;
        r.channel = channel;
        return r;
    };
    using C = MeshIOTextureChannel;
    MeshIOMaterialSlot slot;
    slot.name = QStringLiteral("Painted");
    slot.baseColorTexture = ref(0, QStringLiteral("base.png"), C::RGB);
    slot.roughnessTexture = ref(1, QStringLiteral("mr.png"), C::G);
    slot.metallicTexture = ref(1, QStringLiteral("mr.png"), C::B);
    slot.normalTexture = ref(2, QStringLiteral("normal.png"), C::RGB);
    slot.occlusionTexture = ref(3, QStringLiteral("ao.png"), C::R);
    slot.emissiveTexture = ref(4, QStringLiteral("glow.png"), C::RGB);
    slot.baseColorFactor = { 0.5f, 0.25f, 1.0f, 0.75f };
    slot.roughnessFactor = 0.6f;
    slot.metallicFactor = 0.7f;
    slot.normalScale = 0.5f;
    slot.emissiveFactor = { 1.0f, 0.5f, 0.0f };
    slot.alphaMode = MeshIOAlphaMode::Mask;
    slot.alphaCutoff = 0.3f;

    Document source;
    using M = vcg::tri::io::Mask;
    const int index = source.addMesh(mesh, QStringLiteral("painted"), M::IOM_VERTCOORD | M::IOM_FACEINDEX | M::IOM_WEDGTEXCOORD);
    source.mesh(index).textureAssets = { asset(QStringLiteral("base.png"), solid(QColor(200, 100, 50))),
        asset(QStringLiteral("mr.png"), solid(QColor(0, 180, 60))),
        asset(QStringLiteral("normal.png"), solid(QColor(128, 128, 255))),
        asset(QStringLiteral("ao.png"), solid(QColor(90, 0, 0))),
        asset(QStringLiteral("glow.png"), solid(QColor(10, 20, 30))) };
    source.mesh(index).materialSet.entries = { slot };

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const QString name : { QStringLiteral("painted.glb"), QStringLiteral("painted.usda") }) {
        if (source.saveMaskCapability(dir.filePath(name)) == 0)
            continue;
        MeshIOSaveOptions options;
        options.embedTextures = true;
        QCOMPARE(source.saveMesh(index, dir.filePath(name), options), 0);
        Document loaded;
        QCOMPARE(loaded.loadMesh(dir.filePath(name)), 0);
        const Document::MeshEntry &entry = loaded.mesh(0);
        QCOMPARE(int(entry.materialSet.entries.size()), 1);
        const MeshIOMaterialSlot &back = entry.materialSet.entries[0];
        const auto approx = [](float a, float b) { return std::abs(a - b) < 1e-3f; };
        QVERIFY2(approx(back.baseColorFactor[0], 0.5f) && approx(back.baseColorFactor[1], 0.25f)
                && approx(back.baseColorFactor[2], 1.0f) && approx(back.baseColorFactor[3], 0.75f), qPrintable(name));
        QVERIFY2(approx(back.roughnessFactor, 0.6f) && approx(back.metallicFactor, 0.7f), qPrintable(name));
        QVERIFY2(approx(back.normalScale, 0.5f), qPrintable(name));
        QVERIFY2(approx(back.emissiveFactor[0], 1.0f) && approx(back.emissiveFactor[1], 0.5f)
                && approx(back.emissiveFactor[2], 0.0f), qPrintable(name));
        QCOMPARE(back.alphaMode, MeshIOAlphaMode::Mask);
        QVERIFY2(approx(back.alphaCutoff, 0.3f), qPrintable(name));
        QCOMPARE(back.roughnessTexture.channel, C::G);
        QCOMPARE(back.metallicTexture.channel, C::B);
        QCOMPARE(back.occlusionTexture.channel, C::R);
        QCOMPARE(referencedImage(entry, back.roughnessTexture).pixelColor(0, 0).green(), 180);
        QCOMPARE(referencedImage(entry, back.metallicTexture).pixelColor(0, 0).blue(), 60);
        QCOMPARE(referencedImage(entry, back.occlusionTexture).pixelColor(0, 0).red(), 90);
        QCOMPARE(referencedImage(entry, back.emissiveTexture).pixelColor(0, 0), QColor(10, 20, 30));
        QVERIFY2(back.normalTexture.isValid(), qPrintable(name));
    }

    // Roughness read from red, no metallic map: glTF gets it repacked into green.
    MeshIOMaterialSlot &red = source.mesh(index).materialSet.entries[0];
    red.roughnessTexture = ref(3, QStringLiteral("ao.png"), C::R);
    red.metallicTexture = MeshIOMaterialTextureRef();
    red.metallicFactor = 0.0f;
    const QString repacked = dir.filePath(QStringLiteral("repacked.glb"));
    MeshIOSaveOptions options;
    options.embedTextures = true;
    QCOMPARE(source.saveMesh(index, repacked, options), 0);
    Document loaded;
    QCOMPARE(loaded.loadMesh(repacked), 0);
    const MeshIOMaterialSlot &back = loaded.mesh(0).materialSet.entries[0];
    QCOMPARE(back.roughnessTexture.channel, C::G);
    QCOMPARE(referencedImage(loaded.mesh(0), back.roughnessTexture).pixelColor(0, 0).green(), 90);
    QVERIFY(std::abs(back.metallicFactor) < 1e-6f);
}

// A layer's textures are numbered by one rule: slot i's base color is image i, the materials'
// other maps after. Faces count slots, pickers count images; appending a texture keeps the rule;
// the OBJ importer on rapidobj, which listed every map of every material and gave every face slot
// 0, now gives each face its material's slot; a misnumbered layer is put in order.
void DocumentTests::textureNumberingPutsBaseColorsFirst()
{
    // glTF: two textured materials (sharing one image) and a normal map.
    Document doc;
    QCOMPARE(doc.loadMesh(QStringLiteral(TEST_SOURCE_DIR "/tests/data/gltf/shared_materials.gltf")), 0);
    Document::MeshEntry &entry = doc.mesh(0);
    QCOMPARE(Document::meshMaterialSlotCount(entry), 2);
    QCOMPARE(Document::meshImageCount(entry), 3);
    QCOMPARE(entry.materialSet.entries[1].normalTexture.assetIndex, 2);

    // Appending goes in after the base colors: the normal map moves up, and its reference with it.
    MeshIOTextureAsset added;
    added.name = QStringLiteral("added.png");
    added.image = QImage(2, 2, QImage::Format_RGBA8888);
    TextureAssociationUtils::appendTextureAssociations(entry, { added });
    QCOMPARE(Document::meshMaterialSlotCount(entry), 3);
    QCOMPARE(entry.materialSet.entries[2].baseColorTexture.assetIndex, 2);
    QCOMPARE(Document::meshTextureDisplayName(entry, 2), QStringLiteral("added.png"));
    QCOMPARE(entry.materialSet.entries[1].normalTexture.assetIndex, 3);

    // Replacing base colors keeps each slot's other maps; resetting says what it dropped.
    MeshIOTextureAsset painted;
    painted.name = QStringLiteral("painted.png");
    painted.image = QImage(2, 2, QImage::Format_RGBA8888);
    TextureAssociationUtils::replaceBaseColorTextures(entry, { painted, painted });
    QCOMPARE(Document::meshTextureDisplayName(entry, 1), QStringLiteral("painted.png"));
    QCOMPARE(entry.materialSet.entries[1].baseColorTexture.assetIndex, 1);
    QCOMPARE(entry.materialSet.entries[1].normalTexture.assetIndex, 3);
    const QString dropped = TextureAssociationUtils::resetTextureAssociations(entry, { painted });
    QVERIFY2(dropped.contains(QStringLiteral("normal")) && dropped.contains(QStringLiteral("1 material")), qPrintable(dropped));
    QVERIFY(TextureAssociationUtils::resetTextureAssociations(entry, { painted }).isEmpty());

    // A layer whose importer listed the normal map first is put in order.
    Document::MeshEntry misnumbered;
    MeshIOTextureAsset normal, base;
    normal.name = QStringLiteral("normal.png");
    normal.image = QImage(1, 1, QImage::Format_RGBA8888);
    base.name = QStringLiteral("base.png");
    base.image = QImage(1, 1, QImage::Format_RGBA8888);
    misnumbered.textureAssets = { normal, base };
    MeshIOMaterialSlot slot;
    slot.baseColorTexture.assetIndex = 1;
    slot.normalTexture.assetIndex = 0;
    misnumbered.materialSet.entries = { slot };
    QVERIFY(TextureAssociationUtils::enforceTextureNumbering(misnumbered));
    QCOMPARE(misnumbered.textureAssets[0].name, QStringLiteral("base.png"));
    QCOMPARE(misnumbered.materialSet.entries[0].baseColorTexture.assetIndex, 0);
    QCOMPARE(misnumbered.materialSet.entries[0].normalTexture.assetIndex, 1);
    QVERIFY(!TextureAssociationUtils::enforceTextureNumbering(misnumbered));

    // OBJ through rapidobj: two materials with a diffuse map, one with a normal map too, one
    // with none; each face takes its own material's slot.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const QString name : { QStringLiteral("a.png"), QStringLiteral("a_normal.png"), QStringLiteral("b.png") })
        QVERIFY(QImage(2, 2, QImage::Format_RGB32).save(dir.filePath(name)));
    QFile mtl(dir.filePath(QStringLiteral("two.mtl")));
    QVERIFY(mtl.open(QIODevice::WriteOnly | QIODevice::Text));
    mtl.write("newmtl A\nKd 1 1 1\nmap_Kd a.png\nnorm a_normal.png\n"
              "newmtl Plain\nKd 0 0 1\n"
              "newmtl B\nKd 1 1 1\nmap_Kd b.png\n");
    mtl.close();
    QFile obj(dir.filePath(QStringLiteral("two.obj")));
    QVERIFY(obj.open(QIODevice::WriteOnly | QIODevice::Text));
    obj.write("mtllib two.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nv 1 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nvt 1 1\n"
              "usemtl A\nf 1/1 2/2 3/3\nusemtl Plain\nf 2/2 4/4 3/3\nusemtl B\nf 1/1 3/3 4/4\n");
    obj.close();
    Document rapid;
    const QString previousObj = rapid.preferredImportPluginForExtension(QStringLiteral("obj"));
    const auto restore = qScopeGuard([&] {
        rapid.setPreferredImportPluginForExtension(QStringLiteral("obj"), previousObj);
    });
    rapid.setPreferredImportPluginForExtension(QStringLiteral("obj"), QStringLiteral("io_obj_rapidobj"));
    QCOMPARE(rapid.loadMesh(dir.filePath(QStringLiteral("two.obj"))), 0);
    const Document::MeshEntry &loaded = rapid.mesh(0);
    QCOMPARE(Document::meshMaterialSlotCount(loaded), 2);
    QCOMPARE(Document::meshTextureDisplayName(loaded, 0), QStringLiteral("a.png"));
    QCOMPARE(Document::meshTextureDisplayName(loaded, 1), QStringLiteral("b.png"));
    QVERIFY(loaded.materialSet.entries[0].normalTexture.isValid());
    QCOMPARE(int(loaded.mesh.face[0].cWT(0).N()), 0);
    QCOMPARE(int(loaded.mesh.face[1].cWT(0).N()), -1);
    QCOMPARE(int(loaded.mesh.face[2].cWT(0).N()), 1);
}

// Resampling a layer's materials onto new texture coordinates: a quarter turn of the coordinates
// moves every texel centre onto a texel centre, so the base color comes back texel for texel and
// the tangent-space normal map with its two tangent components turned, exactly; a 1.5 scale is
// sampled. The material keeps its factors, and roughness and metallic, read from green and blue of
// one image, still share one.
void DocumentTests::resamplingCopiesWhatMovedByTexelSymmetries()
{
    VCGMesh quad;
    for (const auto &p : { VCGMesh::CoordType(0, 0, 0), VCGMesh::CoordType(1, 0, 0), VCGMesh::CoordType(1, 1, 0),
                           VCGMesh::CoordType(0, 1, 0) })
        vcg::tri::Allocator<VCGMesh>::AddVertex(quad, p);
    vcg::tri::Allocator<VCGMesh>::AddFace(quad, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(quad, size_t(0), size_t(2), size_t(3));
    quad.face.EnableWedgeTexCoord();
    for (VCGFace &f : quad.face)
        for (int k = 0; k < 3; ++k) {
            f.WT(k).U() = f.V(k)->P()[0];
            f.WT(k).V() = f.V(k)->P()[1];
            f.WT(k).N() = 0;
        }
    const int n = 8;
    const auto pattern = [n](int seed) {
        QImage image(n, n, QImage::Format_ARGB32);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                image.setPixel(x, y, qRgba((x * 31 + seed) % 256, (y * 37 + seed * 3) % 256, (x * y * 7 + seed) % 256, 255));
        return image;
    };
    const QImage base = pattern(1), normal = pattern(2), orm = pattern(3);
    MeshIOMaterialSlot slot;
    slot.name = QStringLiteral("Stone");
    slot.baseColorTexture.assetIndex = 0;
    slot.normalTexture.assetIndex = 1;
    slot.roughnessTexture.assetIndex = 2;
    slot.roughnessTexture.channel = MeshIOTextureChannel::G;
    slot.metallicTexture.assetIndex = 2;
    slot.metallicTexture.channel = MeshIOTextureChannel::B;
    slot.roughnessFactor = 0.4f;
    slot.metallicFactor = 0.9f;

    const auto makeLayer = [&](Document &doc) -> Document::MeshEntry & {
        using M = vcg::tri::io::Mask;
        const int i = doc.addMesh(quad, QStringLiteral("stone"), M::IOM_VERTCOORD | M::IOM_FACEINDEX | M::IOM_WEDGTEXCOORD);
        Document::MeshEntry &entry = doc.mesh(i);
        entry.textureAssets = { TextureAssociationUtils::makeTextureAssetFromImage(base, QStringLiteral("base.png")),
            TextureAssociationUtils::makeTextureAssetFromImage(normal, QStringLiteral("normal.png")),
            TextureAssociationUtils::makeTextureAssetFromImage(orm, QStringLiteral("orm.png")) };
        entry.materialSet.entries = { slot };
        return entry;
    };

    // A quarter turn about the centre: new (u, v) = (1 - v, u).
    Document doc;
    Document::MeshEntry &entry = makeLayer(doc);
    const auto old = TextureResampling::captureParametrization(entry.mesh);
    for (VCGFace &f : entry.mesh.face)
        for (int k = 0; k < 3; ++k) {
            const vcg::Point2f p = f.WT(k).P();
            f.WT(k).P() = vcg::Point2f(1 - p[1], p[0]);
        }
    TextureResampling::Report report;
    QString error;
    QVERIFY2(TextureResampling::resampleMaterials(entry, old, {}, report, error), qPrintable(error));
    QVERIFY(report.exactTexels > 0);
    QCOMPARE(report.sampledTexels, qint64(0));
    const MeshIOMaterialSlot &back = entry.materialSet.entries[0];
    QCOMPARE(back.name, QStringLiteral("Stone"));
    QCOMPARE(back.roughnessFactor, 0.4f);
    QCOMPARE(back.metallicFactor, 0.9f);
    QCOMPARE(back.baseColorTexture.assetIndex, 0);
    QCOMPARE(back.roughnessTexture.assetIndex, back.metallicTexture.assetIndex);
    QCOMPARE(back.roughnessTexture.channel, MeshIOTextureChannel::G);
    QCOMPARE(back.metallicTexture.channel, MeshIOTextureChannel::B);
    // Texel (x, y) of the new image, rows from the bottom, is texel (y, n - 1 - x) of the old one.
    const auto at = [n](const QImage &image, int x, int y) { return image.pixel(x, n - 1 - y); };
    const QImage &newBase = entry.textureAssets[size_t(back.baseColorTexture.assetIndex)].image;
    const QImage &newNormal = entry.textureAssets[size_t(back.normalTexture.assetIndex)].image;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            QCOMPARE(at(newBase, x, y), at(base, y, n - 1 - x));
            // The new tangent is the old bitangent turned back: x' = -y, y' = x.
            const QRgb o = at(normal, y, n - 1 - x);
            QCOMPARE(at(newNormal, x, y), qRgba(255 - qGreen(o), qRed(o), qBlue(o), qAlpha(o)));
        }

    // Scaled by 1.5: no texel centre lands on one, so the images are sampled.
    Document scaledDoc;
    Document::MeshEntry &scaled = makeLayer(scaledDoc);
    const auto before = TextureResampling::captureParametrization(scaled.mesh);
    for (VCGFace &f : scaled.mesh.face)
        for (int k = 0; k < 3; ++k)
            f.WT(k).P() = f.WT(k).P() / 1.5f;
    TextureResampling::Report scaledReport;
    QVERIFY2(TextureResampling::resampleMaterials(scaled, before, {}, scaledReport, error), qPrintable(error));
    QVERIFY(scaledReport.sampledTexels > 0);
}

// A layer whose first texture exists only in memory -- what Texture Defragmentation leaves --
// and whose second has a file of its own. Saving writes the first next to the mesh in every
// format, whatever the options, and refers to or copies the second; reopening finds both, on
// the faces that use them. PLY used to write the first only with "copy textures", and to give
// face 0 the second texture's file, because mesh.textures leaves out textures with no file.
// The name has a space, which vcglib's PLY and OBJ readers cannot take: the file written
// for it has none.
void DocumentTests::savingWritesTheTexturesNoFileHolds()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QImage red(4, 4, QImage::Format_RGBA8888);
    red.fill(Qt::red);
    QImage blue(4, 4, QImage::Format_RGBA8888);
    blue.fill(Qt::blue);
    const QString bluePath = dir.filePath(QStringLiteral("blue.png"));
    QVERIFY(blue.save(bluePath));

    VCGMesh mesh;
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0, 0, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(1, 0, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0, 1, 0));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(1, 1, 0));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(1), size_t(3), size_t(2));
    mesh.face.EnableWedgeTexCoord();
    for (int f = 0; f < 2; ++f)
        for (int corner = 0; corner < 3; ++corner) {
            mesh.face[size_t(f)].WT(corner).U() = 0.5f;
            mesh.face[size_t(f)].WT(corner).V() = 0.5f;
            mesh.face[size_t(f)].WT(corner).N() = short(f);
        }

    Document doc;
    const int index = doc.addMesh(mesh, QStringLiteral("defragmented"), vcg::tri::io::Mask::IOM_WEDGTEXCOORD);
    TextureAssociationUtils::resetTextureAssociations(doc.mesh(index), {
        TextureAssociationUtils::makeTextureAssetFromImage(red, QStringLiteral("atlas image.png")),
        TextureAssociationUtils::makeTextureAssetFromPath(bluePath) });
    QCOMPARE(doc.meshTextureStoredState(index, 0), Document::StoredState::NotStored);
    QCOMPARE(doc.meshTextureStoredState(index, 1), Document::StoredState::Stored);

    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_WEDGTEXCOORD;
    for (const QString &ext : { QStringLiteral("ply"), QStringLiteral("obj"), QStringLiteral("gltf"),
                                QStringLiteral("3mf") }) {
        QVERIFY(QDir(dir.path()).mkpath(ext));
        const QString path = dir.filePath(ext + QStringLiteral("/saved.") + ext);
        Document saving;
        const int i = saving.addMesh(doc.mesh(index).mesh, QStringLiteral("defragmented"),
                                     vcg::tri::io::Mask::IOM_WEDGTEXCOORD);
        TextureAssociationUtils::resetTextureAssociations(saving.mesh(i), doc.mesh(index).textureAssets);
        QCOMPARE(saving.saveMesh(i, path, options), 0);
        QCOMPARE(saving.meshStoredState(i), Document::StoredState::Stored);
        QCOMPARE(saving.meshTextureStoredState(i, 0), Document::StoredState::Stored);

        Document reopened;
        QCOMPARE(reopened.loadMesh(path), 0);
        const VCGMesh &loaded = reopened.mesh(0).mesh;
        for (int f = 0; f < 2; ++f) {
            QImage image;
            QString error;
            QVERIFY2(TextureAssociationUtils::loadAssociatedTextureImage(
                         reopened.mesh(0), loaded.face[size_t(f)].cWT(0).N(), image, error),
                     qPrintable(ext + QStringLiteral(": ") + error));
            QCOMPARE(image.pixelColor(0, 0), f == 0 ? QColor(Qt::red) : QColor(Qt::blue));
        }
    }

    // Saved twice, the texture with no file is written once, as atlas_image_1.png beside the
    // atlas_image.png the loop wrote: the first save recorded where it went.
    const QString twice = dir.filePath(QStringLiteral("ply/twice.ply"));
    QCOMPARE(doc.saveMesh(index, twice, options), 0);
    QCOMPARE(doc.saveMesh(index, twice, options), 0);
    QCOMPARE(QDir(dir.filePath(QStringLiteral("ply"))).entryList({ QStringLiteral("atlas_image*.png") }).size(), 2);
}

// Saving to a new file makes it the layer's file, as in any document application, and the
// label follows when it was the old file's name. That is a fact about the disk: undo does not
// take it back, and undoing past the save shows the layer changed, redoing shows it saved.
void DocumentTests::savingNamesTheLayersFileAndUndoKeepsIt()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString first = dir.filePath(QStringLiteral("first.ply"));
    const QString second = dir.filePath(QStringLiteral("second.ply"));
    {
        Document writer;
        addTinyMesh(writer, QStringLiteral("tiny"));
        QCOMPARE(writer.saveMesh(0, first), 0);
    }

    Document doc;
    QCOMPARE(doc.loadMesh(first), 0);
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Stored);
    doc.markMeshMaterialChanged(0);
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Changed);

    QCOMPARE(doc.saveMesh(0, second), 0);
    QCOMPARE(doc.mesh(0).sourcePath, QFileInfo(second).absoluteFilePath());
    QCOMPARE(doc.mesh(0).name, QStringLiteral("second.ply"));
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Stored);

    QVERIFY(doc.undo());
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Changed);
    QCOMPARE(doc.mesh(0).sourcePath, QFileInfo(second).absoluteFilePath());
    QVERIFY(doc.redo());
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Stored);

    // A selection counts: PLY keeps it, and a project re-saving changed layers needs to see it.
    doc.mesh(0).mesh.face[0].SetS();
    doc.markMeshSelectionChanged(0);
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Changed);

    // A layer made in memory has no file until it is saved.
    addTinyMesh(doc, QStringLiteral("generated"));
    QCOMPARE(doc.meshStoredState(1), Document::StoredState::NotStored);
}

// Save Texture writes one texture in the format its suffix names, and the texture then lives in
// that file. The layer's mesh file still names the old one, so the layer differs from its
// file until it is saved too; saving the texture over its own file changes nothing else.
// Save Plane Image does the same for a raster plane.
void DocumentTests::savingOneTextureOrPlaneNamesItsFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Document doc;
    addTinyMesh(doc, QStringLiteral("tiny"));
    doc.mesh(0).mesh.face.EnableWedgeTexCoord();
    QImage red(4, 4, QImage::Format_RGB32);
    red.fill(Qt::red);
    TextureAssociationUtils::resetTextureAssociations(
        doc.mesh(0), { TextureAssociationUtils::makeTextureAssetFromImage(red, QStringLiteral("atlas.png")) });
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_WEDGTEXCOORD;
    QCOMPARE(doc.saveMesh(0, dir.filePath(QStringLiteral("tiny.ply")), options), 0);
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Stored);

    const QString jpeg = dir.filePath(QStringLiteral("atlas.jpg"));
    QString error;
    QVERIFY2(doc.saveMeshTexture(0, 0, jpeg, &error), qPrintable(error));
    QCOMPARE(QImageReader(jpeg).format(), QByteArray("jpeg"));
    QCOMPARE(Document::meshTextureSourcePath(doc.mesh(0), 0), QDir::toNativeSeparators(jpeg));
    QCOMPARE(doc.meshTextureStoredState(0, 0), Document::StoredState::Stored);
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Changed);

    QCOMPARE(doc.saveMesh(0, dir.filePath(QStringLiteral("tiny.ply")), options), 0);
    QVERIFY(doc.saveMeshTexture(0, 0, jpeg));
    QCOMPARE(doc.meshStoredState(0), Document::StoredState::Stored);
    QVERIFY(!doc.saveMeshTexture(0, 1, jpeg, &error));

    QImage photo(8, 4, QImage::Format_RGBA8888);
    photo.fill(Qt::green);
    const int raster = doc.addRasterImage(photo, QStringLiteral("photo"));
    QCOMPARE(doc.rasterPlaneStoredState(raster, 0), Document::StoredState::NotStored);
    const QString tiff = dir.filePath(QStringLiteral("photo.tif"));
    QVERIFY2(doc.saveRasterPlaneImage(raster, 0, tiff, &error), qPrintable(error));
    QCOMPARE(QImageReader(tiff).format(), QByteArray("tiff"));
    QCOMPARE(doc.rasterPlaneStoredState(raster, 0), Document::StoredState::Stored);
}

void DocumentTests::savePlyPreservesWedgeTexcoordsWhenVertexTexcoordsExist()
{
    VCGMesh mesh;

    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(1.0f, 0.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, VCGMesh::CoordType(0.0f, 1.0f, 0.0f));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    mesh.vert.EnableTexCoord();
    mesh.face.EnableWedgeTexCoord();

    // Deliberately make vertex UVs different from wedge UVs. ASCII VCGLib PLY
    // export can otherwise accidentally write VT values in the face texcoord list.
    mesh.vert[0].T().U() = 0.9f;
    mesh.vert[0].T().V() = 0.9f;
    mesh.vert[1].T().U() = 0.8f;
    mesh.vert[1].T().V() = 0.8f;
    mesh.vert[2].T().U() = 0.7f;
    mesh.vert[2].T().V() = 0.7f;
    mesh.face[0].WT(0).U() = 0.1f;
    mesh.face[0].WT(0).V() = 0.2f;
    mesh.face[0].WT(1).U() = 0.3f;
    mesh.face[0].WT(1).V() = 0.4f;
    mesh.face[0].WT(2).U() = 0.5f;
    mesh.face[0].WT(2).V() = 0.6f;
    QVERIFY(vcg::tri::HasPerVertexTexCoord(mesh));
    QVERIFY(vcg::tri::HasPerWedgeTexCoord(mesh));

    Document doc;
    const int meshIndex = doc.addMesh(
        mesh,
        QStringLiteral("wedge_uv"),
        vcg::tri::io::Mask::IOM_VERTCOORD
            | vcg::tri::io::Mask::IOM_FACEINDEX
            | vcg::tri::io::Mask::IOM_VERTTEXCOORD
            | vcg::tri::io::Mask::IOM_WEDGTEXCOORD);
    QVERIFY(meshIndex >= 0);
    QVERIFY(vcg::tri::HasPerVertexTexCoord(doc.mesh(meshIndex).mesh));
    QVERIFY(vcg::tri::HasPerWedgeTexCoord(doc.mesh(meshIndex).mesh));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plyPath = dir.filePath(QStringLiteral("wedge_uv.ply"));

    MeshIOSaveOptions options;
    options.binary = false;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
        | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_WEDGTEXCOORD;
    QCOMPARE(doc.saveMesh(meshIndex, plyPath, options), 0);

    QFile plyFile(plyPath);
    QVERIFY(plyFile.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString ply = QString::fromUtf8(plyFile.readAll());
    QVERIFY2(
        ply.contains(QStringLiteral("property list uchar float texcoord")),
        qPrintable(ply));
    QVERIFY(ply.contains(QStringLiteral("6 0.100000 0.200000 0.300000 0.400000 0.500000 0.600000")));
    QVERIFY(!ply.contains(QStringLiteral("0.900000 0.900000")));
}

void DocumentTests::savePolygonalFormatsHonorFauxEdgesAndTriangulationOption()
{
    const int objCapability = vcg::tri::io::ExporterOBJ<VCGMesh>::GetExportMaskCapability();
    QVERIFY(objCapability & vcg::tri::io::Mask::IOM_VERTCOORD);
    QVERIFY(objCapability & vcg::tri::io::Mask::IOM_FACEINDEX);

    VCGMesh mesh;
    mesh.face.EnableWedgeTexCoord();
    for (const VCGMesh::CoordType &point : {
             VCGMesh::CoordType(0, 0, 0), VCGMesh::CoordType(1, 0, 0),
             VCGMesh::CoordType(1, 1, 0), VCGMesh::CoordType(0, 1, 0) })
        vcg::tri::Allocator<VCGMesh>::AddVertex(mesh, point);
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(1), size_t(2));
    vcg::tri::Allocator<VCGMesh>::AddFace(mesh, size_t(0), size_t(2), size_t(3));
    mesh.face[0].SetF(2);
    mesh.face[1].SetF(0);

    const std::array<vcg::Point2f, 4> uv = {
        vcg::Point2f(0, 0), vcg::Point2f(1, 0), vcg::Point2f(1, 1), vcg::Point2f(0, 1)
    };
    const std::array<int, 3> secondFaceUV = { 0, 2, 3 };
    for (int corner = 0; corner < 3; ++corner) {
        mesh.face[0].WT(corner).P() = uv[size_t(corner)];
        mesh.face[1].WT(corner).P() = uv[size_t(secondFaceUV[size_t(corner)])];
    }

    Document doc;
    const int meshIndex = doc.addMesh(
        mesh,
        QStringLiteral("textured_quad"),
        vcg::tri::io::Mask::IOM_WEDGTEXCOORD
            | vcg::tri::io::Mask::IOM_BITPOLYGONAL);
    QVERIFY(meshIndex >= 0);
    QCOMPARE(doc.mesh(meshIndex).polygonFaceCount, 1);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("quad.obj"));
    MeshIOSaveOptions options;
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
        | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_WEDGTEXCOORD
        | vcg::tri::io::Mask::IOM_BITPOLYGONAL;
    QCOMPARE(doc.saveMesh(meshIndex, path, options), 0);
    QFile obj(path);
    QVERIFY(obj.open(QIODevice::ReadOnly));
    QVERIFY(obj.readAll().contains("# Faces: 1"));

    const QString trianglePath = dir.filePath(QStringLiteral("quad_triangles.obj"));
    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
        | vcg::tri::io::Mask::IOM_FACEINDEX;
    QCOMPARE(doc.saveMesh(meshIndex, trianglePath, options), 0);
    QFile triangleObj(trianglePath);
    QVERIFY(triangleObj.open(QIODevice::ReadOnly));
    const QByteArray triangleData = triangleObj.readAll();
    QVERIFY(triangleData.contains("# Faces: 2"));
    QCOMPARE(triangleData.count("\nf "), 2);

    Document loaded;
    loaded.setPreferredImportPluginForExtension(QStringLiteral("obj"), QStringLiteral("io_vcg"));
    QCOMPARE(loaded.loadMesh(path), 0);
    QCOMPARE(loaded.mesh(0).polygonFaceCount, 1);
    const VCGMesh &roundTrip = loaded.mesh(0).mesh;
    QCOMPARE(roundTrip.FN(), 2);
    int fauxEdges = 0;
    for (const VCGFace &face : roundTrip.face) {
        for (int corner = 0; corner < 3; ++corner) {
            const int vertex = int(face.cV(corner) - roundTrip.vert.data());
            QCOMPARE(face.cWT(corner).U(), uv[size_t(vertex)].X());
            QCOMPARE(face.cWT(corner).V(), uv[size_t(vertex)].Y());
            fauxEdges += face.IsF(corner) ? 1 : 0;
        }
    }
    QCOMPARE(fauxEdges, 2);

    const auto checkPly = [&](bool binary, bool polygonal) {
        options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
            | vcg::tri::io::Mask::IOM_FACEINDEX
            | vcg::tri::io::Mask::IOM_WEDGTEXCOORD
            | (polygonal ? vcg::tri::io::Mask::IOM_BITPOLYGONAL : 0);
        options.binary = binary;
        const QString plyPath = dir.filePath(
            QStringLiteral("quad_%1_%2.ply")
                .arg(binary ? QStringLiteral("binary") : QStringLiteral("ascii"))
                .arg(polygonal ? QStringLiteral("polygon") : QStringLiteral("triangles")));
        QCOMPARE(doc.saveMesh(meshIndex, plyPath, options), 0);
        QFile ply(plyPath);
        QVERIFY(ply.open(QIODevice::ReadOnly));
        const QByteArray data = ply.readAll();
        QVERIFY(data.contains(binary ? "format binary_little_endian 1.0" : "format ascii 1.0"));
        QVERIFY(data.contains(polygonal ? "element face 1\n" : "element face 2\n"));

        Document loadedPly;
        loadedPly.setPreferredImportPluginForExtension(QStringLiteral("ply"), QStringLiteral("io_vcg"));
        QCOMPARE(loadedPly.loadMesh(plyPath), 0);
        QCOMPARE(loadedPly.mesh(0).polygonFaceCount, polygonal ? 1 : -1);
        const VCGMesh &plyMesh = loadedPly.mesh(0).mesh;
        QCOMPARE(plyMesh.FN(), 2);
        int plyFauxEdges = 0;
        for (const VCGFace &face : plyMesh.face)
            for (int corner = 0; corner < 3; ++corner) {
                const int vertex = int(face.cV(corner) - plyMesh.vert.data());
                QCOMPARE(face.cWT(corner).U(), uv[size_t(vertex)].X());
                QCOMPARE(face.cWT(corner).V(), uv[size_t(vertex)].Y());
                plyFauxEdges += face.IsF(corner) ? 1 : 0;
            }
        QCOMPARE(plyFauxEdges, polygonal ? 2 : 0);
    };
    checkPly(false, true);
    checkPly(false, false);
    checkPly(true, true);
    checkPly(true, false);

    options.mask = vcg::tri::io::Mask::IOM_VERTCOORD
        | vcg::tri::io::Mask::IOM_FACEINDEX
        | vcg::tri::io::Mask::IOM_BITPOLYGONAL;
    const QString polygonOffPath = dir.filePath(QStringLiteral("quad.off"));
    QCOMPARE(doc.saveMesh(meshIndex, polygonOffPath, options), 0);
    QFile polygonOff(polygonOffPath);
    QVERIFY(polygonOff.open(QIODevice::ReadOnly));
    QVERIFY(polygonOff.readAll().contains("OFF\n4 1 0\n"));

    options.mask &= ~vcg::tri::io::Mask::IOM_BITPOLYGONAL;
    const QString triangleOffPath = dir.filePath(QStringLiteral("quad_triangles.off"));
    QCOMPARE(doc.saveMesh(meshIndex, triangleOffPath, options), 0);
    QFile triangleOff(triangleOffPath);
    QVERIFY(triangleOff.open(QIODevice::ReadOnly));
    QVERIFY(triangleOff.readAll().contains("OFF\n4 2 0\n"));
}

void DocumentTests::benchmarkLoadMesh()
{
    const QString path = QStringLiteral(TEST_SOURCE_DIR "/tests/data/simple.off");
    int err = -1;

    QBENCHMARK {
        Document doc;
        err = doc.loadMesh(path);
    }

    QCOMPARE(err, 0);
}

QTEST_MAIN(DocumentTests)
#include "test_document.moc"
