#pragma once

#include <QSize>
#include <QString>
#include <vector>

class QSaveFile;

// Write one- or three-channel float PFM to an uncommitted atomic-save file.
bool writePfm(QSaveFile &file, const QSize &size, int channels,
              const std::vector<float> &values, QString *error);
