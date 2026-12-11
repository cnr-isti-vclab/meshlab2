#include "scalarimageviewdialog.h"
#include "colormap.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QImageWriter>
#include <QMessageBox>
#include <QSaveFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <array>
#include <cmath>

namespace {
constexpr QRgb invalidColor = 0xffd825b2;
}

// All three panes use one transform, so a pan or zoom always stays in register.
class ScalarImageCanvas : public QWidget
{
public:
    ScalarImageCanvas(std::shared_ptr<const MeshFilterScalarImagePreview> image, QLabel *pixel, QWidget *parent)
        : QWidget(parent), m_image(std::move(image)), m_pixel(pixel)
    {
        setObjectName(QStringLiteral("comparisonCanvas"));
        setMouseTracking(true);
        setMinimumSize(360,220);
    }

    void setColorMap(const QString &id, double low, double high)
    {
        const QSize size=m_image->reference.size();
        if (size.isEmpty() || m_image->test.size()!=size || m_image->validMask.size()!=size
            || m_image->validMask.format()!=QImage::Format_Grayscale8
            || m_image->values.size()!=size_t(size.width())*size.height()) {
            m_heatmap=QImage(); update(); return;
        }
        QImage heatmap(size,QImage::Format_RGB32);
        if (heatmap.isNull()) { m_heatmap=QImage(); update(); return; }
        std::array<QRgb,256> palette;
        auto &registry=ColorMapRegistry::instance();
        const auto *map=registry.definition(id);
        for (int i=0;i<256;++i) palette[size_t(i)]=registry.sampleQColor(map,float(i)/255).rgb();
        for (int y=0;y<size.height();++y) {
            QRgb *row=reinterpret_cast<QRgb *>(heatmap.scanLine(y));
            for (int x=0;x<size.width();++x) {
                const float v=m_image->values[size_t(y)*size.width()+x];
                if (!m_image->validMask.constScanLine(y)[x] || !std::isfinite(v)) row[x]=invalidColor;
                else {
                    const double t=high>low ? std::clamp((v-low)/(high-low),0.,1.) : 0.;
                    row[x]=palette[size_t(std::lround(255*t))];
                }
            }
        }
        m_heatmap=std::move(heatmap);
        update();
    }

    void fit() { m_zoom=1.; m_pan=QPointF(); update(); }
    const QImage &heatmap() const { return m_heatmap; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(),palette().color(QPalette::Window));
        if (m_image->reference.isNull() || m_heatmap.isNull()) return;
        const QString labels[]={tr("Reference: %1").arg(m_image->referenceName),
                                tr("Test: %1").arg(m_image->testName),m_image->valueName};
        const QImage *images[]={&m_image->reference,&m_image->test,&m_heatmap};
        for (int i=0;i<3;++i) {
            const QRectF pane=paneRect(i);
            p.save(); p.setClipRect(pane);
            p.fillRect(pane,QColor(35,35,35));
            // Keep map pixels and excluded colors distinct when inspecting a zoomed image.
            p.setRenderHint(QPainter::SmoothPixmapTransform, i!=2);
            p.drawImage(imageRect(i),*images[i]);
            p.restore();
            p.setPen(palette().color(QPalette::WindowText));
            p.drawText(QRectF(pane.left(),0,pane.width(),headerHeight),Qt::AlignCenter,
                       p.fontMetrics().elidedText(labels[i],Qt::ElideMiddle,int(pane.width())-8));
        }
    }

    void wheelEvent(QWheelEvent *event) override
    {
        const int delta=event->angleDelta().y() ? event->angleDelta().y() : 3*event->pixelDelta().y();
        const double factor=std::pow(1.0015,delta);
        m_zoom=std::clamp(m_zoom*factor,0.25,32.);
        update(); event->accept();
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button()==Qt::LeftButton) { m_drag=true; m_last=event->position(); setCursor(Qt::ClosedHandCursor); }
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button()==Qt::LeftButton) { m_drag=false; unsetCursor(); }
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_heatmap.isNull()) return;
        if (m_drag) { m_pan+=event->position()-m_last; m_last=event->position(); update(); }
        for (int i=0;i<3;++i) {
            if (!paneRect(i).contains(event->position())) continue;
            const QRectF target=imageRect(i);
            if (!target.contains(event->position())) break;
            const int x=int((event->position().x()-target.left())/target.width()*m_image->reference.width());
            const int y=int((event->position().y()-target.top())/target.height()*m_image->reference.height());
            const auto v=m_image->values[size_t(y)*m_image->reference.width()+x];
            const bool valid=m_image->validMask.constScanLine(y)[x] && std::isfinite(v);
            m_pixel->setText(valid ? tr("Pixel (%1, %2): %3").arg(x).arg(y).arg(v,0,'g',8)
                                   : tr("Pixel (%1, %2): excluded").arg(x).arg(y));
            return;
        }
        m_pixel->setText(tr("Move over an image to inspect a pixel."));
    }

