# Adding a Filter Plugin

A short, practical guide. For naming/menu taxonomy conventions see
[Filter Organization](filter_organization.md); the same parameter schema also
declares application settings, see [Preferences](preferences.md); for the data model see
[Data Model](data_model.md).

## What a filter is

A **filter** is a one-shot operation on the document (the whole document or the
current mesh). Filters are grouped into statically-linked **plugins**. A plugin
is a small class plus a JSON file that *declares* its filters; the C++ code only
implements the algorithm. The framework handles menus, the parameter UI, Python
bindings, undo, and mesh bookkeeping for you.

Interactive, mouse-driven operations are **not** filters — see the interactive
tools system. But an interactive tool typically *commits* its result by calling
one filter, so the two compose.

## Anatomy of a plugin

```
plugins/filter_foo/
  filters.json          # declares the filters (ids, categories, params, I/O domains)
  foofilterplugin.h     # class FooFilterPlugin : public MeshFilterPlugin
  foofilterplugin.cpp   # runFilter() — the actual algorithms
  CMakeLists.txt        # build target + embeds filters.json as a resource
```

### 1. `filters.json` (the declaration)

```json
{
  "pluginId": "meshlab2.filter.foo",
  "provenance": {
    "project": "Upstream Project",
    "repository": "https://github.com/example/upstream",
    "license": "SPDX-license-identifier",
    "integration": "external/upstream"
  },
  "filters": [
    {
      "id": "do_something",
      "categories": ["Repair/Topology"],
      "name": "Do Something",
      "pythonName": "do_something",
      "shortDescription": "One line shown in the browser.",
      "longDescriptionMarkdown": "What it does, for the in-app help and the Python docs.",
      "tags": ["topology"],
      "inputDomain": "SingleMesh",          // None | SingleMesh | WholeDocument
      "outputDomain": "ModifyCurrentMesh",  // Information | ModifyCurrentMesh | NewMeshes
      "inputRequirements": { "requireVertices": true, "requireFaces": true },
      "inputPrepare": ["FF", "FNorm"],      // topology/normals the framework builds for you
      "outputModifies": ["VG", "FN"],       // which mesh attributes you compute (see below)
      "outputDrops": [],                    // which ones a change of connectivity removes
      "parameters": [
        {
          "id": "amount", "label": "Amount", "type": "double", "group": "main",
          "default": 1.0, "min": 0.0, "max": 10.0, "decimals": 3,
          "help": "A sentence or two. Shown in the tooltip, under the row when the filter's details are open, and in the generated docs."
        }
      ]
    }
  ]
}
```

The default `MeshFilterPlugin::filters()` loads this from the Qt resource
`:/filters/<pluginId>/filters.json`, where `<pluginId>` is what the C++ `pluginId()`
returns, so the `CMakeLists.txt` PREFIX must match it. The manifest's own `"pluginId"`
key is not read by the loader: it records the same id for a reader of the file, and
should agree with the C++ one.

Parameter types are matched **exactly, in lower case**. An unrecognised string
falls through to `string` silently, so `absPerc` is a bug rather than a synonym:

```
bool  int  double  absperc  enum  color  point3f  string  mesh
fileopen  filesave  textureref  textureoutputref  camerastate  renderstate
visibilityset
```

(`file_open` and `file_save` are accepted as alternates.)

