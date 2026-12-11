#include "pfmwriter.h"

#include <QDataStream>
#include <QSaveFile>

// PFM stores float32 rows bottom to top. A scale of -1 specifies
// little-endian data in the original units. PF stores three floats per pixel.
bool writePfm(QSaveFile &file, const QSize &size, int channels,
                     const std::vector<float> &values, QString *error)
{
    if (!file.open(QIODevice::WriteOnly)) {
        *error = file.errorString();
        return false;
    }
    const QByteArray header = QByteArray(channels == 1 ? "Pf\n" : "PF\n")
        + QByteArray::number(size.width()) + ' ' + QByteArray::number(size.height()) + "\n-1.0\n";
    if (file.write(header) != header.size()) {
        *error = file.errorString();
        return false;
    }
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);
    const int rowSize = size.width() * channels;
    for (int y = size.height() - 1; y >= 0; --y) {
        const float *row = values.data() + size_t(y) * rowSize;
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
        const int rowBytes = rowSize * sizeof(float);
        if (out.writeRawData(reinterpret_cast<const char *>(row), rowBytes) != rowBytes) {
            *error = file.errorString();
            return false;
        }
#else
        for (int x = 0; x < rowSize; ++x)
            out << row[x];
#endif
    }
    if (out.status() != QDataStream::Ok) {
        *error = file.errorString();
        return false;
    }
    return true;
}

