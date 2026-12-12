// ParameterFormBuilder is the descriptor->editor layer shared by the filter panel
// and the preferences dialog. It used to be a switch buried inside MeshFilterPanel,
// which linked against the whole app and so was never covered; extracted, it needs
// only Document + Qt Widgets and can be exercised directly.
#include "parameterformbuilder.h"
#include "meshfilterpanel.h"
#include "filterpresentation.h"

#include "document.h"
#include "vcgmesh.h"

#include <QFormLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QToolButton>
#include <QSignalSpy>
#include <QTest>
#include <QWidget>

namespace {

MeshFilterParameterDescriptor makeParam(
    const QString &id,
    MeshFilterParameterType type,
    const QVariant &defaultValue,
    const QString &group = QStringLiteral("main"))
{
    MeshFilterParameterDescriptor p;
    p.id = id;
    p.label = id;
    p.type = type;
    p.defaultValue = defaultValue;
    p.group = group;
    return p;
}

std::vector<MeshFilterParameterDescriptor> sampleParameters()
{
    auto intParam = makeParam(QStringLiteral("count"), MeshFilterParameterType::Int, 7);
    intParam.minValue = 0;
    intParam.maxValue = 100;

    auto doubleParam =
        makeParam(QStringLiteral("ratio"), MeshFilterParameterType::Double, 0.25, QStringLiteral("advanced"));
    doubleParam.minValue = 0.0;
    doubleParam.maxValue = 1.0;

    auto enumParam =
        makeParam(QStringLiteral("mode"), MeshFilterParameterType::Enum, QStringLiteral("b"));
    enumParam.enumOptions = {
        { QStringLiteral("a"), QStringLiteral("Alpha") },
        { QStringLiteral("b"), QStringLiteral("Beta") },
    };

    return {
        makeParam(QStringLiteral("enabled"), MeshFilterParameterType::Bool, true),
        intParam,
        doubleParam,
        makeParam(QStringLiteral("name"), MeshFilterParameterType::String, QStringLiteral("hello")),
        enumParam,
    };
}

} // namespace

class ParameterFormTests : public QObject
{
    Q_OBJECT
private slots:
    void buildsEditorsFromDefaults();
    void initialValuesOverrideDefaults();
    void reportsEditedValues();
    void emitsValueChangedOnEdit();
    void advancedVisibilityFollowsGroup();
    void groupHeadingsAppearOncePerGroup();
    void resetRestoresDefaults();
    void resetButtonsRestoreOneValue();
    void inlineHelpShowsEachHelpText();
    void anAbsolutePercentageNamesTheDocumentsUnit();
    void tooltipsAreWrappedRichText();
    void filterShowsMatchingRowsUnderTheirHeadings();
    void skipsDocumentTypesWithoutADocument();
    void enabledWhenGatesOnABool();
    void enabledWhenSupportsNegation();
    void enabledWhenIgnoresBadReferences();
    void enabledWhenGatesOnAnEnumOption();
    void point3fRoleChoosesThePresetList();
    void rotationOpensOnTheViewsEnvironment();
    void optionalMeshReferenceOffersNone();
    void textureReferenceNamesItsZeroChoice();
    void visibilitySetParametersOfferTheSetsByName();
    void filterPanelWidthDoesNotFollowItsTexts();
};

void ParameterFormTests::buildsEditorsFromDefaults()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.build(sampleParameters());

    const MeshFilterParameterValues values = builder.values();
    QCOMPARE(values.value(QStringLiteral("enabled")).toBool(), true);
    QCOMPARE(values.value(QStringLiteral("count")).toInt(), 7);
    QCOMPARE(values.value(QStringLiteral("ratio")).toDouble(), 0.25);
    QCOMPARE(values.value(QStringLiteral("name")).toString(), QStringLiteral("hello"));
    QCOMPARE(values.value(QStringLiteral("mode")).toString(), QStringLiteral("b"));
}

void ParameterFormTests::initialValuesOverrideDefaults()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);

    MeshFilterParameterValues stored;
    stored.insert(QStringLiteral("count"), 42);
    stored.insert(QStringLiteral("mode"), QStringLiteral("a"));
    builder.build(sampleParameters(), stored);

    // Seeded ids take the stored value, the rest keep their descriptor default.
    QCOMPARE(builder.value(QStringLiteral("count")).toInt(), 42);
    QCOMPARE(builder.value(QStringLiteral("mode")).toString(), QStringLiteral("a"));
    QCOMPARE(builder.value(QStringLiteral("ratio")).toDouble(), 0.25);
}