A relative `filesave` value reaches the filter already anchored in the document's folder
(`Document::directory()`: the project's folder, or that of the first mesh loaded or saved).
Only a document with no folder yet keeps the bare name, which then resolves against the
working directory. So a default such as `"report.csv"` is fine,
and a filter must not anchor it again. History and scripts keep the name as given.

**A filter that makes a texture writes no file.** It returns an image with a name and no
path -- `TextureAssociationUtils::outputTextureNames` for the name (the one asked for, or
`<layer>_<role>.png`), `makeTextureAssetsFromImages` for the assets -- and saving the mesh
writes it. Take the name as a `string` parameter `textureName`, empty by default, or as the
"new" choice of a `textureoutputref`, which is a name too. To overwrite an existing
texture, replace its image and keep its name and `sourcePath`: the file is left alone, the
texture shows changed, and the next save writes the new image beside the mesh. See
[project_persistence.md](history/project_persistence.md).

A filter that makes **one new texture for each texture the faces use** and moves the faces onto
them, as *Transfer Color from Vertex to Texture* and *Colorize Texture by Principal Directions
(Line Integral Convolution)* do, numbers them with `compactTextureSlotIndices` (the indices the
faces use, renumbered 0, 1, ...), appends them with `appendTextureAssociations`, and moves the
faces past the old ones with `offsetTextureSlotIndices`. Numbering by the old indices would also
make a texture for every index no face uses -- after one such run, the old textures' indices.
It then asks the view to show the texture, with a `Texture` visualization hint.

An `absperc` is a **length**, as an absolute value or as a percentage of its range
(`@bboxDiag` and the other [bound tokens](#bound-tokens)). Its absolute half is labelled with the
document's unit (`Document::unit()`, "mm", "m", ...) once the user has set one, and
"abs" while it is unknown, so declare as `absperc` only what really is a length in the
layer's coordinates -- not a count, an angle or a ratio.

#### Bound tokens

A default, `min` or `max` written as a string beginning with `@` is a token that
`FilterDescriptorLoader` resolves against the current layer each time the descriptors are
built (`resolveToken`); a `min` or `max` given by a token is marked as coming from the mesh.
An unknown token is left as it is. The tokens:

| Token | Value |
| --- | --- |
| `@bboxDiag` | the current layer's bounding-box diagonal |
| `@bboxDiag01`, `@bboxDiag001`, `@bboxDiag0001`, `@bboxDiag00001`, `@bboxDiag0005`, `@bboxDiag002`, `@bboxDiag003`, `@bboxDiag005` | 1%, 0.1%, 0.01%, 0.001%, 0.5%, 2%, 3%, 5% of it |
| `@bboxDiagTenth`, `@bboxDiagFifth`, `@bboxDiagHalf`, `@bboxDiag5x` | a tenth, a fifth, half, five times it |
| `@negBboxDiag`, `@negBboxDiag01`, `@negBboxDiag001`, `@negBboxDiagTenth`, `@negBboxDiagHalf` | the same, negated |
| `@pointSpacing`, `@pointSpacing<N>x` | the point spacing, or a whole multiple of it (`@pointSpacing2x`) |
| `@qualityVMin`, `@qualityVMax`, `@qualityVMid`, `@qualityFMin`, `@qualityFMax` | the range of the current vertex or face scalar, and the vertex range's midpoint |
| `@hasSelectedFaces`, `@hasSelectedVerts`, `@hasSelectedEdges` | whether the layer has a selection of that kind; edges are polyline edges or triangle sides |
| `@hasPolylineEdges` | whether the layer has edges of its own, as a polyline does (defaults only) |
| `@faceCount`, `@faceCountHalf`, `@selOrFaceCountHalf` | the face count, half of it, half the selected faces (or of all faces when none is selected); at least 1 |
| `@hardwareThreads` | the machine's thread count |
| `@currentMeshIndex`, `@otherMeshIndex` | the current layer, and the first layer that is not it (the current one when there is no other) |
| `@documentUnit` | the document's length unit, as its script id (defaults only) |

**`@pointSpacing`** is the average distance from a vertex to its six nearest neighbors (CGAL's
`compute_average_spacing` "one ring"), estimated from 10,000 vertices taken at a fixed stride
and queried against a vcglib `KdTree` of all of them: within 0.8% of querying every vertex on
1M and 10M points. Building the tree is the whole cost, about 0.14 s per million points, so
the value is computed only when a descriptor uses the token and is cached on the layer
(`MeshEntry::pointSpacing`, valid for the `geometryRevision` it was computed at), because the
descriptors are rebuilt whenever a menu or the search is. A layer of fewer than seven vertices
gets a hundredth of its diagonal. A point-cloud length -- a neighbor radius, a cell size --
defaults to a multiple of it rather than to a fraction of the diagonal, which fits only clouds
of average density. The token is not a percentage, so an `absperc` parameter shows it as an
absolute value, and the help says "default: 2 x the point spacing".

Every parameter also carries `label`, `help` and `group`; a parameter without a
`group` falls into `main`. Each distinct `group` becomes one section of the form, in order
of first appearance, and headings only appear once there is more than one group.
The name is cosmetic except for one rule: **a group whose name begins with
`advanced` is hidden behind the advanced toggle**, which is why `advanced.tree`
and `advanced.solver` work. Underscores and dots become spaces in the heading
(`advanced.solver` reads "Advanced solver" — sections are flat, not nested), and
an empty group is "Main".

`enum` parameters must carry `enumOptions`, an array of `{"id", "label"}` — each
option may also carry its own `help`. Numeric parameters take `min`, `max` and
`decimals` (default 3).

`visibilityset` parameters name one of the document's visibility sets. The value is the
set's **name**, a string, so that a call written down -- a script, a history entry -- means
the same set after others are added or deleted. The editor is a combo of the sets; with no
`default`, the first such parameter of a filter starts on the first set, the second on the
second, which is what a filter taking two wants. The framework refuses the call before the
filter runs if the name is not a set, or the set has no layer left (and says, when there are
no sets at all, how to make one). In the filter, `doc.indexOfVisibilitySet(name)` finds it
and `doc.visibilitySetMeshIndices(index)` gives its layers in document order.
*Align Sets by RANSAC Feature Matching (Open3D)* and *Align Sets by Fast Global Registration (Open3D)* take two.

An alignment filter does not decide on its own which layers move and which are the
reference: `AlignmentLayers` (`src/plugins/alignmentlayers.h`) is the policy the Open3D and
OpenGR aligners share, so their dialogs mean the same thing. A filter that aligns layers onto
a reference reads it with `AlignmentLayers::reference`: the layer the `referenceMesh`
parameter names or, where the filter offers it and `useAllVisibleAsReference` is on, every
other visible layer with vertices. A filter that aligns one set onto another reads both with
`AlignmentLayers::sets` (parameters `movingSet` and `referenceSet`). Both refuse, with the
message, a reference that is missing or is one of the moving layers, and leave out layers
without vertices, which have nothing to align.

`point3f` parameters take an optional `point3fRole`, which decides what the
editor's preset combo offers beside the three spin boxes:

| role | presets |
|---|---|
| `point` (default) | Origin, Mesh BBox Center, Camera Eye Position, Trackball Center |
| `direction` | ±X, ±Y, ±Z, View Direction |
| `axis` | X, Y, Z, View Direction — for an axis, where the sign means nothing |
| `rotation` | None, View's Environment — a rotation vector: the axis, its length the angle in degrees |

`point3fDefaultPreset` opens the combo already on a context-derived preset. It
takes one of the tokens `cameraEye`, `trackballCenter`, `bboxCenter`,
`viewDirection`, `viewEnvironment` or `origin`, and only those — the fixed-axis entries have none.
A token the role does not offer, or one whose context is unavailable, silently
leaves the descriptor's literal `default` in place. An unknown role falls back
to `point`.

`inputRequirements` declares preconditions the framework checks *before* your
code runs, so the filter is greyed out with a reason instead of failing inside
`runFilter`. All are optional booleans: `requireVertices`, `requireFaces`,
`requireEdges`, `requireVertexQuality`, `requireFaceQuality`, `requireEdgeQuality`, `requireVertexColor`,
`requireFaceColor`, `requireTextureCoordinates`, `requirePerVertexTexCoords`,
`requirePerWedgeTexCoords`, `requireTextures`. Declare them instead of
re-checking by hand, as most filters do.

A filter that can confine itself to the selection declares **`selectionScope`** —
`"vertices"`, `"faces"` or `"edges"`, the kind of element its algorithm restricts to —
and **no toggle of its own**. The loader injects one `selectedOnly` bool, first and never
advanced, labelled *Only selected vertices / faces / edges*; read it with
`params.getBool("selectedOnly")`. The scope is always the current layer's selection: a
two-layer filter changes the current layer ([filter_organization.md](filter_organization.md)),
so that is the one it confines itself on. Everything else is the framework's (`src/plugins/selectionscope.h`):

- **Default**: omitted, `selectedOnly` is on exactly when there is something to confine
  the filter to, in the panel, in Python and in a replayed compact call alike.
- **Presentation**: the filter panel shows it as a scope control on its own line under
  the header, with the live count — *Only the 1234 selected faces* — disabled when there
  is nothing to confine to, and never restored from the parameter cache.
- **Empty selection**: with `selectedOnly` on and nothing to confine to, the call is
  refused before your code runs, with one message for every scoped filter. Don't check.
- **The other kind**: when only the other kind is selected, the filter still sees a
  selection of its own kind, derived strictly — the vertices whose faces are all selected,
  the faces or edges whose vertices all are. Don't convert between kinds yourself.
- **Afterwards** the user's selection is put back, vertex, face and edge bits alike, so
  converting internally (to make the interior vertices writable, say) costs nothing — unless
  you report a selection change of your own with `markMeshSelectionChanged`, which then
  stands as your result.

What *you* owe is the contract: **with `selectedOnly` on, nothing outside the selection
changes.** For a face scope that means every unselected face keeps its vertices where they
were — a filter that moves vertices moves only the interior ones of the selected region
(`VertexFromFaceStrict`), and one that refines splits only edges whose faces are all
selected. Options such as normalizing a scalar or mapping it to color work on the selected
elements alone. With `selectedOnly` off, the selection makes no difference.
`FilterTests::scopedFiltersConfineThemselvesToTheSelection` holds every scoped filter to
that, on its own kind of selection and on the other kind; a filter it cannot drive goes in
`scopeTestUnrunnable()` with a reason.

A filter that leaves a matrix on one or more layers — a transform, an alignment — declares
**`transformResult`**, `"assign_matrix"` or `"bake_positions"`, the default it wants, and
**no Freeze toggle of its own**. The loader appends one enum, `transformResult`, labelled
*Result*, with the options *Assign matrix* and *Bake positions*, last in `main`. Your code
only ever assigns: compose your matrix onto the layer's with `setMeshTransform` (or set it
in place of it) and return. When the call asks for *Bake positions*, the framework then
writes the matrix of **every layer that existed before the run and whose matrix the run
changed** into its vertex positions and normals and resets it to the identity
(`Document::freezeMeshTransform`), inside the same undo step. That rule finds the layers an
alignment moves without you naming them; a run that leaves a matrix unchanged bakes nothing
on that layer. A declaring filter lists `TM`, `VG`, `VN` and `FN` in `outputModifies`, since
the bake changes all four. `FilterDescriptorTests::transformResultIsDeclaredNotHandWritten`
enforces both.

`tags` are free-form search keywords; see [Vocabulary](vocabulary.md) for the
standing question of whether they should be generated rather than written.

`categories` is required for in-tree descriptors and is validated against the
closed ontology in [Vocabulary](vocabulary.md). The first category is the
canonical home; later entries are cross-listings. The loader still accepts a
single legacy `menuPath` string when `categories` is absent, but new descriptors
should not use it.

A parameter that only matters when another is set should say so structurally rather
than only in its help text:

```json
{ "id": "viewpoint", "type": "point3f", "enabledWhen": "!usecamera" }
```

`enabledWhen` names a **bool** parameter in the same filter; the editor greys out while
that bool is false, and a leading `!` inverts it. It can also name an **enum** and the
options it is enabled for, separated by `|`: `"enabledWhen": "lighting=cone"`. An unknown
id, or one of the wrong type, leaves the row enabled, so a typo cannot strand a control;
`test_filter_descriptors.cpp` catches both. Conditions on numeric values are not
expressible — keep describing those in `help`.

An enum whose options are not known when the descriptor is written lists them at run time:
`"enumOptions": "@environmentMaps"` offers the installed environment maps, the default first
(`resolvedEnumOptions`, `meshfilterplugin.h`). When the source has nothing to list, the
parameter takes the empty value, and the filter refuses only if it needs it.

`provenance` is optional and declared once for every filter supplied by a
third-party project. It is shown in the in-app help and generated documentation.
When `integration` names a Git submodule, its gitlink is the authoritative exact
upstream revision; do not duplicate a commit hash in the descriptor.

Publication references are declared once in the top-level `references` array
using CSL-JSON field names, then attached to filters with `referenceIds`:

```json
{
  "references": [{
    "id": "author2026method",
    "type": "article-journal",
    "title": "Method Title",
    "author": [{"family": "Author", "given": "Ada"}],
    "container-title": "Journal",
    "issued": {"date-parts": [[2026]]},
    "DOI": "10.1234/example",
    "URL": "https://example.org/paper"
  }],
  "filters": [{
    "id": "do_something",
    "referenceIds": ["author2026method"]
  }]
}
```

The framework generates the in-app `[bib]`, `[doi]`, and `[web]` actions, help
citations, online references, and the combined `references.bib`; do not repeat
the citation in `longDescriptionMarkdown` (`test_filter_descriptors.cpp` rejects a DOI
link or a "Reference:" line there). Naming the authors in prose -- "the method of Hoppe
et al." -- is fine. A paper another manifest already declares is copied with the same id
and identical fields: `docs/generate_api.py` refuses an id defined two ways.

### Writing the help: it is the filter's documentation for people and for models

**Write the help rich.** The descriptor's texts are not decoration of a dialog: they are
the only documentation a filter has, and three kinds of readers get nothing else.

- **People in the application** read `shortDescription` in the browser and tooltips,
  `longDescriptionMarkdown` in the help box, and each parameter's `help` under its row.
- **Python users** get the same texts in the generated API documentation (`docs/generate_api.py`).
- **Models driving MeshLab through its MCP server** (`python/pymeshlab2/mcp.py`) choose and
  call filters from these texts alone. `list_filters` and `search_filters` show the
  `shortDescription`. `describe_filter` returns `longDescriptionMarkdown` with every
  parameter's `help` and every enum option's `help` (`MeshSetCore::filterDescriptor`). The
  search (`FilterPresentation::search`) ranks the name, the aliases and the tags first, then
  the words of both descriptions. A model cannot open the dialog, try a slider or look at
  the result: what the help leaves out, it guesses. A thin help is a filter that gets called
  with the wrong values, or not found at all.

A long description should answer, in this order and in paragraphs, whichever of these apply:

1. **What it does**, in one opening sentence in the user's terms, specific enough to tell it
   from its siblings.
2. **What it needs and what it refuses**: required attributes (normals, texture, selection,
   manifoldness), input sizes or formats, and the conditions under which it stops with a message.
3. **The method**: the algorithm, its formula where one exists, conventions, units and ranges,
   and the **direction of every number** (is higher better or worse?). Name the authors in prose
   and declare the paper in `references`, not in the text.
4. **How to choose the parameters**: typical values, what raising or lowering each one does,
   and how the cost grows (time and memory with the mesh or image size).
5. **What changes in the document**: layers created or modified, attributes written and under
   which name, selections, visibility sets. Or say that nothing changes.
6. **Output values**: every key the filter puts in `outputValues`, with its meaning and unit.
   Python scripts and MCP clients read these keys and nothing else of the result, so a key
   that is not documented is a key nobody can use. Keep the list in step with the code.
7. **When to use it, and how it differs** from the other filters that do a similar job. Several
   backends of one algorithm are deliberate (AGENTS.md), so the help is where a reader learns
   which one to try first and what each does differently.
8. **Limitations**: what it does not do, and where its results are only estimates.

Parameter `help` says what the value controls, its unit or convention, what its extremes mean,
what raising or lowering it does, the meaning of the empty or zero value when there is one, and
any interaction with other parameters. An enum gives each option its own `help`. The
`shortDescription` is one specific sentence: "Compare two images" does not tell a searcher, or a
model reading a list of 400 summaries, which of the image filters it is looking at.

Write what the code does, not what it was meant to do, and change the help in the same commit
as the behaviour. `plugins/filter_image_comparison/filters.json` is a worked example: inputs and
validity, both metrics with their formulas and directions, every output value, the files
written, and what is not touched.

### Descriptions and formulas

`longDescriptionMarkdown` is the single source for both the in-app help and the
generated Python documentation. Use Markdown, with LaTeX enclosed in `$...$`
for inline formulas or `$$...$$` for a centered formula:

```json
"longDescriptionMarkdown": "For a triangle of area $A$, the normalized quality is $$q = 2A/L_{\\max}^2.$$"
```

Because this is JSON, every LaTeX backslash must be escaped as `\\`. Keep
formulas to standard LaTeX math commands supported by both JKQTMathText and
MathJax; links and ordinary formatting should remain Markdown rather than HTML.
`test_filter_descriptors.cpp` parses every formula of the long description with the help's
own parser (`MathMarkdownRenderer::unrenderableFormulas`), because one it rejects is shown
as raw LaTeX and nothing else notices. Standard is not enough: JKQTMathText has no
`\lVert`/`\rVert`, so write a norm as `\|x\|`. Parameter help is plain text, not drawn as math.

**`\n` is not one of those backslashes.** It is JSON's own escape for a newline, and
doubling it writes the two characters `\n` into the text, which the help box then shows
to the reader:

```json
"longDescriptionMarkdown": "First paragraph.\n\nSecond paragraph."     // right
"longDescriptionMarkdown": "First paragraph.\\n\\nSecond paragraph."   // shows "\n\n"
```

The rendering is `QTextBrowser::setMarkdown`, so ordinary Markdown rules apply: a blank
line (`\n\n`) starts a paragraph, a single `\n` is a soft break that reads as a space,
and lists and tables need the blank line before them that Markdown always needs. Write
paragraphs; the help box is narrow and wraps, so hand-wrapping with single newlines gains
nothing. A line break inside a paragraph is a line ending in a backslash -- `\\\n` in JSON,
an escaped backslash and then the newline -- not `<br>`.

HTML that is never closed is worse than unformatted. After a `<br>`, or a `<li>` left open,
Qt's importer (6.11) drops the plain text and the links of **everything that follows**,
across paragraphs, keeping only the code spans: 42 help texts showed a run of variable
names where their prose had been. Where HTML stays, close every tag and write void ones
self-closed (`<br/>`); text inside a code span is literal and safe.

`shortDescription` is the exception: it is **not** Markdown. It goes to a `QLabel` in the
filter panel and to the tooltips in the Filters menu and the results list, so write it as
one plain sentence. `**bold**` keeps its asterisks there, `$x$` its dollars, and a
`[link](url)` shows both halves.

`test_filter_descriptors.cpp` rejects a literal `\n` or an HTML tag left unclosed in any
description or help text, and rejects a newline, an emphasis marker, a backtick, a `$`, a
Markdown link or an HTML tag in a `shortDescription`.
That check exists because 148 of them reached the help box across three plugins before
anyone noticed -- the `\\` rule above is easy to over-apply.

Angular parameters must state their convention explicitly. Use **Half-Angle**
for the angle from an axis to a cone boundary, and **Angular Diameter** (or
**Full Aperture**) for the angle between opposite boundary directions. Avoid the
ambiguous label **Cone Angle**.

Prefer the half-angle: every cone and cap parameter MeshLab exposes is one, so
a new filter that adopts a full aperture makes two sibling filters disagree
about what the same number means. Name the parameter for the convention as well
as labelling it -- `half_angle`, `cone_half_angle` -- because a label protects
the GUI user while the Python caller sees only the id. When a vcglib entry point
takes the full aperture, as `vcg::tri::SphericalCap` does, convert at the call
site rather than changing the shared signature.

### 2. The plugin class

```cpp
class FooFilterPlugin final : public MeshFilterPlugin {
public:
    QString pluginId() const override { return QStringLiteral("meshlab2.filter.foo"); }
    QString name() const override { return QObject::tr("Foo Filters"); }
    MeshFilterRunResult runFilter(const QString &filterId,
                                  const FilterParams &params,
                                  Document &doc) const override;
};
void registerFooFilterPlugin(MeshFilterPluginManager &pm);
```

`runFilter` reads params (`params.getDouble("amount")`, `getEnum`, `getBool`,
`getPoint3f`, `getCameraState`, …), operates on the mesh, and returns a
`MeshFilterRunResult { success, documentModified, errorMessage, infoMessages, … }`.

An exception escaping `runFilter` does not take the application down: the dispatcher
(`MeshFilterPluginManager::runFilter`) catches it, fails the run with the exception's
message, and rolls back the undo step the run opened, so whatever the filter changed before
it threw is undone. This is what keeps vcglib's `Require*` checks (`MissingComponentException`
and kin) and CGAL's preconditions from aborting MeshLab. It is a safety net, not a way to
report errors: a mesh the filter cannot handle should be refused by its `inputRequirements`
up front, or with a `success = false` result that says why.

### 3–5. Wiring (three edits)

- `plugins/filter_foo/CMakeLists.txt`: `option(MESHLAB2_PLUGIN_FILTER_FOO … ON)`, an
  `add_library(... STATIC)` linking `MeshLab2Core`, and `qt_add_resources(...
  PREFIX "/filters/meshlab2.filter.foo" FILES filters.json)`. Copy `filter_basic`.
- `plugins/CMakeLists.txt`: `add_subdirectory(filter_foo)` + link it into
  `MeshLab2Plugins` guarded by `MESHLAB2_PLUGIN_FILTER_FOO_ENABLED`.
- `plugins/filterpluginregistry.cpp`: `#include` the header and call
  `registerFooFilterPlugin(pm)` under the same `#if …_ENABLED`.

`filter_basic` is the smallest complete example to copy.

## What the framework does for you — don't do it yourself

- **Undo**: `runFilter` for a non-`Information` filter is automatically wrapped in
  one undo step, and the Python call is recorded. **Never touch the undo stack.**
  What the step costs is decided by the change markers the filter calls (below), not by
  its descriptor: a filter that changes only the selection, the per-element colors or the
  scalars and says so with `markMeshSelectionChanged`, `markMeshColorChanged` or
  `markMeshScalarChanged` costs the undo history that layer alone, beside the shared copy
  of the mesh; anything announced with `markMeshGeometryChanged` costs a copy. On a large
  mesh that is the difference between a few MB and seconds of deep copy.
  A filter that leaves a named custom attribute declares `VA` or `FA`, calls
  `markMeshMaterialChanged`, and documents the attribute's name, type and meaning in the
  long description, since expressions and scripts read it by name. Remove scratch attributes before returning,
  including the named ones vcglib leaves behind (see
  [Data Model](data_model.md#undoredo-model)).
- **Input preparation**: declare `inputPrepare` codes instead of computing
  adjacency, normals or flags by hand — the framework enables the OCF
  components, runs the vcglib update in dependency order, and disables them
  afterward. The full set: `FF`, `VF`, `VE`, `BorderFF`, `BorderVF` (each border code
  implies its adjacency), `FNorm`, `VNorm` (implies `FNorm`), `BBox`, `FMark`,
  `VMark`, `VTex`, `WTex`, `CurvDir`. `VE` is vertex-edge adjacency on a polyline
  layer's real edges, for filters that walk the edge graph with `vcg::edge::VEIterator`,
  `VVStarVE` and the like.
  Loading guarantees face normals, but nothing recomputes them after a filter edits a
  mesh, so a filter that reads face normals of the current mesh still declares `FNorm`.
  Preparation reaches only the current mesh: a filter reading normals of another layer
  (a mesh parameter) computes them itself; the load-time guarantee keeps them from
  being garbage, not from being stale.
  `FNorm` and `VNorm` overwrite the layer's normals, which may be the ones a file
  carried, so the framework announces them as a geometry change: a color or scalar
  filter that declares them costs a copy all the same. The same holds for a vcglib
  routine that recomputes normals on the mesh it is given (`GeodesicHeat`, the
  `EmbreeAdaptor` scene load): a filter calling one announces geometry.
- **Cleanup/compaction**: after a successful filter the framework compacts the
  affected meshes; don't leave deleted elements around expecting them to persist.
- **Read-only inputs stay read-only**: a filter that makes a new layer (`NewMeshes`) or only
  measures (`Information`) must not clean, compact, renormalize or otherwise edit the layer it
  reads -- not in code, and not through `preRunCleanup`, which edits the input by design and is for
  filters that modify the layer anyway. What such a filter cannot use -- a vertex in no face, a
  point with a null normal -- it **leaves out of what it reads** (a copy, or a stream that skips it),
  and says in the log how many it left out. *Screened Poisson* is the model: its point stream
  skips the points without a normal, with no option to ask for it, and the layer is left exactly as it was.
- **Notify changes**: after mutating a mesh, call the matching
  `doc.markMeshGeometryChanged` / `markMeshSelectionChanged` / `markMeshColorChanged` /
  `markMeshScalarChanged` / `markMeshMaterialChanged`. Each moves a revision, which is how
  the views refresh and how undo knows what changed: a change no marker announces is
  invisible to undo, and a later undo or refused filter can restore the old values over it.
  Call the narrowest marker that covers everything you changed; when in doubt, geometry.

## Best practices / what's expected

- **Keep source indices with elements that a library can reorder.** Geogram's atlas
  maker can run the same parallel segmentation as *Compute Chart Segmentation (geogram)*,
  which permutes the temporary mesh's facets and vertices. Both writebacks use a Geogram
  facet attribute holding the original MeshLab face index. Geogram preserves each facet's
  corner order, so per-wedge UVs go back to the original corners and the source mesh
  keeps its connectivity.

- **Declare `outputModifies` accurately** — the framework keys compaction, the selection
  report and the polygon count off it, and the UI shows it. The codes, as the UI spells them
  out (`FilterPresentation::modifiedDataLabels`):

  | | vertex | face | edge |
  | --- | --- | --- | --- |
  | geometry / connectivity | `VG` | `FV` | — |
  | normals | `VN` | `FN` | — |
  | color | `VC` | `FC` | `EC` |
  | scalar (quality) | `VQ` | `FQ` | `EQ` |
  | texcoords | `VT` | `WT` (per wedge) | — |
  | named attributes | `VA` | `FA` | `EA` |
  | selection | `VS` | `FS` | `ES` |

  The edge codes refer to the real `VCGEdge` elements of a polyline layer, not to
  the sides of triangles — see [Edge Support](history/edge_support_completion.md). For the
  sides of triangles, which are a fourth element class rather than a column of this
  grid, selection is `FES`: the three face-edge bits each face carries, which is what
  the crease and non-manifold-edge filters mark.

  plus `FP` (face polygon bits), `TX` (texture images) and `TM` (per-mesh
  transform).

  Declaring a selection code is what makes the framework append the
  `Selection now contains …` line to a filter's log output, so a filter that marks
  face edges and declares only `FS` will report the wrong counts.
- **Say what a change of connectivity does to the rest** ([Attribute
  Preservation](proposals/attribute_preservation.md)). `outputModifies` lists what the filter
  *computes*. Every other attribute the layer has must come through a filter that adds,
  removes or rebuilds elements in one of two ways:
  - **kept or carried** — surviving elements hold their values and new ones get values derived
    from the input. This is the default, and nothing is declared. Build new elements so that
    they are carried: vcglib's `VertexInterpolator` (normal, color, scalar, texture coordinate
    and float attributes of a new vertex), `Allocator::CopyPerVertexAttributes` /
    `CopyPerFaceAttributes` next to `ImportData` when an element is duplicated, and
    `replaceCarryingAttributes` (`src/core/attributecarry.h`) when an external algorithm
    returns a new surface with no record of where its elements came from;
  - **dropped** — listed in `outputDrops`, from `VC VQ VT VA VS FC FQ FA FS WT`, never a
    code also in `outputModifies` (tier 1 checks both rules). The framework removes them after
    a successful run, clearing the flag, disabling the storage, deleting the stored scalars and
    clearing the selection. The panel and `describe_filter` show them as *Removes:*.

  The third outcome — the layer still claims an attribute whose values do not come from the
  input (reset, or left as the allocation found them) — is a bug. The smoke tier's
  `keepsOrDropsAttributes` runs every in-place `FV` filter on layers whose every attribute is a
  function of position, and fails on it.
- **Name the scalars you write** in `scalarOutputs`, one entry per `VQ`, `FQ` or `EQ`, keyed
  `vertex`, `face`, `edge` ([Named Scalars](data_model.md#named-scalars)):

  ```json
  "outputModifies": ["VQ"],
  "scalarOutputs": { "vertex": "geodesic_distance" }
  ```

  A value is a lowercase snake_case name, and not an expression variable (`q`, `fi`, `elen`,
  …: `MeshScalars::isValidName`, which tier 1 checks); or `{ "parameter": "CurvatureType", "names":
  { "mean": "mean_curvature", ... } }`, a name for every option of an enum parameter, or for
  `"true"` and `"false"` of a bool one (`SignedDist`: `signed_distance_to_reference`,
  `distance_to_reference`) -- an option that writes nothing to that element is `@current`
  there; or a rule: `@current` for an edit in place, which keeps the scalar's name;
  `@vertex` or `@face` for a transfer, which takes the name of that element's scalar;
  `@scratch` for a filter that only borrows `Q()` as working storage -- it then does **not**
  declare the code, and the framework puts the user's scalar back after the run;
  `@parameter:<id>` for a name the user types in a string parameter (an empty one is
  `@current`), checked by the same rule before the run; `@result` when the name depends on
  more than one parameter or on another layer -- the filter returns it in
  `MeshFilterRunResult::scalarNames`, keyed by element, a name or `@current` (the two
  attribute transfers take the source layer's name, `MeshScalars::currentName`). Do not
  name anything yourself: write `Q()` as before, and the framework keeps the scalar you
  replaced under its own name and gives yours the declared one. A filter that computes a
  second quantity alongside may store it with `MeshScalars::store` under the name other
  filters give it (*Compute Curvature (Discrete)* keeps the curvature not chosen); it wins
  over the copy the framework set aside under that name. One quantity has one name whichever
  backend computes it, so `geodesic_distance` from vcglib replaces `geodesic_distance` from
  libigl. Tier 1 fails a filter that declares `VQ`, `FQ` or `EQ` without naming it.
  `tests/test_filter_descriptors.cpp` checks the keys, the rules, the names and the option
  tables. A `NewMeshes` filter declares no output code but one: a scalar code it names, when
  it also writes the scalar of the layer it reads (*Sample Surface by Voronoi Relaxation*).

  `scalarOutputs` is about the current layer. **A layer you create names its scalars
  itself**, right after `addMesh`: `MeshScalars::nameCurrent(entry, element, name)` for a
  quantity of its own (`hausdorff_distance`, a `circumradius` per face), or
  `MeshScalars::carryNames(entry, { &source })` when its values are the source's, copied or
  interpolated -- samples, a copy, a piece -- which keeps the source's names, and leaves one
  unnamed where several sources disagree. Both do nothing on an element the layer has no
  scalar for; a scalar left unnamed reads as `quality`. Do not set `IOM_*QUALITY` on a layer
  whose `Q()` you did not fill: the scalar would be zeros under a name.
- **Reuse vcglib** — the `vcglib/` submodule at the repo root — for all 3D
  computation.
- **Parallelize heavy per-element loops** with `std::thread` when independent.
- **Do not name the layers you create.** Pass whatever you like to `addMesh`; the
  framework renames every layer a `NewMeshes` filter produces from the descriptor's
  `outputTag`, so that provenance reads the same everywhere — see
  [vocabulary.md](vocabulary.md) section 7 for the rule and the two escape hatches
  (`MeshFilterRunResult::outputTags`, `::sourceMeshIndices`). Do not emit a
  "Created mesh ..." message either: the framework emits one, after the rename, so it
  names the layer as it will actually appear.
- **Report every layer you add in `newMeshIndices`.** Naming, undo accounting and
  compaction all key off it, and a layer missing from the list is invisible to all three.
- **Give a layer you add the matrix of the frame its coordinates are in.** `addMesh`
  leaves it at identity, and the framework does not change that. A layer built from the
  current layer's own vertex positions (a sampling, a reconstruction, a polyline traced on
  it) is in that layer's local frame: set `doc.mesh(newIndex).transform =
  doc.mesh(sourceIndex).transform`, directly rather than through `setMeshTransform`, which
  would log a transform change on a layer that has only just appeared. A layer computed in
  world space (TrueForm's filters, the booleans, Screened Poisson) stays at identity.
  Forgetting this goes unnoticed until a layer with a matrix is used: the result then
  appears away from the object. `FilterTests::derivedLayersKeepTheSourceLayerMatrix` covers
  the filters that once did.
- **Return useful `infoMessages`** — they appear in the log; keep `errorMessage`
  actionable and return `success = false` on bad input rather than asserting.
- **Leave a visibility set** (optional) via `MeshFilterRunResult::visibilitySets`: a name and
  the layers by index as they stand when the filter returns. The framework stores it in the
  filter's undo step, under a name made unique with " 2", " 3" ... as a layer's is, so every run
  leaves a set of its own and those of earlier runs stay; it does
  not change what is visible. For a filter that picks some of the layers and leaves the others
  -- the layers an alignment placed -- so that one click in the layer panel shows them.
  *Align Meshes Sequentially (Open3D)* leaves `aligned`. Names are shown as written, untranslated.
- **Suggest a view change** (optional) via `MeshFilterRunResult::visualizationHints`
  (e.g. switch to textured/quality shading) — see the visualization-hint path in
  `MainWindow::applyFilterResultToViews`.
- **Move the 3D view** (optional) via `MeshFilterRunResult::cameraState`, a MeshLab.CameraState
  document (`ViewTrackball::cameraStateJson`): the application animates the current view there,
  turning about the eye when the camera keeps it. Nothing else reads the field, so a filter whose
  camera a script should have puts it in `outputValues` too, as the `Document/Camera` framing
  filters do (`cameraState`). Moving the view is not a document change: leave `documentModified`
  for what the run did to the document.
- **A Compute filter never bakes color.** Mapping a scalar to a color is the render
  pass's job: it is applied at draw time from the active colormap, so writing a ramp
  into `VC`/`FC` is both redundant and destructive — it overwrites whatever color the
  layer already carried, and the user cannot get it back. Compute the scalar, declare
  `VQ`/`FQ`, and ask for the shading you want with `visualizationHints`. This binds
  filters that compute a scalar and then color it as a courtesy; a filter whose declared
  purpose *is* color (`Attribute/Color`) is not affected. A few older filters still
  expose an opt-in `map` / `colorize` parameter, all defaulting to false — they are
  waiting to be removed (a parameter is script-visible, so it needs its own pass), not
  precedent to copy.
- **Report progress from anything that can run for more than a moment.** Size it on a
  large real input, not on the test fixture: a filter that takes 50 ms on the gargoyle
  can take minutes on a 3 M-face scan with 35 full-size photos, and without progress the
  user cannot tell slow from hung. Take `vcg::CallBackPos *cb = doc.progressCallback()`
  and call it with a percentage and a short message at every step of the outer loop (per
  raster, per layer, per pass) and every few tens of thousands of elements in an inner
  loop; split the range among the stages so the bar never runs backwards. Pass `cb` on to
  the vcglib algorithms that take one. **The callback returns `false` when the user
  cancels**: stop and return a failure, as *Compute Face Scalar from Rasters* does (`fail`
  with "Operation canceled.") — the framework rolls the document back.
- **Randomized filters declare `randomSeed`** — `int`, default `0`, minimum `0`,
  resolved through `FilterParams::getRandomSeed()`, with the drawn value reported
  in the result messages so a run can be pinned afterwards; see [Filter Organization](filter_organization.md#randomseed).
- **Per-layer plugin data** (rare) — `doc.setLayerData(meshIndex, "<pluginId>/<name>", ptr)`
  attaches an immutable, plugin-owned object to a layer: a solver state, a
  parametrization domain, anything too structured for mesh attributes. Undo
  carries it, and it is dropped when the layer's geometry changes unless it
  says it survives. Subclass `LayerData` (`src/core/layerdata.h`); read it back
  with `doc.layerData(meshIndex, key)`.
- **Follow the naming/menu taxonomy** in [Filter Organization](filter_organization.md);
  names should describe the observable result, not the algorithm.

## Logging

Filters normally say nothing at all: return `infoMessages` and let the framework log
them. Use `Document::writeLog` only for what does not fit that — progress narration of a
long multi-stage run, or diagnostics.

```cpp
doc.writeLog(msg);                                                    // Info (default)
doc.writeLog(msg, Document::LogSource::Application, Document::LogLevel::Debug);
```

`LogSource` says *who spoke* (`Application`, `VCG`); `LogLevel` says *whether the user
wants to hear it*, and is what the `log.verbosity` preference filters on:

| Level | Use for | Examples |
| --- | --- | --- |
| `Error` | the operation failed and the user must know | "Cannot bake scalar colors: there is no current layer." |
| `Warning` | it went ahead, but degraded or partially | "Project mesh '%1' has no filename and was skipped" |
| `Info` | the normal narration of what happened — the default | "UV islands after defragmentation: %1" |
| `Debug` | timings, counters, mask dumps, cache and GPU bookkeeping | "Load timing '%1': import %2 ms, post %3 ms" |

Rules of thumb:

- **Anything with a millisecond count in it is `Debug`.** So is anything a user could not
  act on: buffer sizes, revision numbers, callback statistics, `mask: 0x…`.
- **One line per outcome, not per element.** A per-face or per-vertex message is a bug;
  aggregate and report once.
- **Do not log progress.** Call `doc.progressCallback()` (or the `vcg::CallBackPos` you
  were given) instead. The framework renders it as a single self-overwriting line that is
  removed when the run ends, so it never accumulates in the log.
- **Do not log the failure you are already returning.** Set `errorMessage` and
  `success = false`; the caller logs it at `Error` once.
- **`qWarning`/`qDebug` do not reach the log panel** — they go to the terminal only. Use
  them for developer-only tracing, never for anything a user is meant to read.
