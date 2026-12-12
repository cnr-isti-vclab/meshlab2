#pragma once

#include "selectionscope.h"

#include <QImage>
#include <QMap>
#include <QMetaType>
#include <QVariant>
#include <QString>
#include <QStringList>
#include <QVector>
#include <vector>
#include <memory>

class Document;

enum class MeshFilterInputDomain
{
    None,
    SingleMesh,
    WholeDocument
};
Q_DECLARE_METATYPE(MeshFilterInputDomain)

enum class MeshFilterOutputDomain
{
    Information,
    ModifyCurrentMesh,
    NewMeshes
};
Q_DECLARE_METATYPE(MeshFilterOutputDomain)

enum class MeshFilterParameterType
{
    Bool,
    Int,
    Double,
    AbsPerc,
    Mesh,
    String,
    FileOpen,
    FileSave,
    TextureRef,
    TextureOutputRef,
    Enum,
    Color,
    Point3f,    // 3D point or direction — editor shows X/Y/Z spinboxes with fill-from-context buttons
    CameraState,
    RenderState,
    // The name of one of the document's visibility sets, as a string: a set is found by name so
    // that a call written down -- a script, a history entry -- means the same set after sets
    // are added or removed. A filter reads it with Document::indexOfVisibilitySet and
    // visibilitySetMeshIndices.
    VisibilitySet
};
Q_DECLARE_METATYPE(MeshFilterParameterType)

struct MeshFilterMeshRequirements
{
    bool requireVertices = false;
    bool requireEdges = false;
    bool requireFaces = false;
    bool requireVertexColor = false;
    bool requireFaceColor = false;
    bool requireTextureCoordinates = false;
    bool requirePerVertexTexCoords = false;
    bool requirePerWedgeTexCoords = false;
    bool requireTextures = false;
    bool requireVertexQuality = false;
    bool requireFaceQuality = false;
    bool requireEdgeQuality = false;

    bool hasAnyRequirement() const
    {
        return requireVertices
            || requireEdges
            || requireFaces
            || requireVertexColor
            || requireFaceColor
            || requireTextureCoordinates
            || requirePerVertexTexCoords
            || requirePerWedgeTexCoords
            || requireTextures
            || requireVertexQuality
            || requireFaceQuality
            || requireEdgeQuality;
    }
};

struct MeshFilterEnumOption
{
    QString id;
    QString label;
    QString helpMarkdown;
};

struct MeshFilterParameterDescriptor
{
    QString id;
    QString label;
    QString helpMarkdown;
    QString group;
    MeshFilterParameterType type = MeshFilterParameterType::String;
    QVariant defaultValue;
    QVariant minValue;
    QVariant maxValue;
    // A bound written as an @token (@qualityFMin, @bboxDiag, @faceCount...) is read off the
    // current mesh: it sizes the editor and the percentage scale, but describes the data, not
    // what the parameter accepts. A threshold past the data's range is a legitimate request
    // (select everything below 0.3), and a script must run on meshes whose ranges differ.
    // Only a literal bound is enforced: read it through hardMin()/hardMax().
    bool minFromMesh = false;
    bool maxFromMesh = false;
    QVariant hardMin() const { return minFromMesh ? QVariant() : minValue; }
    QVariant hardMax() const { return maxFromMesh ? QVariant() : maxValue; }
    int decimals = 3;
    // An enum's options: listed in the descriptor, or, when `enumOptionsSource` names one
    // (`"enumOptions": "@environmentMaps"`), read at the time they are needed, since what is
    // installed can change while MeshLab runs. Read them through resolvedEnumOptions().
    std::vector<MeshFilterEnumOption> enumOptions;
    QString enumOptionsSource;
    // FileOpen/FileSave are raw external paths. Mesh-associated texture slots
    // should use TextureRef/TextureOutputRef instead.
    QString fileDialogTitle;
    QStringList fileNameFilters;
    QString fileDefaultSuffix;
    // TextureRef selects a mesh-associated input texture. TextureOutputRef selects
    // either an existing mesh-associated output texture or a new texture, by name.
    QString textureSourceMeshParameter;
    bool textureAllowAutomatic = true;
    // What the TextureRef choice 0 is called, when it means more than the default
    // "Automatic (per-face assignment)": Remove Textures calls it "All textures".
    QString textureAutomaticLabel;
    // Only used when type == Mesh: requirements and volatile-data preparation
    // applied to the selected mesh parameter before runFilter().
    MeshFilterMeshRequirements meshRequirements;
    QStringList meshPrepare;
    // Only used when type == Mesh: the selection may be left empty, in which case the
    // filter receives -1. For references that genuinely are optional -- a layer to take
    // a size from, say -- without which the filter still has something to do, and which
    // must therefore not stop it running on a document that has no layers at all.
    bool meshAllowsNone = false;
    // Only used when type == Point3f: "point" (position) or "direction" (unit vector).
    QString point3fRole = QStringLiteral("point");
    // Optional named preset the Point3f editor starts on, instead of the literal
    // defaultValue: "cameraEye", "trackballCenter", "bboxCenter", "viewDirection".
    // Ignored outside the UI, where defaultValue remains the fallback.
    QString point3fDefaultPreset;