void ParameterFormTests::reportsEditedValues()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.build(sampleParameters());

    auto *spin = qobject_cast<QSpinBox *>(builder.bindingById(QStringLiteral("count"))->editor);
    QVERIFY(spin);
    spin->setValue(13);

    auto *line = qobject_cast<QLineEdit *>(builder.bindingById(QStringLiteral("name"))->editor);
    QVERIFY(line);
    line->setText(QStringLiteral("edited"));

    QCOMPARE(builder.values().value(QStringLiteral("count")).toInt(), 13);
    QCOMPARE(builder.values().value(QStringLiteral("name")).toString(), QStringLiteral("edited"));
}

void ParameterFormTests::emitsValueChangedOnEdit()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.build(sampleParameters());

    QSignalSpy spy(&builder, &ParameterFormBuilder::valueChanged);

    qobject_cast<QCheckBox *>(builder.bindingById(QStringLiteral("enabled"))->editor)->setChecked(false);
    qobject_cast<QDoubleSpinBox *>(builder.bindingById(QStringLiteral("ratio"))->editor)->setValue(0.5);
    qobject_cast<QComboBox *>(builder.bindingById(QStringLiteral("mode"))->editor)->setCurrentIndex(0);

    QCOMPARE(spy.count(), 3);
    QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("enabled"));
    QCOMPARE(spy.at(1).at(0).toString(), QStringLiteral("ratio"));
    QCOMPARE(spy.at(2).at(0).toString(), QStringLiteral("mode"));
}

void ParameterFormTests::advancedVisibilityFollowsGroup()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.build(sampleParameters());
    host.show();

    QVERIFY(builder.hasAdvanced());
    const auto *advanced = builder.bindingById(QStringLiteral("ratio"));
    const auto *plain = builder.bindingById(QStringLiteral("count"));
    QVERIFY(advanced->advanced);
    QVERIFY(!plain->advanced);

    // Advanced rows start hidden; the plain ones are never touched by the toggle.
    QVERIFY(advanced->editor->isHidden());
    builder.setAdvancedVisible(true);
    QVERIFY(!advanced->editor->isHidden());
    QVERIFY(!plain->editor->isHidden());
    builder.setAdvancedVisible(false);
    QVERIFY(advanced->editor->isHidden());
    QVERIFY(!plain->editor->isHidden());
}

// Headings used to be emitted whenever the group changed while walking the descriptor
// order, so a filter declaring main/advanced/main/advanced showed four headings for two
// groups -- and the "Advanced" ones stayed on screen above nothing while the advanced
// parameters were hidden.
void ParameterFormTests::groupHeadingsAppearOncePerGroup()
{
    auto param = [](const QString &id, const QString &group) {
        MeshFilterParameterDescriptor p;
        p.id = id;
        p.label = id;
        p.group = group;
        p.type = MeshFilterParameterType::Bool;
        p.defaultValue = false;
        return p;
    };
    // Interleaved on purpose: this is the ordering that produced the duplicates.
    const std::vector<MeshFilterParameterDescriptor> params{
        param(QStringLiteral("a"), QStringLiteral("main")),
        param(QStringLiteral("b"), QStringLiteral("advanced")),
        param(QStringLiteral("c"), QStringLiteral("main")),
        param(QStringLiteral("d"), QStringLiteral("advanced")),
    };

    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.build(params);
    host.show();

    const auto headings = [&]() {
        QStringList out;
        for (int row = 0; row < layout->rowCount(); ++row) {
            QLayoutItem *spanning = layout->itemAt(row, QFormLayout::SpanningRole);
            if (!spanning || !spanning->widget())
                continue;
            auto *label = qobject_cast<QLabel *>(spanning->widget());
            if (label && !label->isHidden())
                out << label->text();
        }
        return out;
    };

    builder.setAdvancedVisible(true);
    QCOMPARE(headings(), (QStringList{ QStringLiteral("Main"), QStringLiteral("Advanced") }));

    // With the advanced parameters hidden only one group is left, and a lone heading
    // says nothing the form does not already say.
    builder.setAdvancedVisible(false);
    QCOMPARE(headings(), QStringList{});

    // The parameters themselves keep their declared order inside each group.
    QVERIFY(builder.bindingById(QStringLiteral("a")) != nullptr);
    QVERIFY(builder.bindingById(QStringLiteral("c")) != nullptr);
    QVERIFY(builder.bindingById(QStringLiteral("b"))->advanced);
}

