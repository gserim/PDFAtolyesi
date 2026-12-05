#include <QCoreApplication>
#include <cstdio>
#include "core/Document.h"
#include "core/Reflow.h"
using namespace pa;
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Document d;
    d.open(QString::fromLocal8Bit(argv[1]));
    auto r = reflow::analyze(d, {});
    std::printf("gövde=%.1f header=%d footer=%d\n", r.bodySize, int(r.header.size()), int(r.footer.size()));
    for (auto &h : r.header) std::printf(" H: %s\n", qPrintable(h.plain()));
    for (auto &h : r.footer) { QString s; for (auto &x : h.runs) s += x.pageNumber ? "{PAGE}" : x.text; std::printf(" F: %s\n", qPrintable(s)); }
    for (auto &p : r.pages) {
        std::printf("== sayfa %d (%.0fx%.0f) tarama=%d\n", p.index + 1, p.size.width(), p.size.height(), p.hasScanImage);
        for (auto &b : p.blocks) {
            if (b.type == reflow::Block::Paragraph) {
                auto &q = b.para;
                std::printf("P h=%d list=%d/%d al=%d sb=%.1f lm=%.2f ind=%.0f/%.0f sz=%.1f lines=%d '%s'\n", q.headingLevel, int(q.list), q.listLevel, int(q.align), q.spaceBefore,
                            q.lineMultiple, q.indentLeft, q.firstLine, q.size, q.lineCount, qPrintable(q.plain().left(60)));
            } else if (b.type == reflow::Block::TableBlock) {
                std::printf("T %dx%d ruled=%d\n", b.table.rows(), b.table.cols(), b.table.ruled);
                for (auto &row : b.table.grid()) std::printf("   | %s\n", qPrintable(row.join(" | ")));
            } else std::printf("IMG %.0fx%.0f %s\n", b.image.box.width(), b.image.box.height(), qPrintable(b.image.ext));
        }
    }
}
