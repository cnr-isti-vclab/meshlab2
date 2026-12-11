#pragma once

#include "meshfilterplugin.h"
#include <QDialog>
#include <memory>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class ScalarImageCanvas;

// Modeless view of a filter's ephemeral float map and its two image sources.
class ScalarImageViewDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ScalarImageViewDialog(std::shared_ptr<const MeshFilterScalarImagePreview> image,
                                   QWidget *parent = nullptr);

private:
    void updateColors();
    void setAutomaticRange();

    std::shared_ptr<const MeshFilterScalarImagePreview> m_image;
    ScalarImageCanvas *m_canvas = nullptr;
    QComboBox *m_colorMap = nullptr;
    QDoubleSpinBox *m_minimum = nullptr;
    QDoubleSpinBox *m_maximum = nullptr;
    QLabel *m_scale = nullptr;
    QLabel *m_legend = nullptr;
    QLabel *m_pixel = nullptr;
};
