#pragma once

#include "document.h"

#include <QString>
#include <QStringList>

#include <array>
#include <optional>
#include <string>
#include <vector>

// Named scalars (docs/design/data_model.md#named-scalars). A layer holds any number of named
// float scalars per element kind -- vertex, face, polyline edge -- and one of each kind is
// current. The current one is what every filter, the renderer and the histogram read: VCGLib's
// Q(), present when the layer's ioMask says so, with its name in MeshEntry::currentScalarNames.
// The others are VCGLib named float attributes of that element. A name is stored once: the
// current scalar is never also an attribute.
//
// The functions that change scalars leave marking the change to the caller
// (Document::markMeshScalarChanged), which is what puts it in the undo history.
namespace MeshScalars {

enum class Element { Vertex, Face, Edge };
inline constexpr std::array<Element, 3> kElements { Element::Vertex, Element::Face, Element::Edge };

// What a current scalar nobody named is called: one a file brought, such as PLY's `quality`
// property, or one a filter left on a layer it created.
inline constexpr const char *kDefaultName = "quality";

// "vertex", "face", "edge": the keys of a manifest's scalarOutputs and the values of the
// scalar filters' `element` parameter.
QString elementKey(Element element);
std::optional<Element> parseElement(const QString &key);
// "vertex", "face", "edge", translated, for messages.
QString elementLabel(Element element);
int ioMaskBit(Element element);

// A name is an identifier, so that an expression can bind it as it is, and not an expression
// variable, which an expression would read instead. error, when given, says which rule a name
// that is not valid breaks.
bool isValidName(const QString &name, QString *error = nullptr);
// The variables the expression filters define (x, q, fi, elen, bbdiag, ...) and the parser's
// constants, _pi and _e: names that already mean something in an expression.
bool isExpressionVariable(const QString &name);
// A valid name for a scalar a file calls text: each character an identifier cannot hold becomes
// '_', a '_' goes first when text starts with a digit or is empty, and one goes last when text
// is an expression variable.
QString nameFrom(const QString &text);

bool hasCurrent(const Document::MeshEntry &entry, Element element);
// The current scalar's name; empty when there is none.
QString currentName(const Document::MeshEntry &entry, Element element);
// The named float attributes of that element: the scalars that are not current, sorted.
QStringList storedNames(const VCGMesh &mesh, Element element);
// Every scalar of that element, the current one first.
QStringList names(const Document::MeshEntry &entry, Element element);
// Whether any attribute of that element, of any type, already has this name: VCGLib keys an
// element's attributes by name alone.
bool nameInUse(const VCGMesh &mesh, Element element, const QString &name);

// The values of a stored scalar, and storing values under a name (replacing a stored scalar of
// that name). Indexed like the element vector, deleted elements included.
std::vector<float> storedValues(const VCGMesh &mesh, Element element, const std::string &name);
void store(VCGMesh &mesh, Element element, const std::string &name, const std::vector<float> &values);
void removeStored(VCGMesh &mesh, Element element, const std::string &name);
std::vector<float> currentValues(const VCGMesh &mesh, Element element);
void setCurrentValues(VCGMesh &mesh, Element element, const std::vector<float> &values);

// A vertex scalar a format writes to a field of its own, found by name as a save sees the layer:
// the current one, in Q(), when currentName (MeshIOSaveOptions::currentScalarNames, empty when
// the save leaves the current scalar out) is name, else the stored one. Absent when neither is.
struct VertexField
{
    bool present = false;
    bool current = false;
    VCGMesh::PerVertexAttributeHandle<float> stored;
    float operator()(const VCGVertex &v) { return current ? v.cQ() : stored[v]; }
};
VertexField vertexField(VCGMesh &mesh, const QString &currentName, const QString &name);

// Make a stored scalar current: the current one, if any, is stored under its name. Fails, with
// a message, on a name the element does not hold.
bool makeCurrent(Document::MeshEntry &entry, Element element, const QString &name, QString *error);
// Give a scalar, current or stored, a new name that no attribute of that element has.
bool rename(Document::MeshEntry &entry, Element element, const QString &from, const QString &to,
            QString *error);
// Remove a scalar. Removing the current one leaves the element without a current scalar; the
// stored ones stay, for Set Current Scalar to choose from.
bool remove(Document::MeshEntry &entry, Element element, const QString &name, QString *error);
// Name the current scalar of a layer a filter has just created: a new quantity, or the name of
// the scalar its values came from (currentName of the source). The framework names what a
// filter writes on the current layer, where it has a scalar to keep; a new layer has none.
// Nothing happens when the element has no current scalar.
void nameCurrent(Document::MeshEntry &entry, Element element, const QString &name);
// nameCurrent for every element, after the sources' current scalars: for a layer whose scalars
// are theirs, copied or interpolated. Sources that name a scalar differently leave it unnamed.
void carryNames(Document::MeshEntry &created, const std::vector<const Document::MeshEntry *> &sources);

// The current scalar of one element of one layer, set aside before a filter run that writes the
// scalar and put back or kept after it (MeshFilterPluginManager::runFilter). It waits in an
// unnamed attribute of its element, so it follows whatever the run does to the element vector:
// compaction, reordering, growth. A run that replaces the mesh wholesale takes it along; the
// handle is checked before every use, never dereferenced blind.
class Aside {
public:
    // Sets the current scalar aside; holds nothing when the element has none.
    Aside(Document::MeshEntry &entry, Element element);
    Aside(const Aside &) = delete;
    Aside &operator=(const Aside &) = delete;
    Aside(Aside &&other) noexcept;
    Aside &operator=(Aside &&) = delete;
    ~Aside() = default;

    bool holds() const { return m_held; }
    std::uint64_t meshId() const { return m_meshId; }
    Element element() const { return m_element; }
    const QString &name() const { return m_name; }

    // The run wrote a new scalar: store this one under its name, as a scalar that is not current,
    // replacing a stored scalar of that name. False when the run took the attribute along.
    bool keep(Document::MeshEntry &entry);
    // The run used the scalar as working storage: put this one back as the current scalar,
    // under its name.
    bool restore(Document::MeshEntry &entry);
    // Nothing to keep: free the attribute.
    void drop(Document::MeshEntry &entry);

private:
    bool valid(Document::MeshEntry &entry) const;

    std::uint64_t m_meshId = 0;
    Element m_element = Element::Vertex;
    QString m_name;
    bool m_held = false;
    VCGMesh::PerVertexAttributeHandle<float> m_vertex;
    VCGMesh::PerFaceAttributeHandle<float> m_face;
    VCGMesh::PerEdgeAttributeHandle<float> m_edge;
};

} // namespace MeshScalars
