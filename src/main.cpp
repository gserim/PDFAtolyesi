// PDF Atölyesi — giriş noktası.
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QSettings>
#include <QTextStream>
#include <exception>

#include "ui/Dialogs.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"

namespace {

void hataYaz(const QString &metin)
{
    QFile f(QDir(pa::ui::settingsDir()).filePath(QStringLiteral("hata_gunlugu.txt")));
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream(&f) << QDateTime::currentDateTime().toString(Qt::ISODate) << "  " << metin << "\n";
    }
}

// Qt olay döngüsünde fırlatılan beklenmeyen istisnaları yakalar.
class Uygulama : public QApplication {
public:
    using QApplication::QApplication;
    bool notify(QObject *alici, QEvent *olay) override
    {
        try {
            return QApplication::notify(alici, olay);
        } catch (const std::exception &e) {
            const QString m = QString::fromUtf8(e.what());
            hataYaz(m);
            QMessageBox::critical(nullptr, QStringLiteral("PDF Atölyesi - Hata"),
                                  QStringLiteral("Beklenmeyen bir hata oluştu:\n\n%1").arg(m));
        }
        return false;
    }
};

} // namespace

int main(int argc, char **argv)
{
    QApplication::setOrganizationName(QStringLiteral("PDFAtolyesi"));
    QApplication::setApplicationName(QStringLiteral("PDF Atölyesi"));
    QApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION));
    Uygulama app(argc, argv);

    pa::ui::applyTheme(QSettings().value(QStringLiteral("koyu"), false).toBool());
    pa::ui::MainWindow w;
    w.show();
    const QStringList args = app.arguments();
    const int ti = int(args.indexOf(QStringLiteral("--arayuz-testi")));
    if (ti >= 0 && ti + 2 < args.size())
        return w.runSelfTest(args[ti + 1], args[ti + 2]) ? 1 : 0;
    for (const QString &arg : app.arguments().mid(1))
        if (QFileInfo::exists(arg))
            w.openFile(arg);
    return app.exec();
}
