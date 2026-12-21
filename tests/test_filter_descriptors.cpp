#include <QtTest/QtTest>

#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <utility>
#include <QSet>

#include "document.h"
#include "filterpresentation.h"
#include "mathmarkdownrenderer.h"
#include "meshscalars.h"
#include "filtercategories.h"
#include "selectionscope.h"

#include <vcg/complex/algorithms/create/platonic.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>

#include <wrap/io_trimesh/io_mask.h>

// Descriptor conformance: every invariant that can be decided from a filter's
// manifest entry alone, checked once per filter, with the filter id as the row
// tag so a failure names the offender instead of the sweep.
//
// Nothing here loads a mesh into a filter or runs one. What it does need is a
// document, because descriptors are resolved against one: a bound token such as
// "@bboxDiagTenth" or "@qualityFMax" is only a number once there is a mesh to
// measure. The fixture below therefore has a real bounding box and a quality
// range at both vertex and face level, so bound ranges resolve to something
// meaningful and a parameter whose default falls outside its own range shows up
// -- which is how sample_offset_surface_recursively's Offset was found to be
// unusable at its default.
//
// The complementary sweep -- can every filter actually run -- belongs in a
// separate suite; this one stays fast (milliseconds) and covers all of them.

namespace {

// Recognised codes for MeshFilterDescriptor::outputModifies. Two letters -- element
// class then attribute -- except FES, whose element class is the side of a triangle
// and so has no letter of its own in the grid.
const QSet<QString> &outputModifyCodes()
{
    static const QSet<QString> codes = {
        QStringLiteral("VG"), QStringLiteral("VN"), QStringLiteral("VC"),
        QStringLiteral("VQ"), QStringLiteral("VT"), QStringLiteral("VA"),
        QStringLiteral("VS"), QStringLiteral("FV"), QStringLiteral("FN"),
        QStringLiteral("FC"), QStringLiteral("FQ"), QStringLiteral("FA"),
        QStringLiteral("FS"), QStringLiteral("FP"), QStringLiteral("WT"),
        QStringLiteral("TX"), QStringLiteral("TM"),
        // Polyline edge elements, not the sides of triangles.
        QStringLiteral("EC"), QStringLiteral("EQ"), QStringLiteral("ES"),
        QStringLiteral("EA"),
        // The sides of triangles: the three face-edge selection bits each face carries.
        QStringLiteral("FES")
    };
    return codes;
}

// Recognised codes for MeshFilterDescriptor::inputPrepare.
const QSet<QString> &inputPrepareCodes()
{
    static const QSet<QString> codes = {
        QStringLiteral("FF"), QStringLiteral("VF"), QStringLiteral("VE"), QStringLiteral("BorderFF"),
        QStringLiteral("BorderVF"), QStringLiteral("FNorm"), QStringLiteral("VNorm"),
        QStringLiteral("BBox"), QStringLiteral("FMark"), QStringLiteral("VMark"),
        QStringLiteral("Mark"), QStringLiteral("VTex"), QStringLiteral("VT"),
        QStringLiteral("WTex"), QStringLiteral("WT"), QStringLiteral("CurvDir")
    };
    return codes;
}

bool isNumericParameter(MeshFilterParameterType type)
{
    return type == MeshFilterParameterType::Int
        || type == MeshFilterParameterType::Double
        || type == MeshFilterParameterType::AbsPerc;
}

// A number, once tokens have been resolved. An unset or symbolic value is "no bound".
bool asBound(const QVariant &v, double &out)
{
    if (!v.isValid() || v.isNull())
        return false;
    if (v.userType() == QMetaType::QString)
        return false;
    bool ok = false;
    const double d = v.toDouble(&ok);
    if (!ok || !std::isfinite(d))
        return false;
    out = d;
    return true;
}

// A sphere carrying every attribute a descriptor can bind a range to, with
// quality varying at both vertex and face level so @qualityVMin/@qualityFMax
// resolve to a genuine interval rather than a degenerate point.
void buildFixture(VCGMesh &mesh)
{
    mesh.Clear();
    vcg::tri::Sphere(mesh, 3);
    mesh.vert.EnableTexCoord();
    mesh.face.EnableWedgeTexCoord();
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);

    for (auto &v : mesh.vert) {
        v.C() = vcg::Color4b(200, 180, 160, 255);
        v.Q() = v.P().X();
        v.T().U() = 0.5f + 0.4f * v.P().X();
        v.T().V() = 0.5f + 0.4f * v.P().Y();
    }
    for (size_t i = 0; i < mesh.face.size(); ++i) {
        auto &f = mesh.face[i];
        f.C() = vcg::Color4b(160, 180, 200, 255);
        f.Q() = float(i) / float(std::max<size_t>(1, mesh.face.size() - 1));
        f.WT(0) = VCGFace::TexCoordType(0.0f, 0.0f);
        f.WT(1) = VCGFace::TexCoordType(1.0f, 0.0f);
        f.WT(2) = VCGFace::TexCoordType(0.0f, 1.0f);
        for (int corner = 0; corner < 3; ++corner)
            f.WT(corner).N() = 0;
    }
}

int fixtureIoMask()
{
    using vcg::tri::io::Mask;
    return Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_VERTCOLOR
         | Mask::IOM_VERTQUALITY | Mask::IOM_VERTTEXCOORD
         | Mask::IOM_FACEINDEX | Mask::IOM_FACENORMAL | Mask::IOM_FACECOLOR
         | Mask::IOM_FACEQUALITY | Mask::IOM_WEDGTEXCOORD;
}

// The first HTML tag in some Markdown that Qt's importer never sees closed, or an empty
// string: a void element written <br> rather than <br/>, a closing tag that is not the
// innermost open one, or a tag left open. Code spans are literal and are skipped.
QString unclosedHtmlTag(QString markdown)
{
    static const QRegularExpression codeSpan(QStringLiteral("`[^`]*`"));
    static const QRegularExpression tag(
        QStringLiteral("<(/?)([A-Za-z][A-Za-z0-9]*)\\b[^>]*?(/?)>"));
    static const QSet<QString> voidElements = {
        QStringLiteral("area"), QStringLiteral("base"), QStringLiteral("br"),
        QStringLiteral("col"), QStringLiteral("embed"), QStringLiteral("hr"),
        QStringLiteral("img"), QStringLiteral("input"), QStringLiteral("link"),
        QStringLiteral("meta"), QStringLiteral("source"), QStringLiteral("track"),
        QStringLiteral("wbr")
    };
    markdown.remove(codeSpan);
    QStringList open;
    for (auto it = tag.globalMatch(markdown); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        const QString name = m.captured(2).toLower();
        if (!m.captured(3).isEmpty())
            continue; // self-closed, <br/>
        if (m.captured(1).isEmpty()) {
            if (voidElements.contains(name))
                return m.captured(0);
            open << name;
        } else if (open.isEmpty() || open.takeLast() != name) {
            return m.captured(0);
        }
    }
    return open.isEmpty() ? QString() : QStringLiteral("<%1>").arg(open.last());
}

} // namespace

class FilterDescriptorTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void registryIsPopulated();
    void filterIdsAreUnique();
    void pythonNamesAreUnique();
    void descriptorConforms_data();
    void descriptorConforms();
    void selectionFiltersDeclareWhatTheySelect();
    void scalarWritersNameWhatTheyWrite();
    void expressionVariablesCannotNameAScalar();
    void selectionScopeIsDeclaredNotHandWritten();
    void transformResultIsDeclaredNotHandWritten();
    void singleMeshFiltersUseTheCurrentLayer();
    void twoLayerFiltersChangeTheCurrentLayer();
    void layerCreatingFiltersDeclareAnOutputTag();
    void alignmentFiltersStateTheirStartingAlignment();
    void open3dLengthsAreScaleRelativeNotZeroMeansDerive();
    void searchRanksTheReferenceQueries();
    void searchAliasesCoverTheRejectedSynonyms();

