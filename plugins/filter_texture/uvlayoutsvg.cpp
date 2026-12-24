#include "uvlayoutsvg.h"

#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/parametrization/uv_pattern.h>
#include <vcg/complex/algorithms/update/topology.h>
#include <vcg/space/outline2_packer.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QXmlStreamWriter>

#include <algorithm>
#include <cmath>
#include <vector>

namespace UvLayoutSvg {

namespace {

using UVMesh = UvLayerUtils::UVMesh;
using Pattern = vcg::tri::UVPattern<UVMesh>;
using Point2 = vcg::Point2d;

// The drawing of one page, as SVG path data per line style, and its labels.
struct Page
{
    QString cut, mountain, valley, glue;
    struct Label { Point2 at; double size; int text; };
    std::vector<Label> labels;
};

QString number(double v)
{
    return QString::number(v, 'f', 3);
}

QString pagePath(const QString &path, int page, int pageCount)
{
    if (pageCount == 1)
        return path;
    const QFileInfo info(path);
    const QString suffix = info.suffix().isEmpty() ? QStringLiteral("svg") : info.suffix();
    return info.dir().filePath(QStringLiteral("%1_%2.%3").arg(info.completeBaseName()).arg(page + 1).arg(suffix));
}

QString writePage(const QString &file, const Page &page, const Options &options)
{
    QFile out(file);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text))
        return QObject::tr("Cannot write '%1'.").arg(file);
    const double w = options.pageMm.width(), h = options.pageMm.height();
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("svg"));
    xml.writeDefaultNamespace(QStringLiteral("http://www.w3.org/2000/svg"));
    xml.writeAttribute(QStringLiteral("width"), number(w) + QStringLiteral("mm"));
    xml.writeAttribute(QStringLiteral("height"), number(h) + QStringLiteral("mm"));
    xml.writeAttribute(QStringLiteral("viewBox"), QStringLiteral("0 0 %1 %2").arg(number(w), number(h)));
    // Cut solid, mountain folds dash-dot, valley folds dashed (the origami convention), and dotted
    // the base of a tab that stays flat, up to which its partner is glued. Each is a path of its own so that a cutting plotter can be given one style at a time.
    const struct { const char *id; const QString &d; const char *color; const char *dash; } styles[] = {
        { "cut", page.cut, "#000000", nullptr },
        { "mountain", page.mountain, "#d01010", "3 1 0.6 1" },
        { "valley", page.valley, "#1040d0", "2 1" },
        { "glue", page.glue, "#808080", "0.4 0.8" },
    };
    for (const auto &style : styles) {
        if (style.d.isEmpty())
            continue;
        xml.writeStartElement(QStringLiteral("path"));
        xml.writeAttribute(QStringLiteral("id"), QString::fromLatin1(style.id));
        xml.writeAttribute(QStringLiteral("d"), style.d);
        xml.writeAttribute(QStringLiteral("fill"), QStringLiteral("none"));
        xml.writeAttribute(QStringLiteral("stroke"), QString::fromLatin1(style.color));
        xml.writeAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.2"));
        if (style.dash)
            xml.writeAttribute(QStringLiteral("stroke-dasharray"), QString::fromLatin1(style.dash));
        xml.writeEndElement();
    }
    if (!page.labels.empty()) {
        xml.writeStartElement(QStringLiteral("g"));
        xml.writeAttribute(QStringLiteral("id"), QStringLiteral("labels"));
        xml.writeAttribute(QStringLiteral("font-family"), QStringLiteral("sans-serif"));
        xml.writeAttribute(QStringLiteral("text-anchor"), QStringLiteral("middle"));
        xml.writeAttribute(QStringLiteral("dominant-baseline"), QStringLiteral("central"));
        for (const Page::Label &label : page.labels) {
            xml.writeStartElement(QStringLiteral("text"));
            xml.writeAttribute(QStringLiteral("x"), number(label.at.X()));
            xml.writeAttribute(QStringLiteral("y"), number(h - label.at.Y()));
            xml.writeAttribute(QStringLiteral("font-size"), number(label.size));
            xml.writeCharacters(QString::number(label.text));
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }
    xml.writeEndElement();
    xml.writeEndDocument();
    return out.error() == QFileDevice::NoError ? QString() : QObject::tr("Cannot write '%1'.").arg(file);
}

} // namespace

