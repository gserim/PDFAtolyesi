#include "ui/Icons.h"

#include <QFile>
#include <QFontDatabase>
#include <QHash>
#include <QIconEngine>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>

namespace pa::ui {

namespace {

bool g_dark = false;

struct Font {
    QString family;
    QHash<QString, QChar> map;
};

Font yukle(const QString &ad)
{
    Font f;
    int id = QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/%1.ttf").arg(ad));
    if (id >= 0)
        f.family = QFontDatabase::applicationFontFamilies(id).value(0);
    QFile js(QStringLiteral(":/fonts/%1.json").arg(ad));
    if (js.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(js.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            f.map.insert(it.key(), QChar(char16_t(it.value().toString().toUInt(nullptr, 16))));
    }
    return f;
}

const Font &solid()
{
    static Font f = yukle(QStringLiteral("fa-solid"));
    return f;
}

const Font &brands()
{
    static Font f = yukle(QStringLiteral("fa-brands"));
    return f;
}

class GlyphEngine : public QIconEngine {
public:
    GlyphEngine(QString family, QChar glyph, QColor color, bool brand)
        : m_family(std::move(family)), m_glyph(glyph), m_color(color), m_brand(brand) {}

    void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State) override
    {
        QColor renk = m_color.isValid() ? m_color : (g_dark ? QColor(0xd8, 0xde, 0xe9) : QColor(0x3a, 0x45, 0x52));
        if (mode == QIcon::Disabled)
            renk = g_dark ? QColor(0x5a, 0x62, 0x6d) : QColor(0xb4, 0xb9, 0xc0);
        else if (mode == QIcon::Active && !m_color.isValid())
            renk = accentColor();
        QFont f(m_family);
        f.setPixelSize(qMax(6, int(rect.height() * 0.82)));
        f.setStyleStrategy(QFont::PreferAntialias);
        if (!m_brand)
            f.setWeight(QFont::Black);
        p->save();
        p->setRenderHint(QPainter::TextAntialiasing);
        p->setFont(f);
        p->setPen(renk);
        p->drawText(rect, Qt::AlignCenter, QString(m_glyph));
        p->restore();
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(0, 0), size), mode, state);
        return pm;
    }

    QIconEngine *clone() const override { return new GlyphEngine(m_family, m_glyph, m_color, m_brand); }

private:
    QString m_family;
    QChar m_glyph;
    QColor m_color;
    bool m_brand;
};

} // namespace

void setIconTheme(bool dark) { g_dark = dark; }

QColor accentColor() { return QColor(0x2b, 0x6f, 0xd6); }

QIcon icon(const QString &name, const QColor &color)
{
    const bool marka = name.startsWith(QLatin1String("brands:"));
    const QString ad = marka ? name.mid(7) : name;
    const Font &f = marka ? brands() : solid();
    QChar g = f.map.value(ad, QChar());
    if (g.isNull())
        g = solid().map.value(QStringLiteral("question-circle"), QChar(u'?'));
    return QIcon(new GlyphEngine(f.family, g, color, marka));
}

} // namespace pa::ui
