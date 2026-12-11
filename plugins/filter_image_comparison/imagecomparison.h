#pragma once

#include <QImage>
#include <QString>
#include <QVariantMap>
#include <vector>

// Image-only computations shared by raster and texture inputs. Values are in the
// encoded sRGB domain, range [0,1]; the output mask records valid map pixels.
namespace ImageComparison {
enum class Metric { AbsoluteDifference, Ssim };
struct Result {
    QSize size;
    std::vector<float> map;
    QImage mask;
    QVariantMap summary;
};

// Empty mask means all pixels. Nonzero mask pixels and nonzero alpha in both
// inputs are valid. SSIM is computed on luma (Rec. 709 weights on the encoded
// sRGB values), uses normalized Gaussian weights for valid neighbors, including
// at image boundaries, and requires at least 50% kernel support.
// `threshold` counts the map pixels worse than it: above it for the absolute
// difference, an error, and below it for SSIM, a similarity.
// Output is replaced only on success; error describes an invalid input or failure.
bool compare(const QImage &reference, const QImage &test, const QImage &mask,
             Metric metric, Result &output, QString *error, double threshold = 0.1);
}