void ParameterFormTests::resetRestoresDefaults()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.build(sampleParameters());

    qobject_cast<QSpinBox *>(builder.bindingById(QStringLiteral("count"))->editor)->setValue(99);
    qobject_cast<QComboBox *>(builder.bindingById(QStringLiteral("mode"))->editor)->setCurrentIndex(0);
    QCOMPARE(builder.value(QStringLiteral("count")).toInt(), 99);

    builder.resetToDefaults();
    QCOMPARE(builder.value(QStringLiteral("count")).toInt(), 7);
    QCOMPARE(builder.value(QStringLiteral("mode")).toString(), QStringLiteral("b"));
}

// With reset buttons on, a row's button appears once its value leaves the default and
// puts that one value back, emitting valueChanged like any edit; the other rows keep
// theirs.
void ParameterFormTests::resetButtonsRestoreOneValue()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.setShowsResetButtons(true);
    builder.build(sampleParameters());

    const auto *count = builder.bindingById(QStringLiteral("count"));
    const auto *mode = builder.bindingById(QStringLiteral("mode"));
    QVERIFY(count && count->resetButton && mode && mode->resetButton);
    QVERIFY(count->resetButton->isHidden());
    QVERIFY(builder.isDefault(QStringLiteral("count")));

    qobject_cast<QSpinBox *>(count->editor)->setValue(99);
    qobject_cast<QComboBox *>(mode->editor)->setCurrentIndex(0);
    QVERIFY(!count->resetButton->isHidden());
    QVERIFY(!mode->resetButton->isHidden());
    QVERIFY(!builder.isDefault(QStringLiteral("count")));

    QSignalSpy spy(&builder, &ParameterFormBuilder::valueChanged);
    count->resetButton->click();
    QCOMPARE(builder.value(QStringLiteral("count")).toInt(), 7);
    QVERIFY(builder.isDefault(QStringLiteral("count")));
    QVERIFY(count->resetButton->isHidden());
    QVERIFY(spy.count() >= 1);
    QCOMPARE(spy.last().at(0).toString(), QStringLiteral("count"));
    // The other row is untouched.
    QCOMPARE(builder.value(QStringLiteral("mode")).toString(), QStringLiteral("a"));
    QVERIFY(!mode->resetButton->isHidden());
}

// Inline help puts each help text under its row, in place of the tooltip, and can be
// hidden and shown again, the tooltips taking the help over while it is hidden; without the
// option there is none and the help stays in the tooltips.
void ParameterFormTests::inlineHelpShowsEachHelpText()
{
    std::vector<MeshFilterParameterDescriptor> params = sampleParameters();
    params[1].helpMarkdown = QStringLiteral("How many of them.");
    params[2].helpMarkdown = QStringLiteral("An advanced one.");

    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.setShowsInlineHelp(true);
    builder.build(params);
    const auto *count = builder.bindingById(QStringLiteral("count"));
    QVERIFY(count && count->helpLabel);
    QVERIFY(count->helpLabel->text().contains(QStringLiteral("How many of them.")));
    QVERIFY(count->editor->toolTip().isEmpty());
    QVERIFY(count->formLabel->toolTip().isEmpty());
    QVERIFY(!builder.bindingById(QStringLiteral("enabled"))->helpLabel);   // no help declared

    // Hiding the help hides every help text, and the advanced set coming into view does
    // not bring its help back; showing the help again leaves the hidden advanced set's
    // help hidden.
    const auto *ratio = builder.bindingById(QStringLiteral("ratio"));
    QVERIFY(ratio && ratio->helpLabel);
    QVERIFY(ratio->helpLabel->isHidden());   // advanced parameters start hidden
    builder.setInlineHelpVisible(false);
    QVERIFY(count->helpLabel->isHidden());
    QVERIFY(count->editor->toolTip().contains(QStringLiteral("How many of them.")));
    QVERIFY(count->formLabel->toolTip().contains(QStringLiteral("How many of them.")));
    QVERIFY(count->editor->toolTip().contains(QStringLiteral("default 7")));
    builder.setAdvancedVisible(true);
    QVERIFY(!ratio->formLabel->isHidden());
    QVERIFY(ratio->helpLabel->isHidden());
    builder.setAdvancedVisible(false);
    builder.setInlineHelpVisible(true);
    QVERIFY(!count->helpLabel->isHidden());
    QVERIFY(ratio->helpLabel->isHidden());
    QVERIFY(count->editor->toolTip().isEmpty());

    QWidget plainHost;
    auto *plainLayout = new QFormLayout(&plainHost);
    ParameterFormBuilder plain(plainLayout, &plainHost);
    plain.build(params);
    QVERIFY(!plain.bindingById(QStringLiteral("count"))->helpLabel);
    QVERIFY(plain.bindingById(QStringLiteral("count"))->editor->toolTip().contains(
        QStringLiteral("How many of them.")));
}