private:
    QRectF paneRect(int index) const
    {
        const qreal w=width()/3.;
        return QRectF(index*w,headerHeight,w,height()-headerHeight);
    }
    QRectF imageRect(int index) const
    {
        const QRectF pane=paneRect(index);
        const QSize size=m_image->reference.size();
        if (size.isEmpty()) return {};
        const qreal scale=std::min(pane.width()/size.width(),pane.height()/size.height())*m_zoom;
        const QSizeF display(size.width()*scale,size.height()*scale);
        return QRectF(pane.center()-QPointF(display.width()/2,display.height()/2)+m_pan,display);
    }
    static constexpr int headerHeight=25;
    std::shared_ptr<const MeshFilterScalarImagePreview> m_image;
    QLabel *m_pixel;
    QImage m_heatmap;
    QPointF m_pan,m_last;
    double m_zoom=1.;
    bool m_drag=false;
};

ScalarImageViewDialog::ScalarImageViewDialog(std::shared_ptr<const MeshFilterScalarImagePreview> image, QWidget *parent)
    : QDialog(parent), m_image(std::move(image))
{
    setWindowTitle(tr("Image Comparison"));
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);
    resize(1200,600);
    auto *layout=new QVBoxLayout(this);
    auto *controls=new QHBoxLayout;
    controls->addWidget(new QLabel(tr("Color map"),this));
    m_colorMap=new QComboBox(this); m_colorMap->setObjectName(QStringLiteral("colorMap"));
    auto &registry=ColorMapRegistry::instance();
    for (const QString &id:registry.mapIds()) m_colorMap->addItem(registry.displayName(id),id);
    const int viridis=m_colorMap->findData(QStringLiteral("viridis"));
    if (viridis>=0) m_colorMap->setCurrentIndex(viridis);
    controls->addWidget(m_colorMap);
    auto makeBound=[&](const QString &name) {
        auto *spin=new QDoubleSpinBox(this); spin->setObjectName(name);
        spin->setRange(-1e9,1e9); spin->setDecimals(6); spin->setSingleStep(0.01); return spin;
    };
    controls->addWidget(new QLabel(tr("Minimum"),this)); m_minimum=makeBound(QStringLiteral("minimum")); controls->addWidget(m_minimum);
    controls->addWidget(new QLabel(tr("Maximum"),this)); m_maximum=makeBound(QStringLiteral("maximum")); controls->addWidget(m_maximum);
    auto *automatic=new QPushButton(tr("Auto range"),this); automatic->setObjectName(QStringLiteral("autoRange")); automatic->setToolTip(tr("Use the minimum and 99th percentile of valid map values.")); controls->addWidget(automatic);
    auto *fit=new QPushButton(tr("Fit"),this); fit->setObjectName(QStringLiteral("fit")); controls->addWidget(fit);
    auto *save=new QPushButton(tr("Save color map…"),this); controls->addWidget(save);
    controls->addStretch(); layout->addLayout(controls);
    m_pixel=new QLabel(tr("Move over an image to inspect a pixel."),this); m_pixel->setObjectName(QStringLiteral("pixelValue"));
    m_canvas=new ScalarImageCanvas(m_image,m_pixel,this); layout->addWidget(m_canvas,1);
    auto *legendRow=new QHBoxLayout;
    m_legend=new QLabel(this); m_legend->setFixedSize(256,14); m_legend->setObjectName(QStringLiteral("colorLegend"));
    m_scale=new QLabel(this); m_scale->setObjectName(QStringLiteral("scaleLabel"));
    legendRow->addWidget(m_legend); legendRow->addWidget(m_scale,1); layout->addLayout(legendRow);
    const auto &s=m_image->summary;
    auto *summary=new QLabel(tr("Map: %1 valid, %2 excluded · RGB over input mask: MAE %3, RMSE %4, PSNR %5 dB")
        .arg(s.value("validPixels").toULongLong()).arg(s.value("excludedPixels").toULongLong())
        .arg(s.value("mae").toDouble(),0,'g',6).arg(s.value("rmse").toDouble(),0,'g',6)
        .arg(s.value("psnr").toDouble(),0,'g',6),this);
    summary->setObjectName(QStringLiteral("summary")); layout->addWidget(summary); layout->addWidget(m_pixel);
    connect(m_colorMap,&QComboBox::currentIndexChanged,this,[this]{ updateColors(); });
    connect(m_minimum,&QDoubleSpinBox::valueChanged,this,[this]{ updateColors(); });
    connect(m_maximum,&QDoubleSpinBox::valueChanged,this,[this]{ updateColors(); });
    connect(automatic,&QPushButton::clicked,this,[this]{ setAutomaticRange(); });
    connect(fit,&QPushButton::clicked,this,[this]{ m_canvas->fit(); });
    connect(save,&QPushButton::clicked,this,[this] {
        if (m_canvas->heatmap().isNull()) return;
        const QString path=QFileDialog::getSaveFileName(this,tr("Save Color Map"),{},tr("PNG image (*.png)"));
        if (path.isEmpty()) return;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) { QMessageBox::warning(this,tr("Save Color Map"),file.errorString()); return; }
        QImageWriter writer(&file,"png");
        if (!writer.write(m_canvas->heatmap())) { QMessageBox::warning(this,tr("Save Color Map"),writer.errorString()); return; }
        if (!file.commit()) QMessageBox::warning(this,tr("Save Color Map"),file.errorString());
    });
    setAutomaticRange();
}