private:
    // Parsed once: the ratified verbs of docs/design/vocabulary.md section 3.
    void loadLexicon();
    // Parsed once: every plugin source, concatenated, for the dispatchability check.
    void loadPluginSources();

    void checkIdentity(const MeshFilterDescriptor &d, QStringList &problems) const;
    void checkClassification(const MeshFilterDescriptor &d, QStringList &problems) const;
    void checkParameters(const MeshFilterDescriptor &d, QStringList &problems) const;
    void checkHelpText(const MeshFilterDescriptor &d, QStringList &problems) const;
    void checkCodes(const MeshFilterDescriptor &d, QStringList &problems) const;
    void checkScalarOutputs(const MeshFilterDescriptor &d, QStringList &problems) const;
    void checkReferences(const MeshFilterDescriptor &d, QStringList &problems) const;

    Document m_doc;
    std::vector<Document::FilterInfo> m_infos;
    QSet<QString> m_verbs;
    QSet<QString> m_appliedRoots;
    QStringList m_namedResults;
    QString m_pluginSources;
};

void FilterDescriptorTests::initTestCase()
{
    VCGMesh fixture;
    buildFixture(fixture);
    // Two layers, so descriptors binding @otherMeshIndex resolve to a real one.
    m_doc.addMesh(fixture, QStringLiteral("fixture"), fixtureIoMask());
    m_doc.addMesh(fixture, QStringLiteral("fixture other"), fixtureIoMask());
    m_doc.setCurrentMeshIndex(0);

    m_infos = m_doc.filterInfos();
    QVERIFY2(!m_infos.empty(), "filter registry is empty");

    loadLexicon();
    loadPluginSources();
}

// Section 3 of the vocabulary lists the ratified verbs in a table, one row per
// verb (a couple of rows carry several). Below the `Estimate` footnote come the
// commentary blocks, which quote *rejected* words in backticked tables -- the
// vcglib `Update*` mapping -- so parsing past it would admit exactly the words
// the lexicon exists to keep out.
void FilterDescriptorTests::loadLexicon()
{
    QFile doc(QStringLiteral(TEST_SOURCE_DIR "/docs/design/vocabulary.md"));
    QVERIFY2(doc.open(QIODevice::ReadOnly | QIODevice::Text),
             "cannot open docs/design/vocabulary.md");
    const QString text = QString::fromUtf8(doc.readAll());
    doc.close();

    const int start = text.indexOf(QStringLiteral("## 3. Verb lexicon"));
    QVERIFY2(start >= 0, "vocabulary.md has no '## 3. Verb lexicon' section");
    int end = text.indexOf(QStringLiteral("\n## "), start + 1);
    if (end < 0)
        end = text.size();
    QString section = text.mid(start, end - start);

    const int ratifiedEnd = section.indexOf(QStringLiteral("`Estimate` is permitted"));
    QVERIFY2(ratifiedEnd > 0, "section 3 no longer carries the `Estimate` footnote that "
                              "marks the end of the ratified lexicon");
    section.truncate(ratifiedEnd);

    static const QRegularExpression rowRe(
        QStringLiteral("^\\|\\s*((?:`[A-Za-z]+`(?:,\\s*)?)+)\\s*\\|"));
    static const QRegularExpression tickRe(QStringLiteral("`([A-Za-z]+)`"));
    const QStringList lines = section.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QRegularExpressionMatch m = rowRe.match(line);
        if (!m.hasMatch())
            continue;
        auto it = tickRe.globalMatch(m.captured(1));
        while (it.hasNext())
            m_verbs.insert(it.next().captured(1));
    }
    // The closed group of attribute-editing verbs is admitted as prose, not as rows.
    const int groupAt = section.indexOf(QStringLiteral("**Attribute-editing verbs**"));
    if (groupAt >= 0) {
        const int groupEnd = section.indexOf(QStringLiteral("\n\n"), groupAt);
        auto it = tickRe.globalMatch(section.mid(groupAt, groupEnd - groupAt));
        while (it.hasNext())
            m_verbs.insert(it.next().captured(1));
    }
    QVERIFY2(m_verbs.size() > 25,
             qPrintable(QStringLiteral("parsed only %1 verbs from the lexicon; the table "
                                       "format probably changed").arg(m_verbs.size())));
    QVERIFY(m_verbs.contains(QStringLiteral("Compute")));
    QVERIFY2(!m_verbs.contains(QStringLiteral("Update")), "`Update` is documented as rejected");

    // Roots whose renaming round has been applied. Extend as each round lands; the
    // pending ones are known not to conform yet and would only add noise here.
    m_appliedRoots = {
        QStringLiteral("Meshing"), QStringLiteral("Attribute"),
        QStringLiteral("Creation"), QStringLiteral("Geometry"),
        QStringLiteral("Selection"), QStringLiteral("Repair"),
        QStringLiteral("Document"), QStringLiteral("Parametrization"),
        QStringLiteral("Measurement"), QStringLiteral("Transfer"),
        QStringLiteral("Texture")
    };
    // The named-result exception in vocabulary.md section 6: a filter whose output
    // *is* a conventionally named object may be a noun phrase.
    m_namedResults = {
        QStringLiteral("Mesh Union"), QStringLiteral("Mesh Intersection"),
        QStringLiteral("Mesh Difference"), QStringLiteral("Mesh Symmetric Difference"),
        QStringLiteral("Mesh CSG Expression")
    };
}

void FilterDescriptorTests::loadPluginSources()
{
    QDirIterator it(QStringLiteral(TEST_SOURCE_DIR "/plugins"),
                    {QStringLiteral("*.cpp"), QStringLiteral("*.h")},
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        // Vendored upstream trees carry their own unrelated string literals.
        if (path.contains(QStringLiteral("/upstream/")))
            continue;
        QFile f(path);
        if (f.open(QIODevice::ReadOnly))
            m_pluginSources += QString::fromUtf8(f.readAll());
    }
    QVERIFY2(m_pluginSources.size() > 100000, "could not read the plugin sources");
}

void FilterDescriptorTests::registryIsPopulated()
{
    // A registry that silently shrinks -- a plugin dropped from the build, a manifest
    // that failed to parse -- would make every other row in this suite vacuous.
    QVERIFY2(m_infos.size() > 300,
             qPrintable(QStringLiteral("only %1 filters registered").arg(m_infos.size())));
}

void FilterDescriptorTests::filterIdsAreUnique()
{
    QSet<QString> seen;
    QStringList duplicates;
    for (const auto &info : m_infos) {
        if (seen.contains(info.descriptor.id))
            duplicates << info.descriptor.id;
        seen.insert(info.descriptor.id);
    }
    QVERIFY2(duplicates.isEmpty(),
             qPrintable(QStringLiteral("duplicate filter id(s): %1")
                            .arg(duplicates.join(QStringLiteral(", ")))));
}

// The Python API dispatches on this name, so a collision makes one of the two
// filters unreachable from a script.
void FilterDescriptorTests::pythonNamesAreUnique()
{
    QHash<QString, QString> owner;
    QStringList collisions;
    for (const auto &info : m_infos) {
        const QString python = info.descriptor.effectivePythonName();
        const auto it = owner.constFind(python);
        if (it != owner.constEnd())
            collisions << QStringLiteral("%1: %2 and %3").arg(python, it.value(),
                                                              info.descriptor.id);
        else
            owner.insert(python, info.descriptor.id);
    }
    QVERIFY2(collisions.isEmpty(),
             qPrintable(QStringLiteral("colliding Python name(s):\n  %1")
                            .arg(collisions.join(QStringLiteral("\n  ")))));
}

void FilterDescriptorTests::descriptorConforms_data()
{
    QTest::addColumn<QString>("key");
    for (const auto &info : m_infos)
        QTest::newRow(qPrintable(info.descriptor.id)) << info.key;
}

void FilterDescriptorTests::descriptorConforms()
{
    QFETCH(QString, key);

    const auto it = std::find_if(m_infos.begin(), m_infos.end(),
                                 [&](const Document::FilterInfo &fi) { return fi.key == key; });
    QVERIFY2(it != m_infos.end(), qPrintable(QStringLiteral("no descriptor for key %1").arg(key)));
    const MeshFilterDescriptor &d = it->descriptor;

    // Every problem with this filter is collected before failing, so one run tells
    // you everything wrong with it rather than one thing per edit-build-run cycle.
    QStringList problems;
    checkIdentity(d, problems);
    checkClassification(d, problems);
    checkParameters(d, problems);
    checkHelpText(d, problems);
    checkCodes(d, problems);
    checkReferences(d, problems);

    QVERIFY2(problems.isEmpty(),
             qPrintable(QStringLiteral("%1: %2 problem(s):\n  %3")
                            .arg(d.id, QString::number(problems.size()),
                                 problems.join(QStringLiteral("\n  ")))));
}

