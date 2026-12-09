#pragma once

#include <QString>
#include <QStringList>

class QTextBrowser;

namespace MathMarkdownRenderer {

void setMarkdown(QTextBrowser &browser, const QString &markdown);

// The formulas of a Markdown text that setMarkdown() cannot draw, each as its LaTeX source
// followed by the parser's errors. setMarkdown() shows such a formula as raw source, so the
// filter help must contain none: FilterDescriptorTests checks every long description. Empty
// in a build that does not draw formulas at all (MESHLAB2_MATH_HELP off), where every formula
// is shown as source alike.
QStringList unrenderableFormulas(const QString &markdown);

} // namespace MathMarkdownRenderer
