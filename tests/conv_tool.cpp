#include <QCoreApplication>
#include <cstdio>
#include "core/Convert.h"
#include "core/Document.h"
using namespace pa;
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 4) { std::fprintf(stderr, "kullanım: conv_tool docx|xlsx|pptx|docx-layout|xlsx-sayfa|pptx-resim girdi.pdf cikti\n"); return 2; }
    const QString m = QString::fromLocal8Bit(argv[1]);
    try {
        Document d;
        d.open(QString::fromLocal8Bit(argv[2]));
        const QString out = QString::fromLocal8Bit(argv[3]);
        if (m == "docx") convert::exportWord(d, out);
        else if (m == "docx-layout") convert::exportWord(d, out, "docx", {}, convert::WordMode::Layout);
        else if (m == "xlsx") convert::exportExcel(d, out);
        else if (m == "pptx") convert::exportPowerPoint(d, out);
        else return 2;
    } catch (const std::exception &e) { std::fprintf(stderr, "HATA: %s\n", e.what()); return 1; }
    return 0;
}