void FilterDescriptorTests::checkIdentity(const MeshFilterDescriptor &d,
                                          QStringList &problems) const
{
    static const QRegularExpression identifierRe(QStringLiteral("^[a-z][a-z0-9_]*$"));

    if (!identifierRe.match(d.id).hasMatch())
        problems << QStringLiteral("id '%1' is not lower_snake_case").arg(d.id);
    if (d.name.trimmed().isEmpty())
        problems << QStringLiteral("empty display name");
    if (d.name != d.name.trimmed())
        problems << QStringLiteral("display name '%1' has surrounding whitespace").arg(d.name);
    if (d.shortDescription.trimmed().isEmpty())
        problems << QStringLiteral("empty shortDescription");

    const QString python = d.effectivePythonName();
    if (!identifierRe.match(python).hasMatch())
        problems << QStringLiteral("Python name '%1' is not lower_snake_case").arg(python);

    // The naming grammar of vocabulary.md section 6, enforced for the category roots
    // whose renaming round has landed. A filter carrying a second category in an
    // applied root while belonging to a pending one is judged by its primary.
    const QString name = d.name.trimmed();
    if (name.isEmpty() || d.categories.isEmpty())
        return;
    const QString root = d.categories.front().section(QLatin1Char('/'), 0, 0);
    if (!m_appliedRoots.contains(root))
        return;
    for (const QString &named : m_namedResults) {
        if (name.startsWith(named))
            return;
    }
    if (name.contains(QLatin1Char(':'))) {
        problems << QStringLiteral("display name '%1' repeats the category with a colon")
                        .arg(name);
        return;
    }
    const QString first = name.section(QLatin1Char(' '), 0, 0);
    if (!m_verbs.contains(first)) {
        problems << QStringLiteral("display name '%1' leads with '%2', which is not in the "
                                   "verb lexicon").arg(name, first);
    }
}

void FilterDescriptorTests::checkClassification(const MeshFilterDescriptor &d,
                                                QStringList &problems) const
{
    if (d.categories.isEmpty()) {
        problems << QStringLiteral("no categories");
        return;
    }
    for (const QString &c : d.categories) {
        if (!FilterCategories::isValid(c))
            problems << QStringLiteral("category '%1' is not in the ontology").arg(c);
    }

    // A descriptor declares an id; the plugin dispatches on that same string, held as
    // a literal in its own source. Nothing links the two, so a rename that updates one
    // and not the other leaves a filter that is listed, enabled, and refuses when
    // picked. Checked against the sources because on this document most filters would
    // never reach their plugin anyway.
    if (!m_pluginSources.contains(QStringLiteral("\"%1\"").arg(d.id)))
        problems << QStringLiteral("id appears in no plugin source, so nothing dispatches it");
}

void FilterDescriptorTests::checkParameters(const MeshFilterDescriptor &d,
                                            QStringList &problems) const
{
    QSet<QString> ids;
    for (const auto &p : d.parameters) {
        if (p.id.trimmed().isEmpty()) {
            problems << QStringLiteral("a parameter has an empty id");
            continue;
        }
        if (ids.contains(p.id))
            problems << QStringLiteral("parameter '%1' is declared twice").arg(p.id);
        ids.insert(p.id);

        if (p.label.trimmed().isEmpty())
            problems << QStringLiteral("parameter '%1' has no label").arg(p.id);
        if (p.helpMarkdown.trimmed().isEmpty())
            problems << QStringLiteral("parameter '%1' has no help text").arg(p.id);

        if (p.type == MeshFilterParameterType::Enum && !p.enumOptionsSource.isEmpty()) {
            // Listed at run time: the source must be one the framework knows
            if (!isKnownEnumOptionsSource(p.enumOptionsSource))
                problems << QStringLiteral("enum parameter '%1' names an unknown options source '%2'")
                                .arg(p.id, p.enumOptionsSource);
        } else if (p.type == MeshFilterParameterType::Enum) {
            if (p.enumOptions.empty()) {
                problems << QStringLiteral("enum parameter '%1' declares no options").arg(p.id);
            } else {
                QSet<QString> optionIds;
                for (const auto &o : p.enumOptions) {
                    if (optionIds.contains(o.id)) {
                        problems << QStringLiteral("enum parameter '%1' repeats option '%2'")
                                        .arg(p.id, o.id);
                    }
                    optionIds.insert(o.id);
                    if (o.label.trimmed().isEmpty()) {
                        problems << QStringLiteral("enum parameter '%1' option '%2' has no label")
                                        .arg(p.id, o.id);
                    }
                }
                const QString def = p.defaultValue.toString();
                if (!optionIds.contains(def)) {
                    problems << QStringLiteral("enum parameter '%1' defaults to '%2', which is "
                                               "not one of its options").arg(p.id, def);
                }
            }
        }

        // Ranges are checked after token resolution, so a default that only violates
        // its bound once a mesh is present -- a fixed number against an "@bboxDiag"
        // range -- is caught here and not left for a user to discover.
        if (isNumericParameter(p.type)) {
            double minimum = 0.0;
            double maximum = 0.0;
            double value = 0.0;
            const bool hasMin = asBound(p.minValue, minimum);
            const bool hasMax = asBound(p.maxValue, maximum);
            const bool hasValue = asBound(p.defaultValue, value);
            if (hasMin && hasMax && minimum >= maximum) {
                problems << QStringLiteral("parameter '%1' has an empty range [%2, %3]")
                                .arg(p.id).arg(minimum).arg(maximum);
            }
            if (hasValue && hasMin && value < minimum) {
                problems << QStringLiteral("parameter '%1' defaults to %2, below its minimum %3")
                                .arg(p.id).arg(value).arg(minimum);
            }
            if (hasValue && hasMax && value > maximum) {
                problems << QStringLiteral("parameter '%1' defaults to %2, above its maximum %3")
                                .arg(p.id).arg(value).arg(maximum);
            }
        }
    }

    // enabledWhen names the bool parameter that gates the editor (`flag`, `!flag`), or an enum
    // and the options it is enabled for (`mode=a|b`); a typo silently leaves the control
    // permanently enabled.
    for (const auto &p : d.parameters) {
        QString gate = p.enabledWhen;
        if (gate.startsWith(QLatin1Char('!')))
            gate = gate.mid(1);
        if (gate.isEmpty())
            continue;
        if (const int equals = gate.indexOf(QLatin1Char('=')); equals > 0) {
            const QString enumId = gate.left(equals);
            const auto it = std::find_if(d.parameters.begin(), d.parameters.end(),
                                         [&](const auto &q) { return q.id == enumId; });
            if (it == d.parameters.end() || it->type != MeshFilterParameterType::Enum) {
                problems << QStringLiteral("parameter '%1' is gated on '%2', which is not an enum "
                                           "it declares").arg(p.id, enumId);
                continue;
            }
            for (const QString &option : gate.mid(equals + 1).split(QLatin1Char('|'))) {
                const bool listed = std::any_of(it->enumOptions.begin(), it->enumOptions.end(),
                                                [&](const auto &o) { return o.id == option; });
                if (!listed) {
                    problems << QStringLiteral("parameter '%1' is gated on option '%2', which "
                                               "'%3' does not offer").arg(p.id, option, enumId);
                }
            }
            continue;
        }
        if (!ids.contains(gate)) {
            problems << QStringLiteral("parameter '%1' is gated on '%2', which it does not "
                                       "declare").arg(p.id, gate);
        }
    }

    // See docs/design/filter_organization.md#randomseed: a randomized filter offers a seed, and 0 means
    // "fresh every run". Which filters must have one is asserted elsewhere; this pins
    // the shape wherever the parameter appears.
    for (const auto &p : d.parameters) {
        if (p.id != QStringLiteral("randomSeed"))
            continue;
        if (p.type != MeshFilterParameterType::Int)
            problems << QStringLiteral("randomSeed is not an int");
        if (p.defaultValue.toInt() != 0)
            problems << QStringLiteral("randomSeed does not default to 0");
    }
}