// A tooltip is wrapped only if it is rich text, so the help becomes HTML: the markdown spans
// the help texts use turn into their tags rather than showing as asterisks, and a long help is
// given a width.
void ParameterFormTests::tooltipsAreWrappedRichText()
{
    std::vector<MeshFilterParameterDescriptor> params = sampleParameters();
    params[1].helpMarkdown = QStringLiteral(
        "Uses **bold**, `code` and a [link](https://example.org), and then goes on for long enough "
        "to need wrapping, with a first paragraph.\n\nAnd a second one with <angle> brackets & more.");
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.build(params);
    const QString tip = builder.bindingById(QStringLiteral("count"))->editor->toolTip();
    QVERIFY(Qt::mightBeRichText(tip));
    QVERIFY(tip.contains(QStringLiteral("<b>bold</b>")));
    QVERIFY(tip.contains(QStringLiteral("<code>code</code>")));
    QVERIFY(!tip.contains(QLatin1Char('`')));
    QVERIFY(!tip.contains(QStringLiteral("**")));
    QVERIFY(tip.contains(QStringLiteral("a link,")));
    QVERIFY(!tip.contains(QStringLiteral("example.org")));
    QVERIFY(tip.contains(QStringLiteral("&lt;angle&gt;")));
    QVERIFY(tip.contains(QStringLiteral("&amp;")));
    QVERIFY(tip.contains(QStringLiteral("<table width=")));
}

// The search keeps the rows whose label, help, group or option labels contain every word
// typed, ignoring case, under the headings of their groups, and says how many it kept.
void ParameterFormTests::filterShowsMatchingRowsUnderTheirHeadings()
{
    std::vector<MeshFilterParameterDescriptor> params = sampleParameters();
    params[1].helpMarkdown = QStringLiteral("How many of them.");

    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.setShowsInlineHelp(true);
    builder.setAdvancedVisible(true);
    builder.build(params);

    const auto shownRows = [&builder]() {
        QStringList ids;
        for (const auto &binding : builder.bindings())
            if (!binding.formLabel->isHidden())
                ids << binding.descriptor.id;
        return ids;
    };
    const auto headingShown = [layout](const QString &name) {
        for (int row = 0; row < layout->rowCount(); ++row) {
            QLayoutItem *spanning = layout->itemAt(row, QFormLayout::SpanningRole);
            auto *label = spanning ? qobject_cast<QLabel *>(spanning->widget()) : nullptr;
            if (label && label->text() == name)
                return !label->isHidden();
        }
        return false;
    };

    QCOMPARE(builder.setFilter(QStringLiteral("many")), 1); // the help text
    QCOMPARE(shownRows(), QStringList{QStringLiteral("count")});
    QVERIFY(!builder.bindingById(QStringLiteral("count"))->helpLabel->isHidden());
    QVERIFY(headingShown(QStringLiteral("Main")));
    QVERIFY(!headingShown(QStringLiteral("Advanced")));

    QCOMPARE(builder.setFilter(QStringLiteral("BETA")), 1); // an option's label
    QCOMPARE(shownRows(), QStringList{QStringLiteral("mode")});

    QCOMPARE(builder.setFilter(QStringLiteral("advanced")), 1); // the group's name
    QCOMPARE(shownRows(), QStringList{QStringLiteral("ratio")});
    QVERIFY(headingShown(QStringLiteral("Advanced")));
    QVERIFY(!headingShown(QStringLiteral("Main")));

    // Every word has to match.
    QCOMPARE(builder.setFilter(QStringLiteral("count many")), 1);
    QCOMPARE(builder.setFilter(QStringLiteral("count zebra")), 0);
    QVERIFY(!headingShown(QStringLiteral("Main")));

    // Hiding the advanced set still hides it, matched or not.
    builder.setAdvancedVisible(false);
    QCOMPARE(builder.setFilter(QStringLiteral("advanced")), 0);

    builder.setAdvancedVisible(true);
    QCOMPARE(builder.setFilter(QString()), int(params.size()));
    QVERIFY(headingShown(QStringLiteral("Main")));
    QVERIFY(headingShown(QStringLiteral("Advanced")));
}