QString write(UVMesh &m, const QString &path, const Options &options, Report &report)
{
    report = Report();
    const double w = options.pageMm.width() - 2 * options.marginMm;
    const double h = options.pageMm.height() - 2 * options.marginMm;
    if (!(w > 0 && h > 0))
        return QObject::tr("The margins leave no room on a %1 x %2 mm page.")
            .arg(options.pageMm.width()).arg(options.pageMm.height());
    if (options.trueSize && !(options.ratio > 0 && options.mmPerUnit > 0))
        return QObject::tr("The scale ratio must be positive.");

    // A layer with per-vertex texture coordinates has its vertices split along the seams: merged
    // again, each seam finds the side across it.
    vcg::tri::Clean<UVMesh>::RemoveDuplicateVertex(m);
    vcg::tri::UpdateTopology<UVMesh>::FaceFace(m);
    std::vector<Pattern::Side> sides;
    std::vector<Pattern::Chart> charts;
    std::vector<int> faceChart;
    try {
        Pattern::Analyse(m, sides, charts, faceChart);
    } catch (const std::exception &e) {
        return QObject::tr("A pattern needs every edge shared by at most two faces: %1").arg(QString::fromUtf8(e.what()));
    }

    // A chart is drawn if it has a size on paper. Its orientation in UV says which side is printed:
    // counter-clockwise shows the outside, so a clockwise one swaps mountain and valley folds.
    const size_t chartNum = charts.size();
    std::vector<double> areaUV(chartNum, 0);
    std::vector<int> texture(chartNum, 0);
    for (size_t fi = 0; fi < m.face.size(); ++fi) {
        const auto &f = m.face[fi];
        if (f.IsD())
            continue;
        areaUV[size_t(faceChart[fi])] += (f.cWT(1).P() - f.cWT(0).P()) ^ (f.cWT(2).P() - f.cWT(0).P());
        texture[size_t(faceChart[fi])] = f.cWT(0).N();
    }
    std::vector<bool> drawn(chartNum);
    std::vector<double> mmPerUV(chartNum, 0);
    const double textureSide = std::min(w, h);
    for (size_t c = 0; c < chartNum; ++c) {
        drawn[c] = charts[c].uvPer3D > 0 && areaUV[c] != 0;
        if (!drawn[c]) {
            report.skippedFaces += charts[c].faceNum;
            continue;
        }
        ++report.pieces;
        report.maxStretch = std::max(report.maxStretch, double(charts[c].stretch));
        mmPerUV[c] = options.trueSize ? options.mmPerUnit / (options.ratio * charts[c].uvPer3D) : textureSide;
    }
    if (report.pieces == 0)
        return QObject::tr("No chart of the UV layout has an area to draw.");
    const auto sideDrawn = [&](const Pattern::Side &s) {
        return drawn[size_t(s.chart)] && (s.kind != Pattern::SideKind::Seam || drawn[size_t(sides[size_t(s.partner)].chart)]);
    };

    // Glue tabs, at true size only: their depth is a length on paper.
    std::vector<Pattern::Tab> tabs;
    std::vector<int> tabOfSide(sides.size(), -1);
    if (options.trueSize && options.tabMm > 0) {
        Pattern::PlaceTabs(m, faceChart, sides, charts, options.tabMm * options.ratio / options.mmPerUnit, tabs);
        for (size_t t = 0; t < tabs.size(); ++t)
            if (sideDrawn(sides[size_t(tabs[t].side)]))
                tabOfSide[size_t(tabs[t].side)] = int(t);
    }
    for (size_t k = 0; k < sides.size(); ++k)
        if (sides[k].kind == Pattern::SideKind::Seam && sides[k].partner > int(k) && sideDrawn(sides[k])) {
            ++report.seamPairs;
            if (options.trueSize && options.tabMm > 0 && tabOfSide[k] < 0 && tabOfSide[size_t(sides[k].partner)] < 0)
                ++report.missingTabs;
        }

    // Each chart on paper, in millimetres with y up: scaled, then placed on its page. At true size
    // the charts with their tabs are packed on as few pages as they need; in texture space the UV
    // square fills the page, one page per texture.
    std::vector<vcg::Similarity2d> placement(chartNum);
    std::vector<int> pageOf(chartNum, 0);
    int pageCount = 1;
    if (options.trueSize) {
        std::vector<std::vector<Point2>> outline(chartNum);
        for (size_t fi = 0; fi < m.face.size(); ++fi)
            if (!m.face[fi].IsD() && drawn[size_t(faceChart[fi])])
                for (int i = 0; i < 3; ++i)
                    outline[size_t(faceChart[fi])].push_back(m.face[fi].cWT(i).P() * mmPerUV[size_t(faceChart[fi])]);
        for (size_t s = 0; s < sides.size(); ++s)
            if (tabOfSide[s] >= 0)
                for (const Point2 &p : tabs[size_t(tabOfSide[s])].corner)
                    outline[size_t(sides[s].chart)].push_back(p * mmPerUV[size_t(sides[s].chart)]);
        std::vector<std::vector<Point2>> polys;
        std::vector<size_t> chartOfPoly;
        for (size_t c = 0; c < chartNum; ++c)
            if (drawn[c]) {
                polys.push_back(outline[c]);
                chartOfPoly.push_back(c);
            }
        std::vector<vcg::Similarity2d> packed;
        std::vector<int> packedPage;
        // Half a millimetre is finer than the spacing between pieces needs to be.
        pageCount = vcg::PolyPacker<double>::PackOnPagesAsObjectOrientedRect(
            polys, Point2(w, h), 0.5, options.spacingMm, packed, packedPage);
        if (pageCount == 0) {
            double longest = 0;
            for (const auto &poly : polys) {
                float rot = 0;
                const vcg::Box2d box = vcg::PolyPacker<double>::getPolyOOBB(poly, rot);
                longest = std::max(longest, std::max(box.DimX(), box.DimY()));
            }
            return QObject::tr("A piece is %1 mm long and does not fit in the %2 x %3 mm left inside the margins: "
                               "raise the scale ratio or the page size.")
                .arg(longest, 0, 'f', 1).arg(w, 0, 'f', 1).arg(h, 0, 'f', 1);
        }
        for (size_t k = 0; k < polys.size(); ++k) {
            placement[chartOfPoly[k]] = packed[k];
            pageOf[chartOfPoly[k]] = packedPage[k];
        }
    } else {
        for (size_t c = 0; c < chartNum; ++c) {
            pageOf[c] = std::max(0, texture[c]);
            pageCount = std::max(pageCount, pageOf[c] + 1);
        }
    }
    const Point2 margin(options.marginMm, options.marginMm);
    const auto onPaper = [&](size_t c, const Point2 &uv) { return placement[c] * (uv * mmPerUV[c]) + margin; };

    std::vector<Page> pages{ size_t(pageCount) };
    const double H = options.pageMm.height();
    const auto line = [&](QString &d, const Point2 &a, const Point2 &b) {
        d += QStringLiteral("M%1 %2L%3 %4").arg(number(a.X()), number(H - a.Y()), number(b.X()), number(H - b.Y()));
    };
    const double minFold = options.minFoldDeg * M_PI / 180.0;
    for (size_t k = 0; k < sides.size(); ++k) {
        const Pattern::Side &s = sides[k];
        const size_t c = size_t(s.chart);
        if (!drawn[c])
            continue;
        Page &page = pages[size_t(pageOf[c])];
        const Point2 a = onPaper(c, s.a), b = onPaper(c, s.b);
        // The line to fold a side of this piece along, by the angle to the face across it.
        const auto foldLine = [&](double dihedral, QString *flat) {
            QString *d = std::abs(dihedral) < minFold ? flat
                : (dihedral > 0) == (areaUV[c] > 0) ? &page.mountain : &page.valley;
            if (d)
                line(*d, a, b);
        };
        if (s.kind == Pattern::SideKind::Fold) {
            foldLine(s.dihedral, nullptr);
            continue;
        }
        if (tabOfSide[k] >= 0) {
            // The tab is glued behind the partner piece, so it folds as the surface does at the seam.
            const auto &corner = tabs[size_t(tabOfSide[k])].corner;
            foldLine(vcg::face::DihedralAngleRad(m.face[size_t(s.face)], s.edge), &page.glue);
            line(page.cut, onPaper(c, corner[1]), onPaper(c, corner[2]));
            line(page.cut, onPaper(c, corner[2]), onPaper(c, corner[3]));
            line(page.cut, onPaper(c, corner[3]), onPaper(c, corner[0]));
        } else {
            line(page.cut, a, b);
        }
        if (s.kind == Pattern::SideKind::Seam && sideDrawn(s) && options.labelMm > 0) {
            // Inside the piece, its own height in from the middle of the side, and no taller than
            // half the side, so that the labels of a small face stay apart.
            const Point2 third = onPaper(c, m.face[size_t(s.face)].cWT((s.edge + 2) % 3).P());
            Point2 in(-(b - a).Y(), (b - a).X());
            if (in * (third - a) < 0)
                in = -in;
            const double length = in.Norm();
            const double size = std::min(options.labelMm, length * 0.5);
            if (length > 0)
                page.labels.push_back({ (a + b) * 0.5 + in * (size / length), size, s.label });
        }
    }
    for (int p = 0; p < pageCount; ++p) {
        const QString file = pagePath(path, p, pageCount);
        const QString error = writePage(file, pages[size_t(p)], options);
        if (!error.isEmpty())
            return error;
        report.files.push_back(file);
    }
    return {};
}

} // namespace UvLayoutSvg
