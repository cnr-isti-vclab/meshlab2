#include "imagecomparisonfilterplugin.h"
#include "imagecomparison.h"
#include "document.h"
#include "meshfilterpluginmanager.h"
#include "pfmwriter.h"
#include "textureassociationutils.h"

#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QSaveFile>

namespace {
MeshFilterRunResult fail(const QString &message) { return {false, false, message}; }

// Read the raster's live current plane, decoding it through the document when necessary.
QImage rasterImage(Document &doc, int oneBased, QString &error)
{
    const int index=oneBased-1;
    if (index<0 || index>=doc.rasterCount()) { error=QObject::tr("Raster %1 is not present; choose a number from 1 to %2.").arg(oneBased).arg(doc.rasterCount()); return {}; }
    auto &raster=doc.raster(index);
    RasterPlane *plane=raster.currentPlane();
    if (!plane) { error=QObject::tr("Raster '%1' has no current image plane.").arg(raster.name); return {}; }
    Document::ensureRasterPlaneImage(raster,*plane);
    if (plane->image.isNull()) error=QObject::tr("Cannot load the current plane of raster '%1'.").arg(raster.name);
    return plane->image;
}

// The texture selector is one-based; the association utility reads live images first.
QImage textureImage(Document &doc, int meshIndex, int oneBased, QString &error)
{
    if (meshIndex<0 || meshIndex>=doc.meshCount()) { error=QObject::tr("Choose a mesh layer for each texture."); return {}; }
    QImage image;
    if (oneBased<=0) { error=QObject::tr("Choose a texture."); return {}; }
    TextureAssociationUtils::loadAssociatedTextureImage(doc.mesh(meshIndex),oneBased-1,image,error);
    return image;
}
}

QString ImageComparisonFilterPlugin::pluginId() const { return QStringLiteral("meshlab2.filter.image_comparison"); }
QString ImageComparisonFilterPlugin::name() const { return QStringLiteral("Image Comparison"); }