// A literal backslash-n in help text, which the help box shows to the reader rather than
// breaking the paragraph. It comes from over-applying the LaTeX rule in
// docs/design/adding_a_filter.md -- "every LaTeX backslash must be escaped as \\" -- to
// `\n`, which is JSON's own newline escape and must stay single. 148 of these had reached
// the help box across three plugins before anyone looked.
//
// A LaTeX command is exempt: \nabla, \ne, \ni and \nu really are an escaped backslash
// followed by letters -- but only a lowercase one, because no LaTeX command starts
// with \n and a capital. \nThe is a paragraph break before a capitalised word, and
// exempting every letter rather than only lowercase ones is how five of these got
// past the first sweep.
void FilterDescriptorTests::checkHelpText(const MeshFilterDescriptor &d,
                                          QStringList &problems) const
{
    static const QRegularExpression literalBreak(QStringLiteral("\\\\n(?![a-z])"));

    const auto check = [&](const QString &text, const QString &where) {
        if (text.contains(literalBreak)) {
            problems << QStringLiteral("%1 contains a literal \\n; a paragraph break is a "
                                       "real newline, written \\n once in JSON").arg(where);
        }
    };
    check(d.shortDescription, QStringLiteral("shortDescription"));
    check(d.longDescriptionMarkdown, QStringLiteral("longDescriptionMarkdown"));
    for (const auto &p : d.parameters)
        check(p.helpMarkdown, QStringLiteral("help for parameter '%1'").arg(p.id));

    // HTML in the Markdown fields that Qt's importer never sees closed. After a <br>, or a
    // <li> left open, Qt 6.11's setMarkdown drops the plain text and links of everything
    // that follows, across paragraphs, and keeps only code spans: 42 help texts, 16 of them
    // the expression filters', showed a run of variable names where their prose had been.
    const auto checkHtml = [&](const QString &text, const QString &where) {
        const QString tag = unclosedHtmlTag(text);
        if (!tag.isEmpty()) {
            problems << QStringLiteral("%1 has HTML that is never closed, %2, and the help box "
                                       "drops all the text after it; write Markdown (a line "
                                       "ending in \\ breaks it), or close the tag (<br/>)")
                            .arg(where, tag);
        }
    };
    checkHtml(d.longDescriptionMarkdown, QStringLiteral("longDescriptionMarkdown"));
    for (const auto &p : d.parameters)
        checkHtml(p.helpMarkdown, QStringLiteral("help for parameter '%1'").arg(p.id));

    // A formula the help's parser (JKQTMathText) rejects is shown as its raw LaTeX source,
    // which nothing else notices: Compute Sphere Accessibility shipped \lVert ... \rVert,
    // a standard command this parser does not know. The check is the renderer's own, so it
    // agrees with the help by construction. Only the long description is drawn with math;
    // parameter help is plain text.
    for (const QString &formula : MathMarkdownRenderer::unrenderableFormulas(d.longDescriptionMarkdown)) {
        problems << QStringLiteral("longDescriptionMarkdown has a formula the help cannot draw, "
                                   "shown as raw LaTeX instead: %1").arg(formula);
    }

    // A publication belongs in the manifest's references, attached with referenceIds, which
    // the help, the [bib]/[doi]/[web] buttons and references.bib are all generated from; a
    // citation typed into the description reaches none of them. 31 descriptions carried one
    // until 2026-10. Only the cheap, unmistakable half of them is caught here -- a DOI link,
    // or a line opening with "Reference:" -- since prose such as "(Hoppe et al.)" is fine.
    static const QRegularExpression typedCitation(
        QStringLiteral("doi\\.org/|\\bdoi:\\s*10\\.|(^|\\n)\\s*(\\*\\*)?References?:"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch citation = typedCitation.match(d.longDescriptionMarkdown);
    if (citation.hasMatch()) {
        problems << QStringLiteral("longDescriptionMarkdown cites a publication (\"%1\"); declare "
                                   "it in the manifest's references and attach it with "
                                   "referenceIds")
                        .arg(citation.captured(0).trimmed());
    }

    // shortDescription is the one text field that is NOT Markdown. It goes to
    // QLabel::setText in the filter panel and to the tooltips in the Filters menu and the
    // results list, so anything written for a renderer is shown to the reader as its own
    // punctuation: **bold** keeps its asterisks, $x$ its dollars, a [link](url) both
    // halves. A newline is a hard break in a label meant to hold one line.
    //
    // Square brackets on their own are left alone -- "maps to [0,1]" is ordinary prose --
    // and so is a bare "<", which reads as "less than"; only a tag-shaped "<b" would make
    // QLabel treat the whole string as rich text.
    static const std::pair<QRegularExpression, const char *> kPlainTextRules[] = {
        { QRegularExpression(QStringLiteral("\n")),          "a newline" },
        { QRegularExpression(QStringLiteral("\\*")),          "a Markdown emphasis marker '*'" },
        { QRegularExpression(QStringLiteral("`")),            "a Markdown code backtick" },
        { QRegularExpression(QStringLiteral("\\$")),          "a LaTeX '$'" },
        { QRegularExpression(QStringLiteral("\\]\\(")),       "a Markdown link" },
        { QRegularExpression(QStringLiteral("<[A-Za-z/]")),   "an HTML tag" },
    };
    for (const auto &[pattern, what] : kPlainTextRules) {
        if (d.shortDescription.contains(pattern)) {
            problems << QStringLiteral("shortDescription contains %1; that field is plain "
                                       "text, shown verbatim in a label and a tooltip")
                            .arg(QLatin1String(what));
        }
    }
}

void FilterDescriptorTests::checkCodes(const MeshFilterDescriptor &d,
                                       QStringList &problems) const
{
    // outputModifies says which attributes of the *current mesh* a filter rewrites, and
    // the framework reads it only for that: to refresh the polygon face-count cache when
    // FV/FP appear, and to take the cheap selection-delta undo path when nothing but
    // VS/FS does. On a filter that produces new layers instead there is no current mesh
    // being modified, so the codes describe nothing and the two consumers above would be
    // acting on a mesh the filter never touched. 28 filters had accumulated one anyway.
    // The one exception is a scalar code named in scalarOutputs: a filter that creates layers
    // can still write its source layer's scalar (Sample Surface by Voronoi Relaxation), and
    // the framework then keeps the scalar it replaced.
    QStringList unexplained;
    for (const QString &code : d.outputModifies) {
        const bool namedScalar = code.size() == 2 && code.at(1) == QLatin1Char('Q')
            && std::any_of(d.scalarOutputs.keyBegin(), d.scalarOutputs.keyEnd(),
                           [&](const QString &key) { return !key.isEmpty() && key.at(0).toUpper() == code.at(0); });
        if (!namedScalar)
            unexplained << code;
    }
    if (!unexplained.isEmpty()
        && d.outputDomain != MeshFilterOutputDomain::ModifyCurrentMesh) {
        problems << QStringLiteral("declares outputModifies (%1) but does not modify the "
                                   "current mesh")
                        .arg(unexplained.join(QStringLiteral(", ")));
    }
    for (const QString &code : d.outputModifies) {
        if (!outputModifyCodes().contains(code))
            problems << QStringLiteral("unknown outputModifies code '%1'").arg(code);
    }
    // outputDrops: what the framework removes after the run (applyDeclaredDrops), so only codes
    // it knows how to remove, only on a filter that edits the current mesh, and never one the
    // filter also says it computes.
    static const QSet<QString> droppable = {
        QStringLiteral("VC"), QStringLiteral("VQ"), QStringLiteral("VT"), QStringLiteral("VA"),
        QStringLiteral("VS"), QStringLiteral("FC"), QStringLiteral("FQ"), QStringLiteral("FA"),
        QStringLiteral("FS"), QStringLiteral("WT")
    };
    if (!d.outputDrops.isEmpty() && d.outputDomain != MeshFilterOutputDomain::ModifyCurrentMesh)
        problems << QStringLiteral("declares outputDrops but does not modify the current mesh");
    for (const QString &code : d.outputDrops) {
        if (!droppable.contains(code))
            problems << QStringLiteral("outputDrops code '%1' is not one the framework removes").arg(code);
        if (d.outputModifies.contains(code))
            problems << QStringLiteral("'%1' is in both outputModifies and outputDrops").arg(code);
    }
    for (const QString &code : d.inputPrepare) {
        if (!inputPrepareCodes().contains(code))
            problems << QStringLiteral("unknown inputPrepare code '%1'").arg(code);
    }
    checkScalarOutputs(d, problems);
}

// scalarOutputs names what a filter's VQ, FQ and EQ write (MeshScalars, the run step in
// MeshFilterPluginManager). The loader keeps it as written, so everything that would make the
// framework name a scalar wrongly, or not at all, is decided here.
void FilterDescriptorTests::checkScalarOutputs(const MeshFilterDescriptor &d,
                                               QStringList &problems) const
{
    // A declared name is lowercase snake_case; a user's rename only has to be an identifier.
    static const QRegularExpression nameRe(QStringLiteral("^[a-z][a-z0-9_]*$"));
    const auto checkName = [&](const QString &where, const QString &name) {
        if (!nameRe.match(name).hasMatch() || !MeshScalars::isValidName(name))
            problems << QStringLiteral("scalarOutputs %1: '%2' is not a lowercase snake_case name").arg(where, name);
    };
    for (auto it = d.scalarOutputs.constBegin(); it != d.scalarOutputs.constEnd(); ++it) {
        const QString &key = it.key();
        const MeshFilterScalarOutput &out = it.value();
        const auto element = MeshScalars::parseElement(key);
        if (!element) {
            problems << QStringLiteral("scalarOutputs key '%1' is not vertex, face or edge").arg(key);
            continue;
        }
        const QString code = QStringLiteral("%1Q").arg(key.at(0).toUpper());
        const bool scratch = out.name == QLatin1String("@scratch");
        // A scratch run leaves the scalar as it found it, so it writes nothing to declare.
        if (scratch == d.outputModifies.contains(code)) {
            problems << (scratch ? QStringLiteral("scalarOutputs %1 is @scratch but outputModifies declares %2")
                                 : QStringLiteral("scalarOutputs %1 has no %2 in outputModifies")).arg(key, code);
        }
        if (!out.parameter.isEmpty()) {
            const auto p = std::find_if(d.parameters.begin(), d.parameters.end(),
                                        [&](const MeshFilterParameterDescriptor &q) { return q.id == out.parameter; });
            const bool isBool = p != d.parameters.end() && p->type == MeshFilterParameterType::Bool;
            if (p == d.parameters.end() || (p->type != MeshFilterParameterType::Enum && !isBool)) {
                problems << QStringLiteral("scalarOutputs %1 follows '%2', which is no enum or bool parameter").arg(key, out.parameter);
                continue;
            }
            QStringList options;
            if (isBool)
                options << QStringLiteral("false") << QStringLiteral("true");
            for (const MeshFilterEnumOption &o : p->enumOptions)
                options << o.id;
            QStringList named = out.names.keys();
            options.sort();
            named.sort();
            if (options != named) {
                problems << QStringLiteral("scalarOutputs %1 names {%2}, but '%3' has the options {%4}")
                                .arg(key, named.join(QStringLiteral(", ")), out.parameter, options.join(QStringLiteral(", ")));
            }
            // @current: that option writes nothing to this element.
            for (auto n = out.names.constBegin(); n != out.names.constEnd(); ++n) {
                if (n.value() != QLatin1String("@current"))
                    checkName(QStringLiteral("%1/%2").arg(key, n.key()), n.value());
            }
            continue;
        }
        if (out.name.startsWith(QLatin1String("@parameter:"))) {
            const QString id = out.name.mid(int(qstrlen("@parameter:")));
            const auto p = std::find_if(d.parameters.begin(), d.parameters.end(),
                                        [&](const MeshFilterParameterDescriptor &q) { return q.id == id; });
            if (p == d.parameters.end() || p->type != MeshFilterParameterType::String)
                problems << QStringLiteral("scalarOutputs %1 is named by '%2', which is no string parameter").arg(key, id);
            continue;
        }
        if (out.name.startsWith(QLatin1Char('@'))) {
            const bool known = out.name == QLatin1String("@current") || scratch
                || out.name == QLatin1String("@result")
                || (out.name == QLatin1String("@vertex") && *element != MeshScalars::Element::Vertex)
                || (out.name == QLatin1String("@face") && *element != MeshScalars::Element::Face);
            if (!known)
                problems << QStringLiteral("scalarOutputs %1: '%2' is no rule for this element").arg(key, out.name);
            continue;
        }
        if (out.name.isEmpty())
            problems << QStringLiteral("scalarOutputs %1 is neither a name nor a parameter table").arg(key);
        else
            checkName(key, out.name);
    }
}

// The reference machinery (markdownCitation / bibTeX / doiUrl) feeds the in-app help
// and the generated documentation's bibliography, both of which render whatever is
// here without validating it.
void FilterDescriptorTests::checkReferences(const MeshFilterDescriptor &d,
                                            QStringList &problems) const
{
    for (const auto &r : d.references) {
        const QString label = r.id.isEmpty() ? QStringLiteral("<no id>") : r.id;
        if (r.id.isEmpty())
            problems << QStringLiteral("a reference has no citation id");
        if (r.title.trimmed().isEmpty())
            problems << QStringLiteral("reference '%1' has no title").arg(label);
        if (r.year <= 0)
            problems << QStringLiteral("reference '%1' has no year").arg(label);
        if (r.bibTeX().trimmed().isEmpty())
            problems << QStringLiteral("reference '%1' renders an empty BibTeX entry").arg(label);
    }
}

// MeshFilterPluginManager appends the shared "Selection now contains ..." line off the
// back of outputModifies, so a selection filter that declares no selection code reports
// nothing, and one that declares the wrong kind reports the wrong counts. Both happened:
// Select Crease Edges (vcglib) declared FP and said nothing at all, while its TrueForm
// twin declared FS and reported whole-face counts for an operation that marks face edges.
void FilterDescriptorTests::selectionFiltersDeclareWhatTheySelect()
{
    static const QSet<QString> kSelectionCodes = {
        QStringLiteral("VS"), QStringLiteral("FS"),
        QStringLiteral("ES"), QStringLiteral("FES")
    };

    QStringList offenders;
    int checked = 0;
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        if (d.categories.isEmpty()
            || !d.categories.front().startsWith(QStringLiteral("Selection"))) {
            continue;
        }
        ++checked;
        bool declaresOne = false;
        for (const QString &code : d.outputModifies) {
            if (kSelectionCodes.contains(code)) {
                declaresOne = true;
                break;
            }
        }
        if (!declaresOne) {
            offenders << QStringLiteral("%1 (outputModifies: %2)")
                             .arg(d.id, d.outputModifies.join(QLatin1Char(',')));
        }
    }

    QVERIFY2(checked > 25,
             qPrintable(QStringLiteral("only %1 selection filters found").arg(checked)));
    QVERIFY2(offenders.isEmpty(),
             qPrintable(QStringLiteral("selection filters declaring no selection code: %1")
                            .arg(offenders.join(QStringLiteral("; ")))));
}

// A filter that writes a scalar (VQ, FQ, EQ) says what it is called, so that the framework does
// not fall back on the filter's id (docs/design/data_model.md#named-scalars).
void FilterDescriptorTests::scalarWritersNameWhatTheyWrite()
{
    static const std::array<std::pair<const char *, const char *>, 3> kCodes { {
        { "VQ", "vertex" }, { "FQ", "face" }, { "EQ", "edge" },
    } };

    QStringList offenders;
    int writers = 0;
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        QStringList unnamed;
        bool writes = false;
        for (const auto &[code, key] : kCodes) {
            if (!d.outputModifies.contains(QLatin1String(code)))
                continue;
            writes = true;
            if (!d.scalarOutputs.contains(QLatin1String(key)))
                unnamed << QLatin1String(code);
        }
        writers += writes ? 1 : 0;
        if (!unnamed.isEmpty())
            offenders << QStringLiteral("%1 (%2 without scalarOutputs)").arg(d.id, unnamed.join(QLatin1Char(',')));
    }

    QVERIFY2(writers > 40, qPrintable(QStringLiteral("only %1 scalar writers found").arg(writers)));
    QVERIFY2(offenders.isEmpty(), qPrintable(offenders.join(QStringLiteral("; "))));
}

