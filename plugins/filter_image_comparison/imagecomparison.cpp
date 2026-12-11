#include "imagecomparison.h"

#include <QColorSpace>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace ImageComparison {
namespace {
// Float images need an explicit range and transfer-function policy; do not quantize them.
bool isFloatImage(const QImage &image)
{
    switch (image.format()) {
    case QImage::Format_RGBX16FPx4:
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBA16FPx4_Premultiplied:
    case QImage::Format_RGBX32FPx4:
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBA32FPx4_Premultiplied: return true;
    default: return false;
    }
}

// Convert tagged inputs to the declared comparison space, keeping 16-bit channels.
QImage encodedSrgb(QImage image)
{
    const QColorSpace srgb(QColorSpace::SRgb);
    image = image.convertToFormat(QImage::Format_RGBA64);
    if (image.colorSpace().isValid() && image.colorSpace() != srgb)
        image = image.convertedToColorSpace(srgb);
    return image;
}

// Spatially normalize the valid samples instead of treating excluded neighbors as black.
cv::Mat weightedBlur(const cv::Mat &value, const cv::Mat &weight, const cv::Mat &support)
{
    cv::Mat sum, result;
    cv::GaussianBlur(value.mul(weight), sum, cv::Size(11, 11), 1.5, 1.5, cv::BORDER_CONSTANT);
    cv::divide(sum, support, result);
    return result;
}

// The quantile uses linear interpolation between adjacent ordered samples.
double quantile(const std::vector<float> &sorted, double fraction)
{
    const double position = fraction * (sorted.size() - 1);
    const size_t low = size_t(position), high = std::min(low + 1, sorted.size() - 1);
    return sorted[low] + (sorted[high] - sorted[low]) * (position - low);
}
}