// A caller with no Document (the preferences dialog) must still get a usable form:
// the mesh/texture/state types are skipped rather than built against a null document.
void ParameterFormTests::skipsDocumentTypesWithoutADocument()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);

    std::vector<MeshFilterParameterDescriptor> params = sampleParameters();
    params.push_back(makeParam(QStringLiteral("srcMesh"), MeshFilterParameterType::Mesh, 0));
    params.push_back(makeParam(QStringLiteral("tex"), MeshFilterParameterType::TextureRef, 0));
    params.push_back(
        makeParam(QStringLiteral("cam"), MeshFilterParameterType::CameraState, QString()));
    builder.build(params);

    QCOMPARE(builder.bindings().size(), sampleParameters().size());
    QVERIFY(builder.bindingById(QStringLiteral("srcMesh")) == nullptr);
    QVERIFY(builder.bindingById(QStringLiteral("tex")) == nullptr);
    QVERIFY(builder.bindingById(QStringLiteral("cam")) == nullptr);
    QVERIFY(builder.bindingById(QStringLiteral("count")) != nullptr);
}

void ParameterFormTests::enabledWhenGatesOnABool()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);

    auto gate = makeParam(QStringLiteral("useRange"), MeshFilterParameterType::Bool, false);
    auto gated = makeParam(QStringLiteral("rangeMax"), MeshFilterParameterType::Double, 1.0);
    gated.enabledWhen = QStringLiteral("useRange");
    builder.build({ gate, gated });

    // Gate starts false, so the dependent row starts disabled...
    QVERIFY(!builder.bindingById(QStringLiteral("rangeMax"))->editor->isEnabled());
    QVERIFY(!builder.bindingById(QStringLiteral("rangeMax"))->formLabel->isEnabled());

    // ...and follows the gate without the caller doing anything.
    qobject_cast<QCheckBox *>(builder.bindingById(QStringLiteral("useRange"))->editor)
        ->setChecked(true);
    QVERIFY(builder.bindingById(QStringLiteral("rangeMax"))->editor->isEnabled());
    QVERIFY(builder.bindingById(QStringLiteral("rangeMax"))->formLabel->isEnabled());
}

void ParameterFormTests::enabledWhenSupportsNegation()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);

    auto gate = makeParam(QStringLiteral("automatic"), MeshFilterParameterType::Bool, true);
    auto gated = makeParam(QStringLiteral("manualValue"), MeshFilterParameterType::Int, 3);
    gated.enabledWhen = QStringLiteral("!automatic");
    builder.build({ gate, gated });

    QVERIFY(!builder.bindingById(QStringLiteral("manualValue"))->editor->isEnabled());
    qobject_cast<QCheckBox *>(builder.bindingById(QStringLiteral("automatic"))->editor)
        ->setChecked(false);
    QVERIFY(builder.bindingById(QStringLiteral("manualValue"))->editor->isEnabled());
}

// `mode=b|c` enables a row while the enum holds one of the options named.
void ParameterFormTests::enabledWhenGatesOnAnEnumOption()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);

    auto gate = makeParam(QStringLiteral("mode"), MeshFilterParameterType::Enum, QStringLiteral("a"));
    gate.enumOptions = { { QStringLiteral("a"), QStringLiteral("Alpha") },
                         { QStringLiteral("b"), QStringLiteral("Beta") },
                         { QStringLiteral("c"), QStringLiteral("Gamma") } };
    auto gated = makeParam(QStringLiteral("detail"), MeshFilterParameterType::Double, 1.0);
    gated.enabledWhen = QStringLiteral("mode=b|c");
    builder.build({ gate, gated });

    auto *combo = qobject_cast<QComboBox *>(builder.bindingById(QStringLiteral("mode"))->editor);
    QVERIFY(combo);
    QVERIFY(!builder.bindingById(QStringLiteral("detail"))->editor->isEnabled());
    combo->setCurrentIndex(combo->findData(QStringLiteral("c")));
    QVERIFY(builder.bindingById(QStringLiteral("detail"))->editor->isEnabled());
    QVERIFY(builder.bindingById(QStringLiteral("detail"))->formLabel->isEnabled());
    combo->setCurrentIndex(combo->findData(QStringLiteral("a")));
    QVERIFY(!builder.bindingById(QStringLiteral("detail"))->editor->isEnabled());
}

// A typo must not leave a control greyed out with no way to re-enable it.
void ParameterFormTests::enabledWhenIgnoresBadReferences()
{
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);

    auto missingGate = makeParam(QStringLiteral("a"), MeshFilterParameterType::Int, 1);
    missingGate.enabledWhen = QStringLiteral("noSuchParameter");
    auto nonBoolGate = makeParam(QStringLiteral("b"), MeshFilterParameterType::Int, 1);
    nonBoolGate.enabledWhen = QStringLiteral("a");
    builder.build({ missingGate, nonBoolGate });

    QVERIFY(builder.bindingById(QStringLiteral("a"))->editor->isEnabled());
    QVERIFY(builder.bindingById(QStringLiteral("b"))->editor->isEnabled());
}