    // Id of a bool parameter that gates this one: the editor is disabled while that
    // parameter is false. Prefix with '!' to invert. Empty means always enabled.
    // Lets the descriptor express what a lot of help text currently only says in
    // prose ("used only if 'custom axis' is chosen").
    QString enabledWhen;

    bool isAdvancedGroup() const
    {
        return group.startsWith(QStringLiteral("advanced"), Qt::CaseInsensitive);
    }
};

// The options of an enum parameter: its own, or those its source lists now. The sources:
// "@environmentMaps", the installed environment maps (EnvironmentRegistry), the default first.
std::vector<MeshFilterEnumOption> resolvedEnumOptions(const MeshFilterParameterDescriptor &parameter);
bool isKnownEnumOptionsSource(const QString &source);

// Whether two parameter values are the same setting. Numbers compare by value with a
// small tolerance, so an int editor against a default the JSON parsed as a double, or a
// double spin box rounded to its decimals, still counts as unchanged.
bool sameParameterValue(const QVariant &a, const QVariant &b);

enum class MeshFilterCleanupKind
{
    RemoveUnreferencedVertices
};

struct MeshFilterCleanupAction
{
    MeshFilterCleanupKind kind = MeshFilterCleanupKind::RemoveUnreferencedVertices;
    // When non-empty, cleanup is applied only if this bool parameter is true.
    QString whenBoolParameter;
    // Empty means "current mesh". Otherwise names a Mesh parameter whose selected
    // mesh is the cleanup target.
    QString meshParameter;
};

struct MeshFilterProvenance
{
    QString project;
    QString repository;
    QString license;
    QString integration;

    bool isEmpty() const
    {
        return project.isEmpty() && repository.isEmpty() && license.isEmpty()
            && integration.isEmpty();
    }
};

struct MeshFilterReferenceAuthor
{
    QString family;
    QString given;
};

// CSL-JSON-compatible publication metadata shared by filter descriptors, the
// in-app help, and generated documentation.
struct MeshFilterReference
{
    QString id;
    QString type;
    QString title;
    std::vector<MeshFilterReferenceAuthor> authors;
    QString containerTitle;
    QString publisher;
    QString volume;
    QString issue;
    QString page;
    int year = 0;
    QString doi;
    QString url;
    // A book has no DOI; the ISBN is its identifier. Edition matters for books whose
    // content differs between printings.
    QString isbn;
    QString edition;

    QString label() const;
    QString doiUrl() const;
    QString webUrl() const;
    QString markdownCitation() const;
    // Same bibliography as markdownCitation(), rendered as HTML with live links.
    QString htmlCitation() const;
    QString bibTeX() const;
};

// Where a filter that leaves a matrix on a layer delivers it. The filter declares its
// default as `transformResult` in the manifest and only ever assigns the matrix; the loader
// injects one parameter with the two choices, and the framework bakes every layer the run
// moved when Bake positions is chosen. See docs/design/adding_a_filter.md.
namespace TransformResults {
inline constexpr const char *kParameterId = "transformResult";
inline constexpr const char *kAssignMatrix = "assign_matrix";
inline constexpr const char *kBakePositions = "bake_positions";
}