void ScalarImageViewDialog::setAutomaticRange()
{
    const double low=m_image->summary.value("minimum").toDouble();
    double high=m_image->summary.value("percentile99").toDouble();
    if (!(high>low)) high=low+std::max(0.000001,std::abs(low)*0.01);
    const QSignalBlocker blockLow(m_minimum), blockHigh(m_maximum);
    m_minimum->setValue(low); m_maximum->setValue(high);
    updateColors();
}

void ScalarImageViewDialog::updateColors()
{
    const double low=m_minimum->value(), high=m_maximum->value();
    if (!(high>low)) { m_scale->setText(tr("Maximum must be greater than minimum.")); return; }
    m_scale->setText(tr("%1: %2 to %3 · magenta: excluded · wheel: zoom · drag: pan")
                     .arg(m_image->valueName).arg(low,0,'g',7).arg(high,0,'g',7));
    auto &registry=ColorMapRegistry::instance();
    const auto *map=registry.definition(m_colorMap->currentData().toString());
    QImage legend(256,14,QImage::Format_RGB32);
    for (int x=0;x<legend.width();++x) {
        const QRgb color=registry.sampleQColor(map,float(x)/255).rgb();
        for (int y=0;y<legend.height();++y) legend.setPixel(x,y,color);
    }
    m_legend->setPixmap(QPixmap::fromImage(legend));
    m_canvas->setColorMap(m_colorMap->currentData().toString(),low,high);
}
