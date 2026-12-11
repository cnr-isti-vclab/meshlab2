#include "plugins/filter_image_comparison/imagecomparison.h"

#include "document.h"
#include "textureassociationutils.h"
#include "pfmwriter.h"

#include <QFile>
#include <QTemporaryDir>
#include <QSaveFile>
#include <QTest>
#include <cmath>

class ImageComparisonTest : public QObject
{
    Q_OBJECT
private slots:
    void identicalAndKnownError();
    void maskedNeighborsAndAlpha();
    void invalidInputsLeaveOutputUntouched();
    void documentRasterAndTextureFilters();
    void pfmUsesSnapshotByteOrder();
};

void ImageComparisonTest::identicalAndKnownError()
{
    QImage a(32,32,QImage::Format_RGBA8888); a.fill(QColor(0,0,0));
    QImage b=a.copy(); b.setPixelColor(16,16,QColor(255,255,255));
    ImageComparison::Result result; QString error;
    QVERIFY2(ImageComparison::compare(a,b,{},ImageComparison::Metric::AbsoluteDifference,result,&error),qPrintable(error));
    QCOMPARE(result.summary.value("validPixels").toULongLong(),qulonglong(1024));
    QCOMPARE(result.map[16*32+16],1.f);
    QVERIFY(std::abs(result.summary.value("mse").toDouble()-1./1024)<1e-10);
    QVERIFY(std::abs(result.summary.value("rmse").toDouble()-1./32)<1e-10);
    QVERIFY(std::abs(result.summary.value("psnr").toDouble()-10*std::log10(1024.))<1e-7);
    // An error counts the pixels above the threshold: here only the white one.
    QCOMPARE(result.summary.value("worseThanThreshold").toULongLong(),qulonglong(1));
    QVERIFY2(ImageComparison::compare(a,a,{},ImageComparison::Metric::Ssim,result,&error),qPrintable(error));
    QVERIFY(std::abs(result.summary.value("mean").toDouble()-1.)<1e-5);
    QVERIFY(std::isinf(result.summary.value("psnr").toDouble()));
    // A similarity counts the pixels below it: identical images have none, even at 0.99,
    // and the white pixel lowers the similarity only within its window.
    QVERIFY2(ImageComparison::compare(a,a,{},ImageComparison::Metric::Ssim,result,&error,0.99),qPrintable(error));
    QCOMPARE(result.summary.value("worseThanThreshold").toULongLong(),qulonglong(0));
    QVERIFY2(ImageComparison::compare(a,b,{},ImageComparison::Metric::Ssim,result,&error,0.99),qPrintable(error));
    const qulonglong dissimilar=result.summary.value("worseThanThreshold").toULongLong();
    QVERIFY(dissimilar>0 && dissimilar<=qulonglong(11*11));
}

void ImageComparisonTest::maskedNeighborsAndAlpha()
{
    QImage a(32,32,QImage::Format_RGBA8888); a.fill(QColor(100,100,100));
    QImage b=a.copy(); b.setPixelColor(16,16,QColor(255,0,0));
    QImage mask(32,32,QImage::Format_Grayscale8); mask.fill(255);
    mask.setPixelColor(16,16,Qt::black);
    ImageComparison::Result result; QString error;
    QVERIFY2(ImageComparison::compare(a,b,mask,ImageComparison::Metric::Ssim,result,&error),qPrintable(error));
    QVERIFY(std::abs(result.summary.value("mean").toDouble()-1.)<1e-5);
    QCOMPARE(result.mask.constScanLine(16)[16],uchar(0));
    QVERIFY(std::isnan(result.map[16*32+16]));
    // Even a valid foreground pixel is excluded if too little of its Gaussian window is valid.
    mask.fill(0); mask.setPixelColor(16,16,Qt::white);
    QVERIFY(!ImageComparison::compare(a,b,mask,ImageComparison::Metric::Ssim,result,&error));
    mask.fill(255); b.setPixelColor(16,16,QColor(255,0,0,0));
    QVERIFY2(ImageComparison::compare(a,b,mask,ImageComparison::Metric::AbsoluteDifference,result,&error),qPrintable(error));
    QCOMPARE(result.summary.value("validPixels").toULongLong(),qulonglong(1023));
    QCOMPARE(result.summary.value("mse").toDouble(),0.);
}

void ImageComparisonTest::invalidInputsLeaveOutputUntouched()
{
    QImage a(32,32,QImage::Format_RGB32); a.fill(Qt::black);
    QImage mask(32,32,QImage::Format_Grayscale8); mask.fill(0);
    ImageComparison::Result result; result.summary.insert("sentinel",42); QString error;
    QVERIFY(!ImageComparison::compare(a,a,mask,ImageComparison::Metric::AbsoluteDifference,result,&error));
    QVERIFY(!error.isEmpty()); QCOMPARE(result.summary.value("sentinel").toInt(),42);
    QImage wrong(2,2,QImage::Format_RGB32);
    QVERIFY(!ImageComparison::compare(a,wrong,{},ImageComparison::Metric::AbsoluteDifference,result,&error));
    QVERIFY(!ImageComparison::compare(a,a,wrong,ImageComparison::Metric::Ssim,result,&error));
    QImage floating(32,32,QImage::Format_RGBA32FPx4);
    QVERIFY(!ImageComparison::compare(floating,a,{},ImageComparison::Metric::Ssim,result,&error));
}