// The three roles offer different presets, and an axis deliberately drops the sign:
// a cylinder along +X is the same cylinder as one along -X, so listing both is noise.
// Roles that do care about the sign (camera directions) keep the full list.
void ParameterFormTests::point3fRoleChoosesThePresetList()
{
    const auto presetsFor = [](const QString &role) {
        QWidget host;
        auto *layout = new QFormLayout(&host);
        ParameterFormBuilder builder(layout, &host);
        auto p = makeParam(QStringLiteral("dir"), MeshFilterParameterType::Point3f,
                           QVector3D(0, 1, 0));
        p.point3fRole = role;
        builder.build({ p });
        QStringList labels;
        auto *combo = builder.bindingById(QStringLiteral("dir"))
                          ->editor->findChild<QComboBox *>();
        for (int i = 0; combo && i < combo->count(); ++i)
            labels << combo->itemText(i);
        return labels;
    };

    QCOMPARE(presetsFor(QStringLiteral("axis")),
             QStringList({ QStringLiteral("Custom"), QStringLiteral("X Axis"),
                           QStringLiteral("Y Axis"), QStringLiteral("Z Axis"),
                           QStringLiteral("View Direction") }));
    QVERIFY(presetsFor(QStringLiteral("direction")).contains(QStringLiteral("-X Axis")));
    QCOMPARE(presetsFor(QStringLiteral("rotation")),
             QStringList({ QStringLiteral("Custom"), QStringLiteral("None"),
                           QStringLiteral("View's Environment") }));
    // Unspecified means "point", which offers places rather than orientations.
    QVERIFY(presetsFor(QString()).contains(QStringLiteral("Mesh BBox Center")));
}

// A rotation parameter opening on the view's environment holds its orientation as a rotation
// vector, the axis scaled by the angle in degrees: what the AO filter reads to light as the
// view does.
void ParameterFormTests::rotationOpensOnTheViewsEnvironment()
{
    Document doc;
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    ParameterFormBuilder::ViewContext view;
    view.environmentOrientation = QQuaternion::fromAxisAndAngle(QVector3D(0, 0, 1), 90.0f)
                                * QQuaternion::fromAxisAndAngle(QVector3D(0, 1, 0), 30.0f);
    builder.setContext({ &doc, [view] { return view; }, {}, {} });
    auto p = makeParam(QStringLiteral("turn"), MeshFilterParameterType::Point3f, QVector3D());
    p.point3fRole = QStringLiteral("rotation");
    p.point3fDefaultPreset = QStringLiteral("viewEnvironment");
    builder.build({ p });

    const QVector3D v = builder.values().value(QStringLiteral("turn")).value<QVector3D>();
    const QQuaternion back = QQuaternion::fromAxisAndAngle(v.normalized(), v.length());
    QVERIFY2(std::abs(QQuaternion::dotProduct(back, view.environmentOrientation)) > 0.9999f,
             qPrintable(QStringLiteral("%1 %2 %3").arg(v.x()).arg(v.y()).arg(v.z())));
}

// A texture reference's choice 0 is "Automatic (per-face assignment)" unless the
// descriptor names it: for Remove Textures it means every texture.
void ParameterFormTests::textureReferenceNamesItsZeroChoice()
{
    Document doc;
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.setContext({ &doc, {}, {}, {} });

    auto named = makeParam(QStringLiteral("texture"), MeshFilterParameterType::TextureRef, 0);
    named.textureAutomaticLabel = QStringLiteral("All textures");
    builder.build({ named, makeParam(QStringLiteral("source"), MeshFilterParameterType::TextureRef, 0) });

    const auto firstChoice = [&](const QString &id) {
        const ParameterFormBuilder::Binding *binding = builder.bindingById(id);
        QComboBox *combo = binding ? binding->editor->findChild<QComboBox *>() : nullptr;
        return combo && combo->count() > 0 ? combo->itemText(0) : QString();
    };
    QCOMPARE(firstChoice(QStringLiteral("texture")), QStringLiteral("All textures"));
    QCOMPARE(firstChoice(QStringLiteral("source")), QStringLiteral("Automatic (per-face assignment)"));
}

