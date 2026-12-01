#pragma once

#include "renderingsettings.h"

#include <QImage>
#include <QVector3D>
#include <QWidget>

class QMatrix4x4;
class QPainter;
class QVariantAnimation;
struct EnvironmentLighting;

// The light-direction glyph shown while the headlight is dragged: a ball lit as the current
// layer's fill is, under its back-lighting mode; the light as a small ball 1.5 radii out, with
// the ray it comes along from the big ball's surface, occluded as 3D objects are -- faint where
// the big ball hides them, which a projected arrow alone could not show; and the azimuth and
// elevation. While the same drag turns the environment instead, the environment is painted on
// the ball, each point of it showing the light that comes from its own direction: the ball
// turns under the drag as a trackball does, its bright side is where the PBR material is lit
// from, and the readout is the direction of the environment's dominant light. It stays a
// moment after the drag ends, then fades.
//
// A plain QWidget painted with QPainter, like ViewAxisGizmo: antialiased and outlined on any
// background at no GPU cost, and absent from offscreen captures, which never drag the light.
class LightGizmo : public QWidget
{
    Q_OBJECT
public:
    explicit LightGizmo(QWidget *parent = nullptr);

    // View-space light direction (x right, y up, z towards the viewer), and how the back of a
    // surface is lit; shows the glyph, at the size view.lightGizmoSize sets.
    void setLight(const QVector3D &direction, FillBackLighting backLighting);
    // The environment painted on the ball: `lighting` null paints the neutral gray the PBR
    // material falls back to. `viewToEnvironment` as RenderWidget's; `exposure` a radiance
    // multiplier.
    void setEnvironment(const EnvironmentLighting *lighting, const QMatrix4x4 &viewToEnvironment,
                        float exposure);
    // Fades the glyph out after a hold; view.lightGizmoLinger sets how long the two take.
    void fadeOut();

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    // Sizes the widget for the current preference and shows it.
    void showSized();
    // The text in a pill below the ball
    void drawReadout(QPainter &p, const QString &text);
    // A view-space direction as azimuth and elevation
    QString directionText(const QVector3D &d, const QString &prefix) const;

    QVector3D m_direction{0.0f, 0.0f, 1.0f};
    FillBackLighting m_backLighting = FillBackLighting::Single;
    int m_ballRadius = 40;   // half of view.lightGizmoSize, read on every show
    // Non-null while the gizmo shows the environment rather than the light; m_direction is
    // then the environment's dominant light, null for a uniform one.
    QImage m_environmentBall;
    qreal m_opacity = 1.0;
    QVariantAnimation *m_fade = nullptr;
};