// One entry of a descriptor's scalarOutputs: either a name, or `parameter` and the name for
// each of its enum options, or for "true" and "false" of a bool, in `names`. A name that
// starts with `@` is a rule instead:
//   @current   the framework leaves the names as the run left them: an edit in place keeps
//              its scalar's name, and Set Current, Rename and Remove Scalar set names themselves
//   @vertex    a transfer: the name of the vertex scalar the run started from
//   @face      the same, from the face scalar
//   @scratch   the run uses the scalar as working storage, and the framework puts back
//              the one it found
//   @parameter:<id>  the user names it, in that string parameter; empty means @current
//   @result    the run names it, in MeshFilterRunResult::scalarNames, when the name depends
//              on more than one parameter or on another layer's scalar
// It describes the current layer. A filter names the scalars of the layers it creates itself
// (MeshScalars::nameCurrent, or carryNames for its sources' values), as there is nothing there
// to keep.
struct MeshFilterScalarOutput
{
    QString name;
    QString parameter;
    QMap<QString, QString> names;
};

struct MeshFilterDescriptor
{
    QString id;
    // Ordered set of ontology categories; the first is primary (canonical home),
    // the rest are cross-listings. Validated against FilterCategories.
    // See docs/design/vocabulary.md §1.
    QStringList categories;
    QString name;
    QString pythonName;          // explicit Python method name; auto-computed from name if empty
    QString shortDescription;
    QString longDescriptionMarkdown;
    MeshFilterProvenance provenance;
    std::vector<MeshFilterReference> references;
    QStringList tags;
    MeshFilterInputDomain inputDomain = MeshFilterInputDomain::SingleMesh;
    MeshFilterMeshRequirements inputRequirements;
    MeshFilterOutputDomain outputDomain = MeshFilterOutputDomain::Information;
    // When true the framework automatically appends an "incremental_selection" bool
    // parameter and, when enabled, ORs the pre-run selection back after the filter.
    bool incrementalSelection = false;
    // Which part of a mesh the filter can confine itself to; when set, the framework
    // injects the `selectedOnly` parameter. See selectionscope.h.
    SelectionScope selectionScope = SelectionScope::None;
    // The declared default of the injected transformResult parameter, `assign_matrix` or
    // `bake_positions`; empty for a filter that leaves no matrix on a layer.
    QString transformResult;
    std::vector<MeshFilterParameterDescriptor> parameters;

    // The canonical home of this filter: first category, or empty if unclassified.
    // Use for single-placement contexts (sorting, one-line labels). Contexts that
    // should reflect every category — the Filters menu, search — iterate `categories`.
    QString primaryCategory() const
    {
        return categories.isEmpty() ? QString() : categories.first();
    }
    // Distinct top-level roots this filter belongs to, order preserved.
    QStringList categoryRoots() const
    {
        QStringList out;
        for (const QString &c : categories) {
            const QString root = c.section(QLatin1Char('/'), 0, 0).trimmed();
            if (!root.isEmpty() && !out.contains(root))
                out << root;
        }
        return out;
    }

    // Two-letter codes describing which mesh attributes this filter modifies.
    // Recognised codes: VG VN VC VQ VT VA VS FV FN FC FQ FA FS FP WT TX TM
    // Used only when outputDomain == ModifyCurrentMesh.
    // VG=vertex geometry  VN=vertex normals  VC=vertex color  VQ=vertex quality
    // VT=vertex texcoords VA=vertex attributes VS=vertex selection
    // FV=face-vertex connectivity  FN=face normals  FC=face color  FQ=face quality
    // FA=face attributes  FS=face selection  FP=face polygon (faux-edge) bits
    // WT=wedge texcoords  TX=texture images  TM=per-mesh transform matrix
    QStringList outputModifies;

    // Attributes of the current mesh the filter removes (`outputDrops` in filters.json): the
    // ones it cannot carry through a change of connectivity. Same codes as outputModifies, from
    // VC VQ VT VA VS FC FQ FA FS WT, never one it also declares there. The framework applies
    // them after a successful run -- flag cleared, optional storage disabled, stored scalars
    // removed, selection cleared -- so the declaration and the layer cannot disagree. Every
    // attribute in neither list is kept on surviving elements and carried onto new ones.
    // See docs/design/adding_a_filter.md, "Declare outputModifies accurately".
    QStringList outputDrops;

    // What the scalars this filter writes are called (`scalarOutputs` in filters.json), keyed
    // "vertex", "face", "edge" to match VQ, FQ and EQ above. The framework stores the scalar
    // the run replaced under its own name and gives the new one this. A kind the filter writes
    // without an entry is named after the filter. See docs/design/adding_a_filter.md.
    QMap<QString, MeshFilterScalarOutput> scalarOutputs;