// A mesh reference marked meshAllowsNone offers an explicit empty choice and can default
// to it. Without the flag a mesh parameter can never be left unset, which would stop a
// filter like Create Grid -- whose layer reference is only there to take a size from --
// running at all on a document with no layers to point at.
void ParameterFormTests::optionalMeshReferenceOffersNone()
{
    const auto comboFor = [](ParameterFormBuilder &b, const QString &id) {
        const ParameterFormBuilder::Binding *binding = b.bindingById(id);
        return binding ? qobject_cast<QComboBox *>(binding->editor) : nullptr;
    };

    Document empty;
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.setContext({ &empty, {}, {}, {} });

    auto optional = makeParam(QStringLiteral("fitLayer"), MeshFilterParameterType::Mesh, -1);
    optional.meshAllowsNone = true;
    builder.build({ optional,
                    makeParam(QStringLiteral("srcMesh"), MeshFilterParameterType::Mesh, -1) });

    QComboBox *optionalCombo = comboFor(builder, QStringLiteral("fitLayer"));
    QVERIFY(optionalCombo != nullptr);
    QCOMPARE(optionalCombo->count(), 1);
    QCOMPARE(optionalCombo->itemData(0).toInt(), -1);
    QCOMPARE(builder.value(QStringLiteral("fitLayer")).toInt(), -1);

    // The mandatory one gets no empty row, so an empty document leaves it with nothing to
    // offer -- which is exactly why the optional flag has to exist.
    QComboBox *mandatoryCombo = comboFor(builder, QStringLiteral("srcMesh"));
    QVERIFY(mandatoryCombo != nullptr);
    QCOMPARE(mandatoryCombo->count(), 0);

    // With layers present the empty row is still first, still the default, and the layers
    // follow it at their own indices.
    Document doc;
    doc.addMesh(VCGMesh(), QStringLiteral("first"));
    doc.addMesh(VCGMesh(), QStringLiteral("second"));
    doc.setCurrentMeshIndex(1);

    QWidget host2;
    auto *layout2 = new QFormLayout(&host2);
    ParameterFormBuilder builder2(layout2, &host2);
    builder2.setContext({ &doc, {}, {}, {} });

    auto pinned = makeParam(QStringLiteral("pinned"), MeshFilterParameterType::Mesh, 0);
    pinned.meshAllowsNone = true;
    builder2.build({ optional, pinned,
                     makeParam(QStringLiteral("srcMesh"), MeshFilterParameterType::Mesh, -1) });

    QComboBox *withLayers = comboFor(builder2, QStringLiteral("fitLayer"));
    QVERIFY(withLayers != nullptr);
    QCOMPARE(withLayers->count(), 3);
    QCOMPARE(builder2.value(QStringLiteral("fitLayer")).toInt(), -1);
    QCOMPARE(builder2.value(QStringLiteral("pinned")).toInt(), 0);
    // A mandatory reference with a nonsense default still falls back to the current layer.
    QCOMPARE(builder2.value(QStringLiteral("srcMesh")).toInt(), 1);
}

// A visibility-set parameter is a combo of the document's sets whose value is the set's name; with
// no default, each such parameter starts on the next set, so a filter taking two starts on the
// first and the second; and a document with no sets gives an empty combo, not a crash.
void ParameterFormTests::visibilitySetParametersOfferTheSetsByName()
{
    Document doc;
    doc.addMesh(VCGMesh(), QStringLiteral("a"));
    doc.addVisibilitySet(QStringLiteral("front"), { doc.mesh(0).meshId });
    doc.addVisibilitySet(QStringLiteral("side"), { doc.mesh(0).meshId });
    doc.addVisibilitySet(QStringLiteral("back"), { doc.mesh(0).meshId });

    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.setContext({ &doc, {}, {}, {} });
    builder.build({ makeParam(QStringLiteral("moving"), MeshFilterParameterType::VisibilitySet, QVariant()),
                    makeParam(QStringLiteral("reference"), MeshFilterParameterType::VisibilitySet, QVariant()),
                    makeParam(QStringLiteral("pinned"), MeshFilterParameterType::VisibilitySet, QStringLiteral("back")) });

    const auto *moving = qobject_cast<QComboBox *>(builder.bindingById(QStringLiteral("moving"))->editor);
    QVERIFY(moving);
    QCOMPARE(moving->count(), 3);
    QCOMPARE(builder.value(QStringLiteral("moving")).toString(), QStringLiteral("front"));
    QCOMPARE(builder.value(QStringLiteral("reference")).toString(), QStringLiteral("side"));
    QCOMPARE(builder.value(QStringLiteral("pinned")).toString(), QStringLiteral("back"));

    builder.setValues({ { QStringLiteral("moving"), QStringLiteral("back") } });
    QCOMPARE(builder.value(QStringLiteral("moving")).toString(), QStringLiteral("back"));
    // A name that is not there leaves the choice as it was.
    builder.setValues({ { QStringLiteral("moving"), QStringLiteral("gone") } });
    QCOMPARE(builder.value(QStringLiteral("moving")).toString(), QStringLiteral("back"));

    Document empty;
    QWidget host2;
    auto *layout2 = new QFormLayout(&host2);
    ParameterFormBuilder builder2(layout2, &host2);
    builder2.setContext({ &empty, {}, {}, {} });
    builder2.build({ makeParam(QStringLiteral("moving"), MeshFilterParameterType::VisibilitySet, QVariant()) });
    QCOMPARE(builder2.value(QStringLiteral("moving")).toString(), QString());
}