void ImageComparisonTest::documentRasterAndTextureFilters()
{
    Document doc;
    QImage a(32,32,QImage::Format_RGB32); a.fill(Qt::black);
    QImage b=a.copy(); b.setPixelColor(16,16,Qt::white);
    QCOMPARE(doc.addRasterImage(a,"reference"),0);
    QCOMPARE(doc.addRasterImage(b,"test"),1);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const QString pfm=directory.filePath("map.pfm");
    const QString maskFile=directory.filePath("mask.png");
    MeshFilterParameterValues params;
    params.insert("referenceRaster",1); params.insert("testRaster",2); params.insert("mapFile",pfm); params.insert("maskFile",maskFile);
    auto result=doc.runFilter("meshlab2.filter.image_comparison::measure_raster_image_difference",params);
    QVERIFY2(result.success,qPrintable(result.errorMessage));
    QVERIFY(result.scalarImagePreview);
    QCOMPARE(result.scalarImagePreview->reference.size(),QSize(32,32));
    QCOMPARE(result.scalarImagePreview->values[16*32+16],1.f);
    QCOMPARE(result.scalarImagePreview->validMask.constScanLine(16)[16],uchar(255));
    QVERIFY(result.infoMessages.join(" ").contains("RMSE"));
    QVERIFY(result.infoMessages.join(" ").contains("PSNR"));
    QVERIFY(std::abs(result.outputValues.value("mse").toDouble()-1./1024)<1e-10);
    QFile file(pfm); QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray bytes=file.readAll();
    const QByteArray header("Pf\n32 32\n-1.0\n");
    QVERIFY(bytes.startsWith(header));
    QCOMPARE(bytes.size(),header.size()+32*32*int(sizeof(float)));
    QImage outputMask(maskFile); QCOMPARE(outputMask.size(),QSize(32,32));
    QCOMPARE(qGray(outputMask.pixel(16,16)),255);
    VCGMesh mesh;
    QCOMPARE(doc.addMesh(mesh,"reference"),0); QCOMPARE(doc.addMesh(mesh,"test"),1);
    doc.mesh(0).textureAssets.push_back(TextureAssociationUtils::makeTextureAssetFromImage(a,"a.png"));
    doc.mesh(1).textureAssets.push_back(TextureAssociationUtils::makeTextureAssetFromImage(b,"b.png"));
    TextureAssociationUtils::rebuildLegacyTextureAssociation(doc.mesh(0));
    TextureAssociationUtils::rebuildLegacyTextureAssociation(doc.mesh(1));
    MeshFilterParameterValues texture;
    texture.insert("referenceMesh",0); texture.insert("referenceTexture",1);
    texture.insert("testMesh",1); texture.insert("testTexture",1);
    result=doc.runFilter("meshlab2.filter.image_comparison::measure_texture_difference",texture);
    QVERIFY2(result.success,qPrintable(result.errorMessage));
    QVERIFY(std::abs(result.outputValues.value("mse").toDouble()-1./1024)<1e-10);
    // The filter must see unsaved changes in memory, not reload the backing file.
    doc.mesh(1).textureAssets.front().image=a;
    result=doc.runFilter("meshlab2.filter.image_comparison::measure_texture_difference",texture);
    QVERIFY2(result.success,qPrintable(result.errorMessage));
    QCOMPARE(result.outputValues.value("mse").toDouble(),0.);
}

void ImageComparisonTest::pfmUsesSnapshotByteOrder()
{
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const QString path=directory.filePath("depth.pfm");
    QSaveFile out(path); QString error;
    QVERIFY2(writePfm(out,QSize(2,2),1,{1.f,2.f,3.f,4.f},&error),qPrintable(error));
    QVERIFY(out.commit());
    QFile file(path); QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(),QByteArray("Pf\n2 2\n-1.0\n") + QByteArray::fromHex("00004040000080400000803f00000040"));
    const QString rgbPath=directory.filePath("normals.pfm");
    QSaveFile rgb(rgbPath);
    QVERIFY2(writePfm(rgb,QSize(1,1),3,{1.f,2.f,3.f},&error),qPrintable(error));
    QVERIFY(rgb.commit());
    QFile rgbFile(rgbPath); QVERIFY(rgbFile.open(QIODevice::ReadOnly));
    QCOMPARE(rgbFile.readAll(),QByteArray("PF\n1 1\n-1.0\n") + QByteArray::fromHex("0000803f0000004000004040"));
}

QTEST_GUILESS_MAIN(ImageComparisonTest)
#include "test_imagecomparison.moc"