    // Codes declaring volatile mesh data the framework must prepare before
    // calling runFilter().  The framework executes the corresponding VCG
    // algorithms automatically, so filter code need not repeat them.
    //
    // Recognised codes (applied in dependency order):
    //   FF        — Enable face-face adjacency + UpdateTopology::FaceFace
    //   VF        — Enable vertex-face adjacency + UpdateTopology::VertexFace
    //   BorderFF  — FF + FaceBorderFromFF + VertexBorderFromFaceBorder
    //   BorderVF  — VF + FaceBorderFromVF + VertexBorderFromFaceBorder
    //   FNorm     — UpdateNormal::PerFaceNormalized
    //   VNorm     — UpdateNormal::PerVertexNormalizedPerFaceNormalized
    //   BBox      — UpdateBounding::Box
    //   FMark     — Enable per-face OCF mark
    //   VMark     — Enable per-vertex OCF mark
    //   Mark      — Backward-compatible alias for FMark
    //   VTex/VT   — Enable per-vertex OCF texture coordinates
    //   WTex/WT   — Enable per-wedge OCF texture coordinates
    //   CurvDir   — Enable per-vertex OCF curvature directions
    QStringList inputPrepare;

    // Declarative semantic cleanup hooks executed by the framework.
    //
    // Recognised kinds:
    //   RemoveUnreferencedVertices
    //
    // preRunCleanup runs after parameter normalization/validation and before
    // inputPrepare, so filters can rely on a cleaned mesh when building
    // adjacency or other volatile structures.
    //
    // postRunCleanup runs after the filter returns successfully and before the
    // framework compaction pass, so filters can delegate common cleanup without
    // duplicating bookkeeping code.
    QVector<MeshFilterCleanupAction> preRunCleanup;
    QVector<MeshFilterCleanupAction> postRunCleanup;

    // How the framework names the layers this filter creates. See
    // docs/design/vocabulary.md section 7: a derived layer is "source (tag)", and the
    // tag is a short untranslated phrase naming the result, not the algorithm --
    // "hull", "simplified", "part %1". Only used when outputDomain == NewMeshes.
    //
    // One entry per output layer, in the order the filter adds them; when a filter
    // creates more layers than there are entries, the last entry is reused and may
    // carry "%1" for the 1-based output number. A filter with no source -- a primitive
    // -- gets the tag alone as its layer name, capitalised as written.
    QStringList outputTag;
    // Id of the mesh parameter naming the layer this filter derives from, when it is
    // not the current one. A second id, where a filter combines two named layers,
    // makes the name "first (tag second)": for a boolean the other operand is half
    // the identity of the result, so it is named rather than counted.
    QString outputSource;
    QString outputSecondSource;

    // Returns pythonName if explicitly set, otherwise auto-computes a
    // snake_case identifier from the display name.
    QString effectivePythonName() const
    {
        if (!pythonName.isEmpty())
            return pythonName;
        QString result;
        result.reserve(name.size());
        for (const QChar &c : name) {
            if (c.isLetterOrNumber()) {
                result += c.toLower();
            } else if (c == u' ' || c == u'/' || c == u'-') {
                if (!result.isEmpty() && result.back() != u'_')
                    result += u'_';
            }
        }
        while (!result.isEmpty() && result.back() == u'_')
            result.chop(1);
        return result;
    }
};

using MeshFilterParameterValues = QVariantMap;

// FilterParams is a typed wrapper around MeshFilterParameterValues.
// Declared in filterparam.h; forward-declared here to avoid circular inclusion.
class FilterParams;

enum class MeshFilterVisualizationAttribute
{
    VertexQuality,
    FaceQuality,
    Texture,
    // Per-edge colour on a polyline layer. Needed because the automatic choice in
    // defaultRenderModeForMesh only runs for newly created layers -- a filter that
    // colours the edges of an existing one would otherwise change nothing on screen.
    EdgeColor,
    // The single colour stored on the mesh itself. Same reason as EdgeColor: a filter that
    // writes it is asking for the layer to be *shown* in it, and nothing else would switch
    // a layer already being drawn from its per-vertex or constant colour.
    PerMeshColor,
    // Per-vertex colour written on an existing layer, for the same reason as EdgeColor.
    VertexColor,
    // A per-edge scalar, shown through the color map on the edges.
    EdgeQuality
};