// The absolute half of an abs/perc parameter is a length: it says "abs" until the user has said what
// the document's unit is, then the unit, and it follows the document when the unit is set again.
void ParameterFormTests::anAbsolutePercentageNamesTheDocumentsUnit()
{
    Document doc;
    QWidget host;
    auto *layout = new QFormLayout(&host);
    ParameterFormBuilder builder(layout, &host);
    builder.setContext({ &doc, {}, {}, {} });
    auto radius = makeParam(QStringLiteral("radius"), MeshFilterParameterType::AbsPerc, 1.0);
    radius.minValue = 0.0;
    radius.maxValue = 10.0;
    builder.build({ radius });

    // The first label in the editor is the one after the absolute value; the second is the "%".
    const QList<QLabel *> labels = builder.bindingById(QStringLiteral("radius"))->editor->findChildren<QLabel *>();
    QCOMPARE(labels.size(), 2);
    QCOMPARE(labels[0]->text(), QStringLiteral("abs"));

    doc.setUnit(LengthUnit::Millimeter);
    QCOMPARE(labels[0]->text(), QStringLiteral("mm"));
    doc.setUnit(LengthUnit::Foot);
    QCOMPARE(labels[0]->text(), QStringLiteral("ft"));
    QVERIFY(doc.undo());
    QCOMPARE(labels[0]->text(), QStringLiteral("mm"));
    QCOMPARE(labels[1]->text(), QStringLiteral("%"));

    // A form built after the unit was set starts with it.
    QWidget later;
    auto *laterLayout = new QFormLayout(&later);
    ParameterFormBuilder laterBuilder(laterLayout, &later);
    laterBuilder.setContext({ &doc, {}, {}, {} });
    laterBuilder.build({ radius });
    QCOMPARE(laterBuilder.bindingById(QStringLiteral("radius"))->editor->findChildren<QLabel *>()[0]->text(),
             QStringLiteral("mm"));

    // With no document -- the preferences dialog -- there is no unit to name.
    QWidget bare;
    auto *bareLayout = new QFormLayout(&bare);
    ParameterFormBuilder bareBuilder(bareLayout, &bare);
    bareBuilder.build({ radius });
    QCOMPARE(bareBuilder.bindingById(QStringLiteral("radius"))->editor->findChildren<QLabel *>()[0]->text(),
             QStringLiteral("abs"));
}

// The panel's texts wrap: the filter whose "Modifies:" and "Removes:" lines are the longest must not make the panel wider than its parameters need. Unwrapped, that one
// line once widened the whole dock to most of the window.
void ParameterFormTests::filterPanelWidthDoesNotFollowItsTexts()
{
    Document doc;
    const auto effects = [](const MeshFilterDescriptor &d) {
        return FilterPresentation::modifiedDataLabels(d.outputModifies + d.outputDrops).join(QStringLiteral(", "));
    };
    const std::vector<Document::FilterInfo> infos = doc.filterInfos(); // widest points into it
    const Document::FilterInfo *widest = nullptr;
    for (const Document::FilterInfo &info : infos)
        if (!widest || effects(info.descriptor).size() > effects(widest->descriptor).size())
            widest = &info;
    // Long enough that one unwrapped line would be wider than the bound below.
    QVERIFY(widest && effects(widest->descriptor).size() >= 80);
    MeshFilterPanel panel(&doc);
    panel.reloadFilters();
    panel.selectFilterByKey(widest->key);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    const int width = panel.minimumSizeHint().width();
    QVERIFY2(width < 500, qPrintable(QStringLiteral("%1 makes the panel at least %2 px wide")
                                         .arg(widest->descriptor.id).arg(width)));
}

QTEST_MAIN(ParameterFormTests)
#include "test_parameterform.moc"