// A scalar is bound in expressions under its name, so no scalar may take a name an expression
// already defines (MeshScalars::isValidName). The list behind that is MeshScalars'; the
// variables are whatever the plugins' DefineVar calls define. A variable added to an expression
// context and not to the list would let a scalar of that name shadow it, or be shadowed.
void FilterDescriptorTests::expressionVariablesCannotNameAScalar()
{
    static const QRegularExpression defineVar(QStringLiteral(R"re(DefineVar\(\s*"(\w+)")re"));
    QSet<QString> variables;
    for (auto it = defineVar.globalMatch(m_pluginSources); it.hasNext();)
        variables.insert(it.next().captured(1));
    QVERIFY2(variables.size() > 50, qPrintable(QStringLiteral("only %1 variables found").arg(variables.size())));
    QStringList unlisted;
    for (const QString &variable : std::as_const(variables))
        if (!MeshScalars::isExpressionVariable(variable) || MeshScalars::isValidName(variable))
            unlisted << variable;
    unlisted.sort();
    QVERIFY2(unlisted.isEmpty(), qPrintable(QStringLiteral("not in MeshScalars::isExpressionVariable: ")
                                            + unlisted.join(QStringLiteral(", "))));
}

// "Only selected faces/vertices/edges" is one framework parameter, injected from the
// filter's selectionScope (src/plugins/selectionscope.h), never a toggle of a plugin's own.
// Before that, 49 filters spelled it nine ways under eleven labels and hid eight of them
// among the advanced parameters. The manifests are read directly for the declaration
// itself, since the loader maps a mistyped scope to none.
void FilterDescriptorTests::selectionScopeIsDeclaredNotHandWritten()
{
    // The retired spellings. `Selected` stays legal on Close Holes alone, where it chooses
    // which holes to fill rather than confining the filter to the selection.
    static const QSet<QString> kRetired = {
        QStringLiteral("onselection"), QStringLiteral("onSelected"), QStringLiteral("onselected"),
        QStringLiteral("SelectedOnly"), QStringLiteral("onlySelected"),
        QStringLiteral("SelectionOnly"), QStringLiteral("selection"), QStringLiteral("Selected"),
    };
    static const QSet<QString> kScopes = {
        QStringLiteral("vertices"), QStringLiteral("faces"), QStringLiteral("edges")
    };
    const QString scopeId = QString::fromLatin1(SelectionScopes::kParameterId);

    QStringList offenders;
    int scoped = 0;
    QDirIterator it(QStringLiteral(TEST_SOURCE_DIR "/plugins"), { QStringLiteral("filters.json") },
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonArray filters = QJsonDocument::fromJson(file.readAll()).object()
                                       .value(QStringLiteral("filters")).toArray();
        for (const QJsonValue &fv : filters) {
            const QJsonObject f = fv.toObject();
            const QString id = f.value(QStringLiteral("id")).toString();
            const QJsonArray params = f.value(QStringLiteral("parameters")).toArray();
            for (const QJsonValue &pv : params) {
                const QString pid = pv.toObject().value(QStringLiteral("id")).toString();
                if (pid == scopeId)
                    offenders << QStringLiteral("%1 declares %2 by hand").arg(id, scopeId);
                if (kRetired.contains(pid)
                    && !(pid == QLatin1String("Selected") && id == QLatin1String("close_holes")))
                    offenders << QStringLiteral("%1 has a hand-written toggle '%2'").arg(id, pid);
            }
            if (!f.contains(QStringLiteral("selectionScope")))
                continue;
            ++scoped;
            const QString scope = f.value(QStringLiteral("selectionScope")).toString();
            if (!kScopes.contains(scope))
                offenders << QStringLiteral("%1: unknown selectionScope '%2'").arg(id, scope);
            if (f.contains(QStringLiteral("selectionScopeMesh")))
                offenders << QStringLiteral("%1: selectionScopeMesh is gone; a scoped filter confines "
                                            "the current layer").arg(id);
        }
    }

    // And what the loader makes of it: one injected bool, first, never advanced.
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        if (d.selectionScope == SelectionScope::None)
            continue;
        int count = 0;
        for (const auto &p : d.parameters)
            count += (p.id == scopeId) ? 1 : 0;
        if (count != 1 || d.parameters.empty() || d.parameters.front().id != scopeId
            || d.parameters.front().type != MeshFilterParameterType::Bool
            || d.parameters.front().isAdvancedGroup()) {
            offenders << QStringLiteral("%1: the injected %2 is missing, repeated, not first or advanced")
                             .arg(d.id, scopeId);
        }
    }

    QVERIFY2(scoped >= 49, qPrintable(QStringLiteral("only %1 scoped filters found").arg(scoped)));
    QVERIFY2(offenders.isEmpty(), qPrintable(offenders.join(QStringLiteral("; "))));
}