struct MeshFilterVisualizationHint
{
    int meshIndex = -1;
    MeshFilterVisualizationAttribute attribute = MeshFilterVisualizationAttribute::VertexQuality;
};

// A group of layers a run puts together, for the layer panel's visibility sets: a name and the
// layers by index, as they stand when the filter returns.
struct MeshFilterVisibilitySet
{
    QString name;
    QVector<int> meshIndices;
};

// An ephemeral, image-space scalar result for visual inspection. It travels with the
// filter result, not the document or Python output, and keeps full float precision.
// The two images and 8-bit validity mask have the same size; values are row-major.
struct MeshFilterScalarImagePreview
{
    QImage reference;
    QImage test;
    QImage validMask;
    std::vector<float> values;
    QString referenceName;
    QString testName;
    QString valueName;
    QVariantMap summary;
};

struct MeshFilterRunResult
{
    bool success = false;
    bool documentModified = false;
    QString errorMessage;
    QStringList infoMessages;
    QVector<int> newMeshIndices;
    // Layers this run actually consumed, for naming the ones it produced. Leave it empty
    // -- almost every filter does -- and the framework takes the source from the
    // descriptor: the current layer, or whatever mesh parameter `outputSource` names.
    // Fill it only when neither is true, which in practice means the filters that eat
    // every visible layer and so have no single source to point at.
    QVector<int> sourceMeshIndices;
    // Overrides the descriptor's outputTag for this run, for the handful of filters whose
    // result is named by a parameter -- an alpha shape or an alpha complex, a section or
    // a filled section. One entry per new layer, in the order they were added; a short
    // list names the first few and leaves the rest to the declared tag.
    QStringList outputTags;
    // For a manifest that declares a scalar "@result": what the run wrote, keyed "vertex",
    // "face" or "edge" -- a name, or "@current" when it wrote nothing there.
    QMap<QString, QString> scalarNames;
    QVector<MeshFilterVisualizationHint> visualizationHints;
    // Visibility sets for the run to leave behind -- the layers an alignment placed, say, so that
    // one click shows them. The framework stores each in the filter's undo step, from the indices
    // as they stand when the filter returns. Each run adds one: if the name is taken it gets
    // " 2", " 3" ..., like a layer's, so the sets of earlier runs stay as they were. It only
    // records the set: what is visible is left as it is. Names are shown and saved as they are,
    // untranslated, like layer names.
    QVector<MeshFilterVisibilitySet> visibilitySets;
    QVariantMap outputValues;
    std::shared_ptr<const MeshFilterScalarImagePreview> scalarImagePreview;
    // A camera for the 3D view (a MeshLab.CameraState document, ViewTrackball::cameraStateJson):
    // the application moves the current view there, animated. Nothing else reads it, so a
    // filter that wants a script to have the camera puts it in outputValues as well.
    QString cameraState;
};

class MeshFilterPlugin
{
public:
    virtual ~MeshFilterPlugin() = default;

    virtual QString pluginId() const = 0;
    virtual QString name() const = 0;

    // Returns all filter descriptors exposed by this plugin.
    // The default implementation loads from the Qt resource path
    //   :/filters/<pluginId>/filters.json
    // and resolves symbolic bound tokens against doc.
    // Override for plugins that need completely custom descriptor logic.
    virtual std::vector<MeshFilterDescriptor> filters(const Document &doc) const;

    // Runs one filter declared by filters().
    // filterId is the plugin-local id (MeshFilterDescriptor::id).
    // params contains pre-normalized, validated values for all declared parameters.
    //
    // Framework invariant:
    // - imported meshes and meshes added through Document::addMesh() are compact
    // - after any successful non-information filter, the framework compacts the
    //   original current mesh (for SingleMesh filters), every mesh reported in
    //   MeshFilterRunResult::newMeshIndices, and all document meshes for
    //   WholeDocument filters
    // Therefore filter code should not leave deleted elements behind or rely on
    // them surviving past runFilter() return.
    virtual MeshFilterRunResult runFilter(
        const QString &filterId,
        const FilterParams &params,
        Document &doc) const = 0;
};
