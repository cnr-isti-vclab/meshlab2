#include "scalarimageviewdialog.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QTest>
#include <QWheelEvent>
#include <cmath>

class ScalarImageViewTests : public QObject
{
    Q_OBJECT
private slots:
    void displaysMapMaskAndControls();
};

void ScalarImageViewTests::displaysMapMaskAndControls()
{
    auto data=std::make_shared<MeshFilterScalarImagePreview>();
    data->reference=QImage(4,4,QImage::Format_RGB32); data->reference.fill(Qt::black);
    data->test=QImage(4,4,QImage::Format_RGB32); data->test.fill(Qt::white);
    data->validMask=QImage(4,4,QImage::Format_Grayscale8); data->validMask.fill(255);
    data->validMask.scanLine(0)[0]=0;
    data->values.assign(16,0.5f); data->values[0]=0.f; data->values[15]=1.f;
    data->referenceName="Reference"; data->testName="Test"; data->valueName="Difference";
    data->summary={{"minimum",0.},{"percentile99",1.},{"validPixels",15},{"excludedPixels",1},
                   {"mae",0.25},{"rmse",0.5},{"psnr",6.0206}};
    ScalarImageViewDialog dialog(data);
    dialog.setAttribute(Qt::WA_DeleteOnClose,false);
    dialog.resize(900,400); dialog.show();
    QCoreApplication::processEvents();
    auto *canvas=dialog.findChild<QWidget *>("comparisonCanvas");
    auto *lower=dialog.findChild<QDoubleSpinBox *>("minimum");
    auto *upper=dialog.findChild<QDoubleSpinBox *>("maximum");
    auto *scale=dialog.findChild<QLabel *>("scaleLabel");
    auto *pixel=dialog.findChild<QLabel *>("pixelValue");
    auto *summary=dialog.findChild<QLabel *>("summary");
    auto *automatic=dialog.findChild<QPushButton *>("autoRange");
    auto *fit=dialog.findChild<QPushButton *>("fit");
    QVERIFY(canvas && lower && upper && scale && pixel && summary && automatic && fit);
    QCOMPARE(lower->value(),0.); QCOMPARE(upper->value(),1.);
    QVERIFY(summary->text().contains("RMSE")); QVERIFY(summary->text().contains("PSNR"));
    QVERIFY(!dialog.findChild<QLabel *>("colorLegend")->pixmap().isNull());

    const double paneWidth=canvas->width()/3.;
    const double imageSide=std::min(paneWidth,double(canvas->height()-25));
    const double left=2*paneWidth+(paneWidth-imageSide)/2.;
    const double top=25+(canvas->height()-25-imageSide)/2.;
    const QPoint excluded(qRound(left+imageSide/8),qRound(top+imageSide/8));
    const QImage initial=canvas->grab().toImage();
    const QColor invalid=initial.pixelColor(qRound(excluded.x()*initial.devicePixelRatio()),
                                           qRound(excluded.y()*initial.devicePixelRatio()));
    QVERIFY(std::abs(invalid.red()-216)<=4 && std::abs(invalid.green()-37)<=4 && std::abs(invalid.blue()-178)<=4);
    QTest::mouseMove(canvas,excluded); QCoreApplication::processEvents();
    QVERIFY(pixel->text().contains("excluded"));
    const QPoint valid(qRound(left+imageSide*3/8),qRound(top+imageSide*3/8));
    QTest::mouseMove(canvas,valid); QCoreApplication::processEvents();
    QVERIFY(pixel->text().contains("0.5"));
    upper->setValue(0.75); QVERIFY(scale->text().contains("0.75"));
    const QImage rescaled=canvas->grab().toImage();
    QVERIFY(rescaled.pixelColor(qRound(valid.x()*rescaled.devicePixelRatio()),qRound(valid.y()*rescaled.devicePixelRatio()))
            != initial.pixelColor(qRound(valid.x()*initial.devicePixelRatio()),qRound(valid.y()*initial.devicePixelRatio())));
    QTest::mouseClick(automatic,Qt::LeftButton); QCOMPARE(upper->value(),1.);
    QCOMPARE(data->values[15],1.f);
    QWheelEvent wheel(QPointF(valid),QPointF(canvas->mapToGlobal(valid)),QPoint(),QPoint(0,120),
                      Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
    QCoreApplication::sendEvent(canvas,&wheel);
    QVERIFY(canvas->grab().toImage()!=initial);
    QTest::mouseClick(fit,Qt::LeftButton);
    QCOMPARE(canvas->grab().toImage(),initial);
    QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,valid);
    QTest::mouseMove(canvas,valid+QPoint(24,16));
    QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,valid+QPoint(24,16));
    QVERIFY(canvas->grab().toImage()!=initial);
    QTest::mouseClick(fit,Qt::LeftButton);
    QCOMPARE(canvas->grab().toImage(),initial);
}

QTEST_MAIN(ScalarImageViewTests)
#include "test_scalarimageview.moc"
