#pragma once

#include "renderingsettings.h"
#include <QWidget>
#include <functional>
#include <vector>

class QPushButton;
class QDoubleSpinBox;
class QComboBox;
class QCheckBox;
class QEvent;
class QLabel;
class QObject;
class QStackedWidget;
class QToolButton;
class QFormLayout;

class RenderOverlayPanel : public QWidget
{
    Q_OBJECT
public:
    explicit RenderOverlayPanel(QWidget *parent = nullptr);

    const RenderSettings &globalSettings() const { return m_globalSettings; }
    const PerMeshRenderSettings &meshSettings() const { return m_meshSettings; }
    void setGlobalSettings(const RenderSettings &settings);
    void setMeshSettings(const PerMeshRenderSettings &settings);
    void setViewerModeUv(bool uvMode);
    void setPointColorSourceAvailability(bool hasVertexColors, bool hasVertexQuality);
    void setEdgeColorSourceAvailability(bool hasVertexColors, bool hasEdgeColors,
                                        bool hasVertexQuality, bool hasEdgeQuality);
    void setPointLightingAvailability(bool hasVertexNormals);
    void setFillColorSourceAvailability(
        bool hasVertexColors,
        bool hasFaceColors,
        bool hasVertexQuality,
        bool hasFaceQuality,
        bool hasTextures);
    void setFillPbrMapAvailability(
        bool hasNormalMap,
        bool hasOcclusionMap,
        bool hasRoughnessMap);
    void setFillPbrTextureNames(const QStringList &textureNames);

signals:
    void globalSettingsChanged(const RenderSettings &settings);
    // The panel has no camera; the view answers this by freezing its own direction into
    // clipPlaneCustomAxis, which is what turns "cut here" into "cut here and let me orbit".
    void clipPlaneFreezeToViewRequested();
    // Make the cut permanent: the view answers by running Trim Surface by Plane on the
    // current layer with the plane it is showing.
    void clipPlaneApplyToCurrentLayerRequested();
    void meshSettingsChanged(const PerMeshRenderSettings &settings);
    void applyToAllMeshesRequested(const PerMeshRenderSettings &settings, RenderPass pass);
    void bakeQualityMappingToVertexColorRequested();

protected:
    void changeEvent(QEvent *event) override;

private:
    void applySettingsContainerStyle();
    void setCurrentRenderPass(RenderPass pass);
    void setSettingsVisible(bool visible);
    void updateSettingsPanelGeometry();
    int renderPassPageIndex(RenderPass pass) const;
    void syncViewerSettingsModeUi();
    // Lists the installed environment maps, selecting the one the settings name.
    void refillEnvironmentCombo();
    // Shows the gradient's color rows only when the background is the gradient.
    void syncSceneBackgroundRows();
    void syncRenderPassUiState();
    void syncFillPbrUiState();
    void syncRadianceScalingRows();
    void syncQualityHistogramUiState();
    void syncEdgeColorUiState();
    void rebuildFillPbrSourceCombos();
    // The sources `combo` offers: `fixedItems`, then the textures.
    void rebuildFillPbrSourceCombo(
        QComboBox *combo,
        const QList<QPair<QString, FillPbrTextureSource>> &fixedItems,
        FillPbrTextureSource currentSource,
        int currentTextureIndex);
    void syncFillPbrSourceCombo(
        QComboBox *combo,
        FillPbrTextureSource currentSource,
        int currentTextureIndex);
    void updateColorButtonStyle(QPushButton *button, const QColor &color);

    RenderSettings m_globalSettings;
    PerMeshRenderSettings m_meshSettings;

    // Reverse half of the bind* helpers: each bind registers a closure that writes
    // the current struct value back into its widget. setGlobalSettings/setMeshSettings
    // just run these, so a control cannot be bound one-way by accident — which is how
    // the "show view cameras" checkbox ended up never refreshing.
    std::vector<std::function<void()>> m_globalSyncers;
    std::vector<std::function<void()>> m_meshSyncers;
    bool m_viewerModeUv = false;