// Assign matrix / Bake positions is one framework parameter, injected from the filter's
// transformResult, never a toggle of a plugin's own. Before that, nine transform filters each
// declared a `Freeze Matrix` bool and baked by hand, and the five alignment filters offered no
// choice. A declaring filter lists everything a bake can change, since the framework may do it
// after the filter returns. The manifests are read directly for the declaration itself, since
// the loader maps an unknown value to none.
void FilterDescriptorTests::transformResultIsDeclaredNotHandWritten()
{
    const QString resultId = QString::fromLatin1(TransformResults::kParameterId);
    static const QSet<QString> kValues = {
        QString::fromLatin1(TransformResults::kAssignMatrix),
        QString::fromLatin1(TransformResults::kBakePositions),
    };
    static const QStringList kBakeModifies = {
        QStringLiteral("TM"), QStringLiteral("VG"), QStringLiteral("VN"), QStringLiteral("FN")
    };

    QStringList offenders;
    int declaring = 0;
    QDirIterator it(QStringLiteral(TEST_SOURCE_DIR "/plugins"), { QStringLiteral("filters.json") },
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonArray filters = QJsonDocument::fromJson(file.readAll()).object()
                                       .value(QStringLiteral("filters")).toArray();
        for (const QJsonValue &fv : filters) {
            const QJsonObject f = fv.toObject();
            const QString id = f.value(QStringLiteral("id")).toString();
            for (const QJsonValue &pv : f.value(QStringLiteral("parameters")).toArray()) {
                const QString pid = pv.toObject().value(QStringLiteral("id")).toString();
                if (pid == resultId || pid == QLatin1String("Freeze"))
                    offenders << QStringLiteral("%1 declares '%2' by hand").arg(id, pid);
            }
            if (!f.contains(resultId))
                continue;
            ++declaring;
            const QString value = f.value(resultId).toString();
            if (!kValues.contains(value))
                offenders << QStringLiteral("%1: unknown transformResult '%2'").arg(id, value);
            QStringList modifies;
            for (const QJsonValue &m : f.value(QStringLiteral("outputModifies")).toArray())
                modifies << m.toString();
            for (const QString &code : kBakeModifies) {
                if (!modifies.contains(code))
                    offenders << QStringLiteral("%1: a bake changes %2, missing from outputModifies").arg(id, code);
            }
        }
    }

    // And what the loader makes of it: one enum of the two choices, last, never advanced,
    // defaulting to the declared value.
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        if (d.transformResult.isEmpty())
            continue;
        int count = 0;
        for (const auto &p : d.parameters)
            count += (p.id == resultId) ? 1 : 0;
        const MeshFilterParameterDescriptor *last = d.parameters.empty() ? nullptr : &d.parameters.back();
        if (count != 1 || !last || last->id != resultId
            || last->type != MeshFilterParameterType::Enum || last->isAdvancedGroup()
            || last->enumOptions.size() != 2
            || last->defaultValue.toString() != d.transformResult) {
            offenders << QStringLiteral("%1: the injected %2 is missing, repeated, not last, "
                                        "advanced or not defaulting to the declaration")
                             .arg(d.id, resultId);
        }
    }

    QVERIFY2(declaring >= 14, qPrintable(QStringLiteral("only %1 declaring filters found").arg(declaring)));
    QVERIFY2(offenders.isEmpty(), qPrintable(offenders.join(QStringLiteral("; "))));
}

