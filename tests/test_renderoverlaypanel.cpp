// The render settings panel's fill page: which sources each PBR input offers, that a choice
// reaches the settings, and that the rows of one material do not show under the other.
// MESHLAB2_GRAB_DIR saves what the page looks like under each material.
#include <QtTest/QtTest>

#include "renderoverlaypanel.h"

#include <QComboBox>
#include <QFormLayout>

namespace {

QStringList itemTexts(const QComboBox *combo)
{
    QStringList texts;
    for (int i = 0; i < combo->count(); ++i)
        texts << combo->itemText(i);
    return texts;
}

// Whether the form row holding `field` is shown: QFormLayout::setRowVisible hides the field and
// its label together.
bool rowShown(const QWidget *field)
{
    return field->isVisibleTo(field->window());
}

} // namespace

class RenderOverlayPanelTests : public QObject
{
    Q_OBJECT

private slots:
    void pbrInputsOfferTheirOwnSources();
    void choosingASourceReachesTheSettings();
    void backLightingIsThePlainMaterialsOnly();

private:
    static void grab(RenderOverlayPanel &panel, const QString &name);
};

void RenderOverlayPanelTests::grab(RenderOverlayPanel &panel, const QString &name)
{
    const QString dir = qEnvironmentVariable("MESHLAB2_GRAB_DIR");
    if (dir.isEmpty())
        return;
    QWidget *page = panel.findChild<QWidget *>(QStringLiteral("fillPage"));
    QVERIFY(page);
    // Let the layouts settle after rows were shown or hidden
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    page->grab().save(dir + QLatin1Char('/') + name);
}

void RenderOverlayPanelTests::pbrInputsOfferTheirOwnSources()
{
    RenderOverlayPanel panel;
    PerMeshRenderSettings settings;
    settings.fillMaterial = FillMaterial::Pbr;
    panel.setMeshSettings(settings);
    panel.setFillPbrTextureNames({ QStringLiteral("diffuse.png") });

    const auto combo = [&](const char *name) {
        auto *c = panel.findChild<QComboBox *>(QLatin1String(name));
        if (!c)
            qFatal("no combo %s", name);
        return c;
    };
    const QString perFace = QStringLiteral("Texture (auto)");
    const QString image = QStringLiteral("diffuse.png");
    QCOMPARE(itemTexts(combo("pbrBaseColor")),
             QStringList({ "Color", "Per-Vertex", "Per-Face", perFace, image }));
    QCOMPARE(itemTexts(combo("pbrMetallic")), QStringList({ "Value", "Scalar", "Material" }));
    QCOMPARE(itemTexts(combo("pbrRoughness")), QStringList({ "Value", "Scalar", perFace, image }));
    QCOMPARE(itemTexts(combo("pbrOcclusion")), QStringList({ "None", "Scalar", perFace, image }));
    QCOMPARE(itemTexts(combo("pbrNormal")), QStringList({ "None", perFace, image }));

    // A source an input no longer offers stays listed while a stored state uses it
    settings.fillPbr.normalSource = FillPbrTextureSource::Constant;
    panel.setMeshSettings(settings);
    QCOMPARE(combo("pbrNormal")->currentText(), QStringLiteral("Constant"));
}

void RenderOverlayPanelTests::choosingASourceReachesTheSettings()
{
    RenderOverlayPanel panel;
    PerMeshRenderSettings settings;
    settings.fillMaterial = FillMaterial::Pbr;
    panel.setMeshSettings(settings);

    auto *roughness = panel.findChild<QComboBox *>(QStringLiteral("pbrRoughness"));
    auto *occlusion = panel.findChild<QComboBox *>(QStringLiteral("pbrOcclusion"));
    auto *baseColor = panel.findChild<QComboBox *>(QStringLiteral("pbrBaseColor"));
    auto *metallic = panel.findChild<QComboBox *>(QStringLiteral("pbrMetallic"));
    QVERIFY(roughness && occlusion && baseColor && metallic);
    roughness->setCurrentIndex(roughness->findText(QStringLiteral("Scalar")));
    occlusion->setCurrentIndex(occlusion->findText(QStringLiteral("Scalar")));
    baseColor->setCurrentIndex(baseColor->findText(QStringLiteral("Per-Vertex")));
    metallic->setCurrentIndex(metallic->findText(QStringLiteral("Scalar")));
    const PbrFillParams &pbr = panel.meshSettings().fillPbr;
    QCOMPARE(pbr.roughnessSource, FillPbrTextureSource::Scalar);
    QCOMPARE(pbr.occlusionSource, FillPbrTextureSource::Scalar);
    QCOMPARE(pbr.albedoSource, FillPbrTextureSource::PerVertex);
    QCOMPARE(pbr.metallicSource, FillPbrTextureSource::Scalar);
}

void RenderOverlayPanelTests::backLightingIsThePlainMaterialsOnly()
{
    RenderOverlayPanel panel;
    RenderSettings global;
    global.settingsPanelVisible = true;
    global.currentPass = RenderPass::Fill;
    panel.setGlobalSettings(global);
    panel.resize(360, 900);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    auto *backLighting = panel.findChild<QComboBox *>(QStringLiteral("fillBackLighting"));
    QVERIFY(backLighting);

    PerMeshRenderSettings settings;
    settings.fillMaterial = FillMaterial::Plain;
    panel.setMeshSettings(settings);
    QVERIFY(rowShown(backLighting));
    grab(panel, QStringLiteral("fill_plain.png"));

    settings.fillMaterial = FillMaterial::Pbr;
    panel.setMeshSettings(settings);
    QVERIFY(!rowShown(backLighting));
    grab(panel, QStringLiteral("fill_pbr.png"));
}

QTEST_MAIN(RenderOverlayPanelTests)
#include "test_renderoverlaypanel.moc"