    QWidget *m_settingsContainer = nullptr;
    QLabel *m_settingsTitleLabel = nullptr;
    QPushButton *m_applyToAllButton = nullptr;
    QStackedWidget *m_settingsStack = nullptr;
    QStackedWidget *m_viewerSettingsStack = nullptr;
    QPushButton *m_currentMeshOutlineColorButton = nullptr;
    QPushButton *m_sceneBackgroundTopColorButton = nullptr;
    QPushButton *m_sceneBackgroundBottomColorButton = nullptr;
    QFormLayout *m_viewer3dForm = nullptr;
    QFormLayout *m_fillDisplayForm = nullptr;
    QComboBox *m_sceneBackgroundCombo = nullptr;
    QComboBox *m_environmentCombo = nullptr;
    QWidget *m_environmentRow = nullptr;
    QToolButton *m_environmentResetButton = nullptr;
    QDoubleSpinBox *m_environmentExposureSpin = nullptr;
    QDoubleSpinBox *m_environmentIntensitySpin = nullptr;
    QDoubleSpinBox *m_headlightIntensitySpin = nullptr;
    QPushButton *m_decoratorVertexNormalColorButton = nullptr;
    QPushButton *m_decoratorFaceNormalColorButton = nullptr;
    QPushButton *m_decoratorCurvatureDirPD1ColorButton = nullptr;
    QPushButton *m_decoratorCurvatureDirPD2ColorButton = nullptr;
    QPushButton *m_decoratorBoundaryEdgeColorButton = nullptr;
    QPushButton *m_decoratorTextureSeamColorButton = nullptr;
    QComboBox *m_bboxStyleCombo = nullptr;
    QPushButton *m_bboxColorButton = nullptr;
    QPushButton *m_pointsColorButton = nullptr;
    QPushButton *m_edgeColorButton = nullptr;
    QPushButton *m_wireColorButton = nullptr;
    QPushButton *m_fillColorButton = nullptr;
    QPushButton *m_fillPbrColorButton = nullptr;
    QDoubleSpinBox *m_currentMeshOutlineWidthSpin = nullptr;
    QDoubleSpinBox *m_currentMeshDilateRadiusSpin = nullptr;
    QDoubleSpinBox *m_currentMeshErodeRadiusSpin = nullptr;
    QComboBox *m_currentMeshDebugViewCombo = nullptr;
    QComboBox *m_gridTileShapeCombo = nullptr;
    QComboBox *m_referenceGridCombo = nullptr;
    QFormLayout *m_qualityHistogramForm = nullptr;
    QCheckBox *m_gridCaptionsCheck = nullptr;
    QComboBox *m_gridLastRowCombo = nullptr;
    QCheckBox *m_currentMeshHighlightCheck = nullptr;
    QCheckBox *m_showTrackballGizmoCheck = nullptr;
    QCheckBox *m_showAxisGizmoCheck = nullptr;
    QCheckBox *m_showViewCamerasCheck = nullptr;
    QCheckBox *m_showRasterCamerasCheck = nullptr;
    QComboBox *m_clipPlaneAxisCombo = nullptr;
    QComboBox *m_clipPlaneReferenceCombo = nullptr;
    QDoubleSpinBox *m_clipPlaneOffsetSpin = nullptr;
    QCheckBox *m_clipPlaneFlippedCheck = nullptr;
    QCheckBox *m_clipPlaneShowPlaneCheck = nullptr;
    QPushButton *m_clipPlaneFreezeButton = nullptr;
    QPushButton *m_clipPlaneApplyButton = nullptr;
    QPushButton *m_clipPlaneRimColorButton = nullptr;
    QCheckBox *m_clipPlaneSolidCutCheck = nullptr;
    QPushButton *m_clipPlaneSolidCutColorButton = nullptr;
    QDoubleSpinBox *m_clipPlaneRimWidthSpin = nullptr;
    QToolButton *m_clipPlaneButton = nullptr;
    QToolButton *m_clipPlaneSettingsArrow = nullptr;
    QCheckBox *m_bboxShowCornersCheck = nullptr;
    QCheckBox *m_bboxShowDimensionsCheck = nullptr;
    QCheckBox *m_decoratorVertexNormalsCheck = nullptr;
    QCheckBox *m_decoratorFaceNormalsCheck = nullptr;
    QCheckBox *m_decoratorCurvatureDirCheck = nullptr;
    QCheckBox *m_decoratorBoundaryEdgesCheck = nullptr;
    QCheckBox *m_decoratorTextureSeamsCheck = nullptr;
    QCheckBox *m_decoratorNonManifoldEdgesCheck = nullptr;
    QPushButton *m_decoratorNonManifoldEdgeColorButton = nullptr;
    QCheckBox *m_decoratorNonManifoldVerticesCheck = nullptr;
    QPushButton *m_decoratorNonManifoldVertexColorButton = nullptr;
    QCheckBox *m_decoratorInfoCheck = nullptr;
    QDoubleSpinBox *m_decoratorBoundaryWidthSpin = nullptr;
    QComboBox *m_qualityHistogramSourceCombo = nullptr;
    QComboBox *m_qualityHistogramColorMapCombo = nullptr;
    QCheckBox *m_qualityHistogramInvertCheck = nullptr;
    QCheckBox *m_qualityIsolinesCheck = nullptr;
    QDoubleSpinBox *m_qualityIsolineCountSpin = nullptr;
    QPushButton *m_qualityBakeVertexColorButton = nullptr;
    QCheckBox *m_qualityHistogramFixedRangeCheck = nullptr;
    QDoubleSpinBox *m_qualityHistogramBinsSpin = nullptr;
    QLabel *m_qualityHistogramCenterOnZeroLabel = nullptr;
    QCheckBox *m_qualityHistogramCenterOnZeroCheck = nullptr;
    QLabel *m_qualityHistogramPercentileCropLabel = nullptr;
    QDoubleSpinBox *m_qualityHistogramPercentileCropSpin = nullptr;
    QLabel *m_qualityHistogramMinLabel = nullptr;
    QDoubleSpinBox *m_qualityHistogramMinSpin = nullptr;
    QLabel *m_qualityHistogramMaxLabel = nullptr;
    QDoubleSpinBox *m_qualityHistogramMaxSpin = nullptr;
    QDoubleSpinBox *m_pointSizeSpin = nullptr;
    QCheckBox *m_pointObjectSpaceCheck = nullptr;
    QDoubleSpinBox *m_pointObjectSizeSpin = nullptr;
    QDoubleSpinBox *m_edgeSizeSpin = nullptr;
    QDoubleSpinBox *m_wireSizeSpin = nullptr;
    QComboBox *m_pointColorSourceCombo = nullptr;
    QComboBox *m_edgeColorSourceCombo = nullptr;
    QCheckBox *m_pointLightingCheck = nullptr;
    QCheckBox *m_wireLightingCheck = nullptr;
    QCheckBox *m_wireBackfaceCullingCheck = nullptr;
    QCheckBox *m_wireRespectFauxCheck = nullptr;
    QCheckBox *m_fillLightingCheck = nullptr;
    QCheckBox *m_fillBackfaceCullingCheck = nullptr;
    QComboBox *m_fillBackLightingCombo = nullptr;
    QDoubleSpinBox *m_fillNormalScaleSpin = nullptr;
    QDoubleSpinBox *m_fillOcclusionStrengthSpin = nullptr;
    QDoubleSpinBox *m_fillRoughnessFactorSpin = nullptr;
    // The controls of radiance scaling, one set on the fill page and one on the points page, both
    // editing the same fillPlain settings.
    struct RadianceScalingRows {
        QCheckBox *enable = nullptr;
        QDoubleSpinBox *enhancement = nullptr;
        QDoubleSpinBox *resolutionBias = nullptr;
    };
    RadianceScalingRows m_fillRs;
    RadianceScalingRows m_pointRs;
    RadianceScalingRows buildRadianceScalingRows(QFormLayout *form, QWidget *page);
    QComboBox *m_fillMaterialCombo = nullptr;
    QComboBox *m_fillPbrAlbedoCombo = nullptr;
    QComboBox *m_fillPbrNormalCombo = nullptr;
    QComboBox *m_fillNormalSpaceCombo = nullptr;
    QComboBox *m_fillPbrOcclusionCombo = nullptr;
    QComboBox *m_fillPbrRoughnessCombo = nullptr;
    QComboBox *m_fillPbrMetallicCombo = nullptr;
    QDoubleSpinBox *m_fillMetallicFactorSpin = nullptr;
    QCheckBox *m_selectionShowVerticesCheck = nullptr;
    QDoubleSpinBox *m_selectionPointSizeSpin = nullptr;
    QCheckBox *m_selectionShowFacesCheck = nullptr;
    QCheckBox *m_selectionShowEdgesCheck = nullptr;
    QCheckBox *m_uvShowReferenceFrameCheck = nullptr;
    QCheckBox *m_uvShowFullTextureCheck = nullptr;
    QComboBox *m_uvTextureChannelCombo = nullptr;
    QCheckBox *m_uvTextureNearestCheck = nullptr;
    QCheckBox *m_fillTextureNearestCheck = nullptr;
    QDoubleSpinBox *m_fillOpacitySpin = nullptr;
    QComboBox *m_fillTransparencyCombo = nullptr;
    QPushButton *m_uvFillColorButton = nullptr;
    QComboBox *m_uvFillColorSourceCombo = nullptr;
    QComboBox *m_fillShadingCombo = nullptr;
    QComboBox *m_fillPbrShadingCombo = nullptr;
    QComboBox *m_fillPlainTextureCombo = nullptr;
    QFormLayout *m_fillPlainForm = nullptr;
    QComboBox *m_fillColorSourceCombo = nullptr;
    QStackedWidget *m_fillMaterialStack = nullptr;
    QToolButton *m_currentMeshButton = nullptr;
    QToolButton *m_normalsDecoratorsButton = nullptr;
    QToolButton *m_boundaryDecoratorsButton = nullptr;
    QToolButton *m_bboxButton = nullptr;
    QToolButton *m_pointsButton = nullptr;
    QToolButton *m_edgesButton = nullptr;
    QToolButton *m_wireButton = nullptr;
    QToolButton *m_fillButton = nullptr;
    QToolButton *m_selectionButton = nullptr;
    QToolButton *m_qualityHistogramButton = nullptr;
    QToolButton *m_currentMeshSettingsArrow = nullptr;
    QToolButton *m_normalsDecoratorsSettingsArrow = nullptr;
    QToolButton *m_boundaryDecoratorsSettingsArrow = nullptr;
    QToolButton *m_bboxSettingsArrow = nullptr;
    QToolButton *m_pointsSettingsArrow = nullptr;
    QToolButton *m_edgesSettingsArrow = nullptr;
    QToolButton *m_wireSettingsArrow = nullptr;
    QToolButton *m_fillSettingsArrow = nullptr;
    QToolButton *m_selectionSettingsArrow = nullptr;
    QToolButton *m_qualityHistogramSettingsArrow = nullptr;
    bool m_fillHasNormalMap = false;
    bool m_fillHasOcclusionMap = false;
    bool m_fillHasRoughnessMap = false;
    bool m_fillHasTextures = false;
    QStringList m_fillTextureNames;
};