// A filter that changes the current layer names the other layer, if it reads one, with one
// mesh parameter that defaults to another layer (filter_organization.md, "A filter that
// reads two layers changes the current one"). Two mesh parameters, or one defaulting to the
// current layer, are how a filter names the layer it changes as a parameter -- which is how
// five filters came to change the other layer while declaring the current one, until
// 2026-11-01 (docs/design/filter_organization.md#a-filter-that-reads-two-layers-changes-the-current-one). The exception table fails the run
// in both directions, so it cannot rot.
void FilterDescriptorTests::twoLayerFiltersChangeTheCurrentLayer()
{
    // A mesh parameter that may default to the current layer, for good: it does not name the
    // layer that changes.
    static const QHash<QString, QString> exceptions = {
        { QStringLiteral("remesh_isotropically_vcglib"),
          QStringLiteral("the surface to project onto while remeshing; by default the layer's own") },
        { QStringLiteral("remesh_surface_by_mesh_optimization_hoppe"),
          QStringLiteral("the points to fit; by default the layer's own vertices, which simplifies it") },
        { QStringLiteral("align_meshes_globally_vcglib"),
          QStringLiteral("moves every layer; the parameter names the one held fixed") },
        { QStringLiteral("align_meshes_globally_open3d"),
          QStringLiteral("moves every layer; the parameter names the one held fixed") },
        { QStringLiteral("align_meshes_sequentially_open3d"),
          QStringLiteral("moves every layer; the parameter names the one held fixed") },
        { QStringLiteral("project_vertices_onto_mls_surface_apss"),
          QStringLiteral("projecting a cloud onto its own MLS surface is the usual run") },
        { QStringLiteral("project_vertices_onto_mls_surface_rimls"),
          QStringLiteral("projecting a cloud onto its own MLS surface is the usual run") },
    };

    QStringList offenders;
    QStringList stale;
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        if (d.outputDomain != MeshFilterOutputDomain::ModifyCurrentMesh)
            continue;
        int meshParameters = 0;
        bool defaultsToCurrent = false;
        for (const auto &p : d.parameters) {
            if (p.type != MeshFilterParameterType::Mesh)
                continue;
            ++meshParameters;
            // Defaults arrive resolved against the fixture: "@currentMeshIndex" is layer 0.
            bool isIndex = false;
            if (p.defaultValue.toInt(&isIndex) == m_doc.currentMeshIndex() && isIndex)
                defaultsToCurrent = true;
        }
        if (meshParameters > 1 || (defaultsToCurrent && !exceptions.contains(d.id)))
            offenders << d.id;
        if (exceptions.contains(d.id) && !defaultsToCurrent)
            stale << d.id;
    }
    QVERIFY2(offenders.isEmpty(),
             qPrintable(QStringLiteral("filters naming the layer they change as a mesh parameter: %1")
                            .arg(offenders.join(QStringLiteral(", ")))));
    QVERIFY2(stale.isEmpty(),
             qPrintable(QStringLiteral("listed as exceptions but no longer defaulting to the current "
                                       "layer: %1").arg(stale.join(QStringLiteral(", ")))));
}

// A filter that works on one mesh works on the current layer, chosen in the layer panel
// like every other; a mesh parameter names a second input. A lone `sourceMesh` defaulting to
// the current layer is the telltale of the other pattern -- the mesh to work on picked in
// the form instead -- which ten TrueForm filters had, with the current layer's requirements
// checked against a layer the filter then ignored.
void FilterDescriptorTests::singleMeshFiltersUseTheCurrentLayer()
{
    QStringList offenders;
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        // A lone sourceMesh is right when it names the other layer, read from; defaulting to
        // the current layer it is the filter's own mesh taken as a parameter.
        QStringList meshParameters;
        bool sourceIsCurrent = false;
        for (const auto &p : d.parameters) {
            if (p.type != MeshFilterParameterType::Mesh)
                continue;
            meshParameters << p.id;
            bool isIndex = false;
            if (p.id == QStringLiteral("sourceMesh")
                && p.defaultValue.toInt(&isIndex) == m_doc.currentMeshIndex() && isIndex)
                sourceIsCurrent = true;
        }
        if (meshParameters == QStringList{ QStringLiteral("sourceMesh") } && sourceIsCurrent)
            offenders << d.id;
    }
    QVERIFY2(offenders.isEmpty(),
             qPrintable(QStringLiteral("filters taking their only mesh as a parameter instead of "
                                       "working on the current layer: %1")
                            .arg(offenders.join(QStringLiteral(", ")))));
}

// A length in the layer's own units has no fixed default that suits every scan: 2.6 is
// a good voxel for a 260-unit range map and a ruinous one for a 26-unit one. The Open3D
// filters first handled that with a plain number where 0 meant "derive it from the
// diagonal", which hid the value from the user and from any script reading it back.
// They declare these as `absperc` instead, as 61 other parameters do: the default is a
// token such as @bboxDiag01, the editor shows both the absolute value and its percentage
// of the diagonal, and the value is always a real, positive length.
//
// The positive minimum matters: it is what stops a 0 from reaching VoxelDownSample, which
// raises, and what makes "0 means derive" impossible to type by habit.
void FilterDescriptorTests::open3dLengthsAreScaleRelativeNotZeroMeansDerive()
{
    static const QSet<QString> kLengths = {
        QStringLiteral("voxelSize"), QStringLiteral("searchRadius"),
        QStringLiteral("maxCorrespondenceDistance"), QStringLiteral("registrationVoxelSize"),
        QStringLiteral("featureRadius")
    };

    QStringList offenders;
    int checked = 0;
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        if (!d.id.endsWith(QStringLiteral("_open3d")))
            continue;
        for (const MeshFilterParameterDescriptor &p : d.parameters) {
            if (!kLengths.contains(p.id))
                continue;
            ++checked;
            const bool ok = p.type == MeshFilterParameterType::AbsPerc
                && p.minValue.isValid() && p.minValue.toDouble() > 0.0
                && p.defaultValue.toDouble() > 0.0;
            if (!ok)
                offenders << QStringLiteral("%1.%2").arg(d.id, p.id);
        }
    }

    // Fifteen when the rule was made: three downsampling or search lengths, seven pairing
    // distances, three matching voxels, two feature radii.
    QVERIFY2(checked >= 15, qPrintable(QStringLiteral("only %1 Open3D length parameters found").arg(checked)));
    QVERIFY2(offenders.isEmpty(),
             qPrintable(QStringLiteral("Open3D length parameters that are not absperc with a "
                                       "positive minimum and default: %1")
                            .arg(offenders.join(QStringLiteral("; ")))));
}

// What a registration needs to be given is the first thing a user must know and the
// last thing they would think to look for, and the wrong guess is expensive: ICP on
// layers that start far apart returns a confident, wrong pose, and a feature matcher
// asked for nothing more is slower than it needed to be. So every alignment filter
// opens its help by stating how aligned the layers must already be -- "none" included.
//
// Scoped to the Open3D filters, whose expectations were measured when they were
// written. The vcglib and TrueForm aligners predate the rule and have not been
// characterised yet; widening this to all of Geometry/Alignment is the point at which
// they would have to be.
void FilterDescriptorTests::alignmentFiltersStateTheirStartingAlignment()
{
    static const QString kLead = QStringLiteral("**Starting alignment:**");

    QStringList offenders;
    int checked = 0;
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        if (!d.id.endsWith(QStringLiteral("_open3d"))
            || d.categories.isEmpty()
            || d.categories.front() != QStringLiteral("Geometry/Alignment")) {
            continue;
        }
        ++checked;
        if (!d.longDescriptionMarkdown.startsWith(kLead))
            offenders << d.id;
    }

    // Six pairwise and global filters existed when the rule was made, and the
    // sequential aligner made seven.
    QVERIFY2(checked >= 7, qPrintable(QStringLiteral("only %1 Open3D alignment filters found").arg(checked)));
    QVERIFY2(offenders.isEmpty(),
             qPrintable(QStringLiteral("alignment filters whose help does not open with '%1': %2")
                            .arg(kLead, offenders.join(QStringLiteral("; ")))));
}