bool compare(const QImage &reference, const QImage &test, const QImage &mask,
             Metric metric, Result &output, QString *error, double threshold)
{
    auto fail = [&](const QString &message) { if (error) *error = message; return false; };
    if (reference.isNull() || test.isNull()) return fail(QStringLiteral("Both images are required."));
    if (reference.size() != test.size())
        return fail(QStringLiteral("Image sizes differ: reference %1×%2, test %3×%4.")
                    .arg(reference.width()).arg(reference.height()).arg(test.width()).arg(test.height()));
    if (isFloatImage(reference) || isFloatImage(test)) return fail(QStringLiteral("Floating-point input images are not supported yet."));
    if (!mask.isNull() && mask.size() != reference.size()) return fail(QStringLiteral("The mask size differs from the images."));
    const QImage a = encodedSrgb(reference), b = encodedSrgb(test);
    if (a.isNull() || b.isNull()) return fail(QStringLiteral("Cannot convert an input to sRGB."));
    const int w = a.width(), h = a.height();
    try {
        cv::Mat weight(h,w,CV_32F), first(h,w,CV_32F), second(h,w,CV_32F), absolute(h,w,CV_32F);
        double sumAbs=0, sumSquared=0, channelAbs[3]={}, channelSquared[3]={}; size_t inputCount=0;
        for (int y=0; y<h; ++y) {
            const QRgba64 *ar = reinterpret_cast<const QRgba64 *>(a.constScanLine(y));
            const QRgba64 *br = reinterpret_cast<const QRgba64 *>(b.constScanLine(y));
            for (int x=0; x<w; ++x) {
                const bool valid = ar[x].alpha() && br[x].alpha() && (mask.isNull() || qGray(mask.pixel(x,y)) != 0);
                weight.at<float>(y,x) = valid ? 1.f : 0.f;
                const float r1=ar[x].red()/65535.f, g1=ar[x].green()/65535.f, b1=ar[x].blue()/65535.f;
                const float r2=br[x].red()/65535.f, g2=br[x].green()/65535.f, b2=br[x].blue()/65535.f;
                first.at<float>(y,x)=0.2126f*r1+0.7152f*g1+0.0722f*b1;
                second.at<float>(y,x)=0.2126f*r2+0.7152f*g2+0.0722f*b2;
                const float dr=r2-r1, dg=g2-g1, db=b2-b1;
                absolute.at<float>(y,x)=(std::abs(dr)+std::abs(dg)+std::abs(db))/3.f;
                if (valid) {
                    ++inputCount; sumAbs+=absolute.at<float>(y,x); sumSquared+=(dr*dr+dg*dg+db*db)/3.;
                    const float delta[3]={dr,dg,db};
                    for (int c=0;c<3;++c) { channelAbs[c]+=std::abs(delta[c]); channelSquared[c]+=double(delta[c])*delta[c]; }
                }
            }
        }
        if (!inputCount) return fail(QStringLiteral("The mask and alpha exclude every pixel."));
        cv::Mat values=absolute, support;
        if (metric == Metric::Ssim) {
            cv::GaussianBlur(weight, support, cv::Size(11,11), 1.5, 1.5, cv::BORDER_CONSTANT);
            const cv::Mat ma=weightedBlur(first,weight,support), mb=weightedBlur(second,weight,support);
            const cv::Mat aa=weightedBlur(first.mul(first),weight,support)-ma.mul(ma);
            const cv::Mat bb=weightedBlur(second.mul(second),weight,support)-mb.mul(mb);
            const cv::Mat ab=weightedBlur(first.mul(second),weight,support)-ma.mul(mb);
            cv::Mat numerator=(2*ma.mul(mb)+0.0001).mul(2*ab+0.0009);
            cv::Mat denominator=(ma.mul(ma)+mb.mul(mb)+0.0001).mul(aa+bb+0.0009);
            cv::divide(numerator,denominator,values);
        }
        Result result;
        result.size=a.size(); result.map.resize(size_t(w)*h, std::numeric_limits<float>::quiet_NaN());
        result.mask=QImage(w,h,QImage::Format_Grayscale8);
        if (result.mask.isNull()) return fail(QStringLiteral("Cannot allocate the output mask."));
        std::vector<float> samples; samples.reserve(inputCount);
        // Worse means a larger error, or a smaller similarity.
        const bool similarity = metric == Metric::Ssim;
        double sum=0, sumsq=0; size_t worseThanThreshold=0;
        for (int y=0; y<h; ++y) for(int x=0; x<w; ++x) {
            const bool valid=weight.at<float>(y,x)>0 && (metric != Metric::Ssim || support.at<float>(y,x)>=0.5f);
            result.mask.scanLine(y)[x]=valid ? 255 : 0;
            if (!valid) continue;
            const float v=values.at<float>(y,x);
            if (!std::isfinite(v)) return fail(QStringLiteral("The comparison produced a non-finite value."));
            result.map[size_t(y)*w+x]=v; samples.push_back(v); sum+=v; sumsq+=double(v)*v; if (similarity ? v<threshold : v>threshold) ++worseThanThreshold;
        }
        if (samples.empty()) return fail(QStringLiteral("No pixels have enough valid neighborhood support."));
        std::sort(samples.begin(),samples.end());
        const double mean=sum/samples.size(), mse=sumSquared/inputCount;
        result.summary.insert(QStringLiteral("validPixels"), qulonglong(samples.size()));
        result.summary.insert(QStringLiteral("excludedPixels"), qulonglong(size_t(w)*h-samples.size()));
        result.summary.insert(QStringLiteral("mean"),mean);
        result.summary.insert(QStringLiteral("standardDeviation"),std::sqrt(std::max(0.,sumsq/samples.size()-mean*mean)));
        result.summary.insert(QStringLiteral("minimum"),double(samples.front()));
        result.summary.insert(QStringLiteral("maximum"),double(samples.back()));
        result.summary.insert(QStringLiteral("median"),quantile(samples,0.5));
        result.summary.insert(QStringLiteral("percentile95"),quantile(samples,0.95));
        result.summary.insert(QStringLiteral("percentile99"),quantile(samples,0.99));
        result.summary.insert(QStringLiteral("threshold"),threshold);
        result.summary.insert(QStringLiteral("worseThanThreshold"),qulonglong(worseThanThreshold));
        result.summary.insert(QStringLiteral("worseThanThresholdFraction"),double(worseThanThreshold)/samples.size());
        const char *names[]={"red","green","blue"};
        for (int c=0;c<3;++c) {
            result.summary.insert(QString::fromLatin1(names[c])+QStringLiteral("Mae"),channelAbs[c]/inputCount);
            result.summary.insert(QString::fromLatin1(names[c])+QStringLiteral("Mse"),channelSquared[c]/inputCount);
        }
        result.summary.insert(QStringLiteral("mae"),sumAbs/inputCount);
        result.summary.insert(QStringLiteral("mse"),mse);
        result.summary.insert(QStringLiteral("rmse"),std::sqrt(mse));
        result.summary.insert(QStringLiteral("psnr"),mse == 0 ? std::numeric_limits<double>::infinity() : -10*std::log10(mse));
        output=std::move(result);
        return true;
    } catch (const cv::Exception &e) { return fail(QString::fromUtf8(e.what())); }
      catch (const std::bad_alloc &) { return fail(QStringLiteral("Not enough memory to compare the images.")); }
}
}