MeshFilterRunResult ImageComparisonFilterPlugin::runFilter(const QString &id, const FilterParams &params, Document &doc) const
{
    QString error; QImage first, second; QString referenceName, testName;
    if (id==QLatin1String("measure_raster_image_difference")) {
        first=rasterImage(doc,params.getInt("referenceRaster"),error); if (first.isNull()) return fail(error);
        second=rasterImage(doc,params.getInt("testRaster"),error); if (second.isNull()) return fail(error);
        referenceName=doc.raster(params.getInt("referenceRaster")-1).name;
        testName=doc.raster(params.getInt("testRaster")-1).name;
    } else if (id==QLatin1String("measure_texture_difference")) {
        first=textureImage(doc,params.getMesh("referenceMesh"),params.getTextureRef("referenceTexture"),error); if (first.isNull()) return fail(error);
        second=textureImage(doc,params.getMesh("testMesh"),params.getTextureRef("testTexture"),error); if (second.isNull()) return fail(error);
        referenceName=doc.mesh(params.getMesh("referenceMesh")).name + QStringLiteral(" / ")
            + Document::meshTextureDisplayName(doc.mesh(params.getMesh("referenceMesh")),params.getTextureRef("referenceTexture")-1);
        testName=doc.mesh(params.getMesh("testMesh")).name + QStringLiteral(" / ")
            + Document::meshTextureDisplayName(doc.mesh(params.getMesh("testMesh")),params.getTextureRef("testTexture")-1);
    } else return fail(QObject::tr("Unknown image comparison filter."));
    QImage mask;
    const QString maskPath=params.getFileOpen("mask");
    if (!maskPath.isEmpty()) { QImageReader reader(maskPath); mask=reader.read(); if (mask.isNull()) return fail(reader.errorString()); }
    ImageComparison::Result comparison;
    const bool isSsim=params.getEnum("metric")==QLatin1String("ssim");
    if (!ImageComparison::compare(first,second,mask,isSsim ? ImageComparison::Metric::Ssim : ImageComparison::Metric::AbsoluteDifference,comparison,&error,params.getDouble("threshold"))) return fail(error);
    const QString path=params.getFileSave("mapFile"), maskOutput=params.getFileSave("maskFile");
    if (!path.isEmpty() && !maskOutput.isEmpty() && QFileInfo(path).absoluteFilePath()==QFileInfo(maskOutput).absoluteFilePath())
        return fail(QObject::tr("The map and mask need different output paths."));
    QSaveFile mapFile(path), maskFile(maskOutput);
    if (!path.isEmpty() && !writePfm(mapFile,comparison.size,1,comparison.map,&error))
        return fail(QObject::tr("Cannot write difference map '%1': %2").arg(path,error));
    if (!maskOutput.isEmpty()) {
        if (!maskFile.open(QIODevice::WriteOnly)) return fail(maskFile.errorString());
        QImageWriter writer(&maskFile,"png");
        if (!writer.write(comparison.mask)) return fail(QObject::tr("Cannot write mask '%1': %2").arg(maskOutput,writer.errorString()));
    }
    if (!path.isEmpty() && !mapFile.commit()) return fail(QObject::tr("Cannot save difference map '%1': %2").arg(path,mapFile.errorString()));
    if (!maskOutput.isEmpty() && !maskFile.commit()) return fail(QObject::tr("Cannot save mask '%1': %2. The map, if requested, was already saved.").arg(maskOutput,maskFile.errorString()));
    MeshFilterRunResult result; result.success=true;
    auto preview=std::make_shared<MeshFilterScalarImagePreview>();
    preview->reference=first;
    preview->test=second;
    preview->validMask=comparison.mask;
    preview->values=std::move(comparison.map);
    preview->referenceName=referenceName;
    preview->testName=testName;
    preview->valueName=isSsim ? QObject::tr("SSIM similarity") : QObject::tr("Absolute color difference");
    preview->summary=comparison.summary;
    result.scalarImagePreview=std::move(preview);
    result.outputValues=comparison.summary;
    result.outputValues.insert(QStringLiteral("metric"),isSsim ? QStringLiteral("ssim") : QStringLiteral("absolute_difference"));
    result.outputValues.insert(QStringLiteral("domain"),QStringLiteral("encoded_srgb"));
    result.outputValues.insert(QStringLiteral("reference"),referenceName);
    result.outputValues.insert(QStringLiteral("test"),testName);
    result.outputValues.insert(QStringLiteral("width"),comparison.size.width());
    result.outputValues.insert(QStringLiteral("height"),comparison.size.height());
    result.outputValues.insert(QStringLiteral("inputMask"),maskPath);
    result.outputValues.insert(QStringLiteral("mapFile"),path);
    result.outputValues.insert(QStringLiteral("maskFile"),maskOutput);
    result.infoMessages << QObject::tr("RGB error (encoded sRGB, range 0–1): MAE %1, MSE %2, RMSE %3, PSNR %4 dB.")
        .arg(comparison.summary.value("mae").toDouble(),0,'g',8)
        .arg(comparison.summary.value("mse").toDouble(),0,'g',8)
        .arg(comparison.summary.value("rmse").toDouble(),0,'g',8)
        .arg(comparison.summary.value("psnr").toDouble(),0,'g',8);
    result.infoMessages << QObject::tr("Map: minimum %1, median %2, 95th percentile %3, maximum %4.")
        .arg(comparison.summary.value("minimum").toDouble(),0,'g',8)
        .arg(comparison.summary.value("median").toDouble(),0,'g',8)
        .arg(comparison.summary.value("percentile95").toDouble(),0,'g',8)
        .arg(comparison.summary.value("maximum").toDouble(),0,'g',8);
    result.infoMessages << QObject::tr("Map standard deviation %1, 99th percentile %2; %3 pixels %4 %5 (a fraction of %6).")
        .arg(comparison.summary.value("standardDeviation").toDouble(),0,'g',8)
        .arg(comparison.summary.value("percentile99").toDouble(),0,'g',8)
        .arg(comparison.summary.value("worseThanThreshold").toULongLong())
        .arg(isSsim ? QObject::tr("below") : QObject::tr("above"))
        .arg(comparison.summary.value("threshold").toDouble(),0,'g',6)
        .arg(comparison.summary.value("worseThanThresholdFraction").toDouble(),0,'g',6);
    result.infoMessages << QObject::tr("Channel MAE (red, green, blue): %1, %2, %3.")
        .arg(comparison.summary.value("redMae").toDouble(),0,'g',8)
        .arg(comparison.summary.value("greenMae").toDouble(),0,'g',8)
        .arg(comparison.summary.value("blueMae").toDouble(),0,'g',8);
    result.infoMessages << QObject::tr("Compared %1 valid pixels; mean %2. %3 pixels excluded.")
        .arg(comparison.summary.value("validPixels").toULongLong()).arg(comparison.summary.value("mean").toDouble(),0,'g',8)
        .arg(comparison.summary.value("excludedPixels").toULongLong());
    return result;
}
void registerImageComparisonFilterPlugin(MeshFilterPluginManager &manager)
{
    manager.registerPlugin(std::make_unique<ImageComparisonFilterPlugin>());
}