// A filter that creates layers is named by the framework from its outputTag, so one
// without a tag falls back to whatever placeholder the plugin passed to addMesh -- which
// is how the tree ended up with "CC 0", "voro", "SelectedFacesSubset" and "Reconstruction_0"
// living beside "bunny_sect" and "QSlim - bunny". See docs/design/vocabulary.md section 7.
void FilterDescriptorTests::layerCreatingFiltersDeclareAnOutputTag()
{
    QStringList untagged;
    QStringList malformed;
    int checked = 0;
    for (const auto &info : m_infos) {
        const MeshFilterDescriptor &d = info.descriptor;
        if (d.outputDomain != MeshFilterOutputDomain::NewMeshes)
            continue;
        ++checked;
        if (d.outputTag.isEmpty()) {
            untagged << d.id;
            continue;
        }
        for (const QString &tag : d.outputTag) {
            const QString t = tag.trimmed();
            // A comma would be read back as a tag separator the next time something is
            // applied to the layer, splitting one operation into two.
            if (t.isEmpty() || t.contains(QLatin1Char(',')) || t.contains(QLatin1Char('('))
                || t.contains(QLatin1Char(')'))) {
                malformed << QStringLiteral("%1: '%2'").arg(d.id, tag);
            }
        }
        // A source parameter that does not exist silently falls back to the current layer.
        for (const QString &ref : { d.outputSource, d.outputSecondSource }) {
            if (ref.isEmpty())
                continue;
            const auto it = std::find_if(
                d.parameters.begin(), d.parameters.end(),
                [&ref](const MeshFilterParameterDescriptor &p) {
                    return p.id == ref && p.type == MeshFilterParameterType::Mesh;
                });
            if (it == d.parameters.end()) {
                malformed << QStringLiteral("%1: outputSource '%2' is not a mesh parameter")
                                 .arg(d.id, ref);
            }
        }
    }

    QVERIFY2(checked > 80,
             qPrintable(QStringLiteral("only %1 layer-creating filters found").arg(checked)));
    QVERIFY2(untagged.isEmpty(),
             qPrintable(QStringLiteral("layer-creating filters with no outputTag: %1")
                            .arg(untagged.join(QStringLiteral(", ")))));
    QVERIFY2(malformed.isEmpty(),
             qPrintable(QStringLiteral("malformed outputTag: %1")
                            .arg(malformed.join(QStringLiteral("; ")))));
}

QTEST_MAIN(FilterDescriptorTests)
// The first result of the queries docs/design/history/filter_search.md first pinned, and, where
// the best answers differ only in backend, that the whole group comes first in any order:
// registry order is all that separates them, and a test must not pin that.
void FilterDescriptorTests::searchRanksTheReferenceQueries()
{
    const auto ranked = [&](const QString &query) {
        QStringList names;
        for (size_t i : FilterPresentation::search(m_infos, FilterPresentation::tokenize(query)))
            names << m_infos[i].descriptor.name;
        return names;
    };

    static const std::pair<const char *, const char *> firsts[] = {
        { "set tex", "Set Texture from File" },
        { "rem tex", "Remove Textures" },
        { "del tex", "Remove Textures" },
        { "vert coord expr", "Compute Vertex Coordinates by Expression" },
        { "vert pos expr", "Compute Vertex Coordinates by Expression" },
        { "delete selected faces", "Remove Selected Faces" },
        { "fill holes", "Close Holes" },
        { "close holes", "Close Holes" },
        { "decimate", "Simplify by Decimation (TrueForm)" },
        { "weld vertices", "Merge Close Vertices" },
        { "erase current layer", "Remove Current Mesh Layer" },
        { "invert sel", "Invert Selection" },
        { "sel border", "Select Border" },
        { "merge layers", "Merge Visible Layers" },
        { "load cameras", "Import Cameras to Visible Rasters" },
        { "save cameras", "Export Cameras from Visible Rasters" },
        { "screenshot", "Render from Render-State JSON" },
        { "unwrap xatlas", "Parametrize by Atlas (xatlas)" },
        { "register icp vcg", "Align Layer to Reference by ICP (vcglib)" },
        { "denoise point cloud normals", "Smooth Point Cloud Normals" },
        { "texcoord distortion", "Compute UV Distortion" },
        { "colour vert by quality", "Colorize Vertices by Scalar" },
        { "load photo", "Import Image to Current Raster" },
        { "uv seams polyline", "Create Polyline from UV Seams" },
        { "remove_textures", "Remove Textures" },
        { "triangulate", "Convert to Pure Triangles" },
        { "voxel remesh", "Remesh Uniformly by Volumetric Resampling" },
        { "shape key", "Displace Vertices toward Target Mesh" },
        { "icosphere", "Create Sphere" },
        { "hollow", "Remesh Uniformly by Volumetric Resampling" },
        { "wall thickness", "Compute Shape Diameter Function" },
        { "tsdf", "Reconstruct Surface by Volumetric Merging" },
        { "deviation reference", "Compute Distance from Reference Mesh" },
        { "crop surface plane", "Trim Surface by Plane" },
    };
    QStringList misses;
    for (const auto &[query, first] : firsts) {
        const QStringList names = ranked(QString::fromLatin1(query));
        if (names.isEmpty() || names.front() != QLatin1String(first))
            misses << QStringLiteral("'%1' -> %2 (want %3)")
                          .arg(QLatin1String(query), names.mid(0, 3).join(QStringLiteral(", ")),
                               QLatin1String(first));
    }

    static const std::pair<const char *, const char *> groups[] = {
        { "quadric", "Quadric Edge Collapse" },
        { "icp", "ICP" },
        { "ball pivot", "Ball Pivoting" },
        { "quad retopology", "Remesh to Quads" },
        { "remove doubles", "Remove Duplicate" },
        { "subsurf", "Subdivide by" },
        { "uv islands", "Pack UV Charts" },
        { "estimate point cloud normals", "Compute Point Cloud Normals" },
    };
    for (const auto &[query, group] : groups) {
        int size = 0;
        for (const auto &info : m_infos)
            size += info.descriptor.name.contains(QLatin1String(group)) ? 1 : 0;
        const QStringList top = ranked(QString::fromLatin1(query)).mid(0, size);
        const bool together = size > 0 && std::all_of(top.begin(), top.end(), [&](const QString &n) {
            return n.contains(QLatin1String(group));
        });
        if (!together)
            misses << QStringLiteral("'%1': the %2 \"%3\" filters are not first: %4")
                          .arg(QLatin1String(query)).arg(size)
                          .arg(QLatin1String(group), top.join(QStringLiteral(", ")));
    }
    QVERIFY2(misses.isEmpty(), qPrintable(misses.join(QLatin1Char('\n'))));
}

// Every rejected synonym of the verb lexicon is a search alias that leads to its verb, so
// that someone who types the word the vocabulary turned down still finds the filter. Words
// that are verbs in their own right, or already the start of their verb ("Color" of
// "Colorize"), need no alias; a few are left out because they mean something else too.
void FilterDescriptorTests::searchAliasesCoverTheRejectedSynonyms()
{
    QFile doc(QStringLiteral(TEST_SOURCE_DIR "/docs/design/vocabulary.md"));
    QVERIFY(doc.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString text = QString::fromUtf8(doc.readAll());
    const int start = text.indexOf(QStringLiteral("## 3. Verb lexicon"));
    QString section = text.mid(start, text.indexOf(QStringLiteral("`Estimate` is permitted"), start) - start);

    static const QSet<QString> leftOut = {
        QStringLiteral("copy"), QStringLiteral("map"), QStringLiteral("push"),
        QStringLiteral("pull"), QStringLiteral("apply"), QStringLiteral("bin"),
    };
    static const QRegularExpression tickRe(QStringLiteral("`([A-Za-z]+)`"));
    const QHash<QString, QStringList> &aliases = FilterPresentation::searchAliases();
    QStringList missing;
    int checked = 0;
    for (const QString &line : section.split(QLatin1Char('\n'))) {
        const QStringList cells = line.split(QLatin1Char('|'));
        if (cells.size() < 5 || !cells.at(1).contains(QLatin1Char('`')))
            continue;
        QStringList verbs;
        for (auto it = tickRe.globalMatch(cells.at(1)); it.hasNext();)
            verbs << it.next().captured(1).toLower();
        for (auto it = tickRe.globalMatch(cells.at(3)); it.hasNext();) {
            const QString word = it.next().captured(1);
            const QString lower = word.toLower();
            if (m_verbs.contains(word) || leftOut.contains(lower))
                continue;
            if (std::any_of(verbs.begin(), verbs.end(), [&](const QString &v) { return v.startsWith(lower); }))
                continue;
            ++checked;
            const QStringList targets = aliases.value(lower);
            if (!std::any_of(verbs.begin(), verbs.end(), [&](const QString &v) { return targets.contains(v); }))
                missing << QStringLiteral("%1 (rejected for %2)").arg(lower, verbs.join(QLatin1Char('/')));
        }
    }
    QVERIFY2(checked > 40, qPrintable(QStringLiteral("only %1 rejected synonyms parsed").arg(checked)));
    QVERIFY2(missing.isEmpty(),
             qPrintable(QStringLiteral("rejected synonyms with no search alias to their verb: ")
                        + missing.join(QStringLiteral(", "))));
}

#include "test_filter_descriptors.moc"
