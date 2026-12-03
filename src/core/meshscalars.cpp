#include "meshscalars.h"

#include <wrap/io_trimesh/io_mask.h>

#include <QObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <typeindex>

namespace MeshScalars {

namespace {

using Alloc = vcg::tri::Allocator<VCGMesh>;
using Mask = vcg::tri::io::Mask;

// One element kind's containers and VCGLib calls, so that everything below is written once.
template <Element E> struct Kind;

template <> struct Kind<Element::Vertex> {
    static auto &elements(VCGMesh &m) { return m.vert; }
    static const auto &elements(const VCGMesh &m) { return m.vert; }
    static const auto &attributes(const VCGMesh &m) { return m.vert_attr; }
    static auto find(VCGMesh &m, const std::string &n) { return Alloc::FindPerVertexAttribute<float>(m, n); }
    static auto find(const VCGMesh &m, const std::string &n) { return Alloc::FindPerVertexAttribute<float>(m, n); }
    static auto add(VCGMesh &m, const std::string &n) { return Alloc::AddPerVertexAttribute<float>(m, n); }
    static void eraseNamed(VCGMesh &m, const std::string &n) { Alloc::DeletePerVertexAttribute(m, n); }
    template <class H> static void eraseHandle(VCGMesh &m, H &h) { Alloc::DeletePerVertexAttribute<float>(m, h); }
};

template <> struct Kind<Element::Face> {
    static auto &elements(VCGMesh &m) { return m.face; }
    static const auto &elements(const VCGMesh &m) { return m.face; }
    static const auto &attributes(const VCGMesh &m) { return m.face_attr; }
    static auto find(VCGMesh &m, const std::string &n) { return Alloc::FindPerFaceAttribute<float>(m, n); }
    static auto find(const VCGMesh &m, const std::string &n) { return Alloc::FindPerFaceAttribute<float>(m, n); }
    static auto add(VCGMesh &m, const std::string &n) { return Alloc::AddPerFaceAttribute<float>(m, n); }
    static void eraseNamed(VCGMesh &m, const std::string &n) { Alloc::DeletePerFaceAttribute(m, n); }
    template <class H> static void eraseHandle(VCGMesh &m, H &h) { Alloc::DeletePerFaceAttribute<float>(m, h); }
};

template <> struct Kind<Element::Edge> {
    static auto &elements(VCGMesh &m) { return m.edge; }
    static const auto &elements(const VCGMesh &m) { return m.edge; }
    static const auto &attributes(const VCGMesh &m) { return m.edge_attr; }
    static auto find(VCGMesh &m, const std::string &n) { return Alloc::FindPerEdgeAttribute<float>(m, n); }
    static auto find(const VCGMesh &m, const std::string &n) { return Alloc::FindPerEdgeAttribute<float>(m, n); }
    static auto add(VCGMesh &m, const std::string &n) { return Alloc::AddPerEdgeAttribute<float>(m, n); }
    static void eraseNamed(VCGMesh &m, const std::string &n) { Alloc::DeletePerEdgeAttribute(m, n); }
    template <class H> static void eraseHandle(VCGMesh &m, H &h) { Alloc::DeletePerEdgeAttribute<float>(m, h); }
};

template <class Fn>
decltype(auto) withKind(Element element, Fn &&fn)
{
    switch (element) {
    case Element::Face: return fn(Kind<Element::Face>{});
    case Element::Edge: return fn(Kind<Element::Edge>{});
    case Element::Vertex: break;
    }
    return fn(Kind<Element::Vertex>{});
}

// VCGLib's Find matches an attribute by name and size, so an int attribute would pass for a
// float one; the type recorded at creation tells them apart.
bool isFloatAttribute(const vcg::PointerToAttribute &a, const std::string &name)
{
    return !a._name.empty() && a._name == name && a._type == std::type_index(typeid(float));
}

template <class K>
bool hasStored(const VCGMesh &m, const std::string &name)
{
    const auto &attributes = K::attributes(m);
    return std::any_of(attributes.begin(), attributes.end(),
                       [&](const vcg::PointerToAttribute &a) { return isFloatAttribute(a, name); });
}

void fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

} // namespace

QString elementKey(Element element)
{
    switch (element) {
    case Element::Face: return QStringLiteral("face");
    case Element::Edge: return QStringLiteral("edge");
    case Element::Vertex: break;
    }
    return QStringLiteral("vertex");
}

std::optional<Element> parseElement(const QString &key)
{
    for (const Element element : kElements) {
        if (key == elementKey(element))
            return element;
    }
    return std::nullopt;
}

QString elementLabel(Element element)
{
    switch (element) {
    case Element::Face: return QObject::tr("face");
    case Element::Edge: return QObject::tr("edge");
    case Element::Vertex: break;
    }
    return QObject::tr("vertex");
}

int ioMaskBit(Element element)
{
    switch (element) {
    case Element::Face: return Mask::IOM_FACEQUALITY;
    case Element::Edge: return Mask::IOM_EDGEQUALITY;
    case Element::Vertex: break;
    }
    return Mask::IOM_VERTQUALITY;
}

bool isValidName(const QString &name, QString *error)
{
    static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    if (!identifier.match(name).hasMatch()) {
        fail(error, QObject::tr("'%1' is not a valid name: use letters, digits and underscores, not "
                                "starting with a digit.").arg(name));
        return false;
    }
    if (isExpressionVariable(name)) {
        fail(error, QObject::tr("'%1' is not a valid name: expressions already read %1 as a variable "
                                "of their own.").arg(name));
        return false;
    }
    return true;
}

bool isExpressionVariable(const QString &name)
{
    // The expression filters' DefineVar calls, which the descriptor tests hold this list to
    // (expressionVariablesCannotNameAScalar), and muParser's two constants.
    static const QSet<QString> kVariables = [] {
        QSet<QString> variables;
        for (const char *variable : {
                 // a vertex
                 "x", "y", "z", "nx", "ny", "nz", "r", "g", "b", "a", "q", "vi", "vtu", "vtv", "ti", "vsel",
                 // a face, and its corners or an edge's endpoints
                 "fi", "fr", "fg", "fb", "fa", "fq", "fnx", "fny", "fnz", "fsel",
                 "wtu0", "wtv0", "wtu1", "wtv1", "wtu2", "wtv2",
                 "x0", "y0", "z0", "x1", "y1", "z1", "x2", "y2", "z2",
                 "nx0", "ny0", "nz0", "nx1", "ny1", "nz1", "nx2", "ny2", "nz2",
                 "r0", "g0", "b0", "a0", "r1", "g1", "b1", "a1", "r2", "g2", "b2", "a2",
                 "q0", "q1", "q2", "vi0", "vi1", "vi2", "vsel0", "vsel1", "vsel2",
                 // an edge
                 "er", "eg", "eb", "ea", "eq", "ei", "esel", "elen", "emx", "emy", "emz",
                 "edx", "edy", "edz", "es", "earc", "eidx", "ech",
                 // the bounding box
                 "xmin", "ymin", "zmin", "xmax", "ymax", "zmax", "xmid", "ymid", "zmid",
                 "xdim", "ydim", "zdim", "bbdiag",
                 // the parser's constants: binding a variable of their name throws
                 "_pi", "_e" })
            variables.insert(QString::fromLatin1(variable));
        return variables;
    }();
    return kVariables.contains(name);
}

QString nameFrom(const QString &text)
{
    static const QRegularExpression invalid(QStringLiteral("[^A-Za-z0-9_]"));
    QString name = text;
    name.replace(invalid, QStringLiteral("_"));
    if (name.isEmpty() || name.front().isDigit())
        name.prepend(QLatin1Char('_'));
    if (isExpressionVariable(name))
        name.append(QLatin1Char('_'));
    return name;
}

bool hasCurrent(const Document::MeshEntry &entry, Element element)
{
    return (entry.ioMask & ioMaskBit(element)) != 0;
}

QString currentName(const Document::MeshEntry &entry, Element element)
{
    if (!hasCurrent(entry, element))
        return {};
    const QString &name = entry.currentScalarNames[size_t(element)];
    return name.isEmpty() ? QString::fromLatin1(kDefaultName) : name;
}

QStringList storedNames(const VCGMesh &mesh, Element element)
{
    QStringList out;
    withKind(element, [&](auto kind) {
        using K = decltype(kind);
        for (const vcg::PointerToAttribute &a : K::attributes(mesh)) {
            if (isFloatAttribute(a, a._name))
                out << QString::fromStdString(a._name);
        }
    });
    out.sort(Qt::CaseInsensitive);
    return out;
}

QStringList names(const Document::MeshEntry &entry, Element element)
{
    QStringList out = storedNames(entry.mesh, element);
    if (hasCurrent(entry, element))
        out.prepend(currentName(entry, element));
    return out;
}

bool nameInUse(const VCGMesh &mesh, Element element, const QString &name)
{
    const std::string key = name.toStdString();
    return withKind(element, [&](auto kind) {
        using K = decltype(kind);
        const auto &attributes = K::attributes(mesh);
        return std::any_of(attributes.begin(), attributes.end(),
                           [&](const vcg::PointerToAttribute &a) { return a._name == key; });
    });
}

std::vector<float> storedValues(const VCGMesh &mesh, Element element, const std::string &name)
{
    return withKind(element, [&](auto kind) {
        using K = decltype(kind);
        std::vector<float> values;
        if (!hasStored<K>(mesh, name))
            return values;
        const auto h = K::find(mesh, name);
        const auto &elements = K::elements(mesh);
        values.resize(elements.size());
        for (size_t i = 0; i < elements.size(); ++i)
            values[i] = h[i];
        return values;
    });
}

void store(VCGMesh &mesh, Element element, const std::string &name, const std::vector<float> &values)
{
    withKind(element, [&](auto kind) {
        using K = decltype(kind);
        K::eraseNamed(mesh, name);
        auto h = K::add(mesh, name);
        const size_t n = std::min(values.size(), K::elements(mesh).size());
        for (size_t i = 0; i < n; ++i)
            h[i] = values[i];
    });
}

void removeStored(VCGMesh &mesh, Element element, const std::string &name)
{
    withKind(element, [&](auto kind) {
        using K = decltype(kind);
        if (hasStored<K>(mesh, name))
            K::eraseNamed(mesh, name);
    });
}

std::vector<float> currentValues(const VCGMesh &mesh, Element element)
{
    return withKind(element, [&](auto kind) {
        using K = decltype(kind);
        const auto &elements = K::elements(mesh);
        std::vector<float> values(elements.size());
        for (size_t i = 0; i < elements.size(); ++i)
            values[i] = elements[i].cQ();
        return values;
    });
}

void setCurrentValues(VCGMesh &mesh, Element element, const std::vector<float> &values)
{
    withKind(element, [&](auto kind) {
        using K = decltype(kind);
        auto &elements = K::elements(mesh);
        for (size_t i = 0; i < std::min(values.size(), elements.size()); ++i)
            elements[i].Q() = values[i];
    });
}

VertexField vertexField(VCGMesh &mesh, const QString &currentName, const QString &name)
{
    VertexField field;
    const std::string key = name.toStdString();
    if (!name.isEmpty() && currentName == name) {
        field.present = field.current = true;
    } else if (hasStored<Kind<Element::Vertex>>(mesh, key)) {
        field.stored = Kind<Element::Vertex>::find(mesh, key);
        field.present = true;
    }
    return field;
}

bool makeCurrent(Document::MeshEntry &entry, Element element, const QString &name, QString *error)
{
    if (name == currentName(entry, element))
        return true;
    const std::string key = name.toStdString();
    if (!storedNames(entry.mesh, element).contains(name)) {
        fail(error, QObject::tr("'%1' has no %2 scalar named '%3'.")
                        .arg(entry.name, elementLabel(element), name));
        return false;
    }
    const std::vector<float> values = storedValues(entry.mesh, element, key);
    removeStored(entry.mesh, element, key);
    if (hasCurrent(entry, element))
        store(entry.mesh, element, currentName(entry, element).toStdString(),
              currentValues(entry.mesh, element));
    setCurrentValues(entry.mesh, element, values);
    entry.ioMask |= ioMaskBit(element);
    entry.currentScalarNames[size_t(element)] = name;
    return true;
}

bool rename(Document::MeshEntry &entry, Element element, const QString &from, const QString &to,
            QString *error)
{
    if (!isValidName(to, error))
        return false;
    if (to == from)
        return true;
    if (to == currentName(entry, element) || nameInUse(entry.mesh, element, to)) {
        fail(error, QObject::tr("'%1' already has a %2 attribute named '%3'.")
                        .arg(entry.name, elementLabel(element), to));
        return false;
    }
    if (from == currentName(entry, element)) {
        entry.currentScalarNames[size_t(element)] = to;
        return true;
    }
    if (!storedNames(entry.mesh, element).contains(from)) {
        fail(error, QObject::tr("'%1' has no %2 scalar named '%3'.")
                        .arg(entry.name, elementLabel(element), from));
        return false;
    }
    const std::vector<float> values = storedValues(entry.mesh, element, from.toStdString());
    removeStored(entry.mesh, element, from.toStdString());
    store(entry.mesh, element, to.toStdString(), values);
    return true;
}

bool remove(Document::MeshEntry &entry, Element element, const QString &name, QString *error)
{
    if (name == currentName(entry, element)) {
        entry.ioMask &= ~ioMaskBit(element);
        entry.currentScalarNames[size_t(element)].clear();
        return true;
    }
    if (!storedNames(entry.mesh, element).contains(name)) {
        fail(error, QObject::tr("'%1' has no %2 scalar named '%3'.")
                        .arg(entry.name, elementLabel(element), name));
        return false;
    }
    removeStored(entry.mesh, element, name.toStdString());
    return true;
}

void nameCurrent(Document::MeshEntry &entry, Element element, const QString &name)
{
    if (hasCurrent(entry, element))
        entry.currentScalarNames[size_t(element)] = name == QLatin1String(kDefaultName) ? QString() : name;
}

void carryNames(Document::MeshEntry &created, const std::vector<const Document::MeshEntry *> &sources)
{
    for (Element element : kElements) {
        QStringList found;
        for (const Document::MeshEntry *source : sources) {
            if (hasCurrent(*source, element) && !found.contains(currentName(*source, element)))
                found << currentName(*source, element);
        }
        if (found.size() == 1)
            nameCurrent(created, element, found.front());
    }
}

// ---- Aside ------------------------------------------------------------------------------

namespace {

template <class Fn>
decltype(auto) withHandle(Element element,
                          VCGMesh::PerVertexAttributeHandle<float> &vertex,
                          VCGMesh::PerFaceAttributeHandle<float> &face,
                          VCGMesh::PerEdgeAttributeHandle<float> &edge, Fn &&fn)
{
    switch (element) {
    case Element::Face: return fn(Kind<Element::Face>{}, face);
    case Element::Edge: return fn(Kind<Element::Edge>{}, edge);
    case Element::Vertex: break;
    }
    return fn(Kind<Element::Vertex>{}, vertex);
}

} // namespace

Aside::Aside(Document::MeshEntry &entry, Element element)
    : m_meshId(entry.meshId)
    , m_element(element)
{
    if (!hasCurrent(entry, element))
        return;
    m_name = currentName(entry, element);
    m_held = true;
    withHandle(m_element, m_vertex, m_face, m_edge, [&](auto kind, auto &h) {
        using K = decltype(kind);
        h = K::add(entry.mesh, std::string());
        auto &elements = K::elements(entry.mesh);
        for (size_t i = 0; i < elements.size(); ++i)
            h[i] = elements[i].cQ();
    });
}

Aside::Aside(Aside &&other) noexcept
    : m_meshId(other.m_meshId)
    , m_element(other.m_element)
    , m_name(std::move(other.m_name))
    , m_held(other.m_held)
    , m_vertex(other.m_vertex)
    , m_face(other.m_face)
    , m_edge(other.m_edge)
{
    other.m_held = false;
}

bool Aside::valid(Document::MeshEntry &entry) const
{
    if (!m_held || entry.meshId != m_meshId)
        return false;
    auto &self = const_cast<Aside &>(*this);
    return withHandle(m_element, self.m_vertex, self.m_face, self.m_edge, [&](auto kind, auto &h) {
        using K = decltype(kind);
        // By identity, without dereferencing: the attribute is ours only if the set still holds
        // this very storage under this number. A run that cleared the mesh resets VCGLib's
        // attribute counter, and the storage it kept then holds the new elements' defaults,
        // not the scalar: a counter below our number says so.
        if (entry.mesh.attrn < h.n_attr)
            return false;
        const auto &attributes = K::attributes(entry.mesh);
        return std::any_of(attributes.begin(), attributes.end(), [&](const vcg::PointerToAttribute &a) {
            return a._handle == h._handle && a.n_attr == h.n_attr;
        });
    });
}

bool Aside::keep(Document::MeshEntry &entry)
{
    if (!valid(entry)) {
        m_held = false;
        return false;
    }
    withHandle(m_element, m_vertex, m_face, m_edge, [&](auto kind, auto &h) {
        using K = decltype(kind);
        const size_t n = K::elements(entry.mesh).size();
        std::vector<float> values(n);
        for (size_t i = 0; i < n; ++i)
            values[i] = h[i];
        K::eraseHandle(entry.mesh, h);
        store(entry.mesh, m_element, m_name.toStdString(), values);
    });
    m_held = false;
    return true;
}

bool Aside::restore(Document::MeshEntry &entry)
{
    if (!valid(entry)) {
        m_held = false;
        return false;
    }
    withHandle(m_element, m_vertex, m_face, m_edge, [&](auto kind, auto &h) {
        using K = decltype(kind);
        auto &elements = K::elements(entry.mesh);
        for (size_t i = 0; i < elements.size(); ++i)
            elements[i].Q() = h[i];
        K::eraseHandle(entry.mesh, h);
    });
    entry.ioMask |= ioMaskBit(m_element);
    entry.currentScalarNames[size_t(m_element)] = m_name;
    m_held = false;
    return true;
}

void Aside::drop(Document::MeshEntry &entry)
{
    if (valid(entry)) {
        withHandle(m_element, m_vertex, m_face, m_edge, [&](auto kind, auto &h) {
            using K = decltype(kind);
            K::eraseHandle(entry.mesh, h);
        });
    }
    m_held = false;
}

} // namespace MeshScalars
