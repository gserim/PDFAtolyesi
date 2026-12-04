#include "ui/Theme.h"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>

#include "ui/Icons.h"

namespace pa::ui {

namespace {

bool g_dark = false;

const char *STIL = R"(
QToolTip { padding: 4px; }
#serit QTabBar::tab { padding: 6px 14px; margin-right: 1px; border: none; font-size: 13px; }
#serit QTabBar::tab:selected { border-bottom: 3px solid %vurgu%; font-weight: 600; }
#serit::pane { border: none; border-top: 1px solid %cizgi%; border-bottom: 1px solid %cizgi%; background: %serit%; }
#seritSayfa { background: %serit%; }
#grup { background: transparent; border-right: 1px solid %cizgi%; }
#grupBaslik { color: %soluk%; font-size: 11px; }
#seritSayfa QToolButton { border: 1px solid transparent; border-radius: 4px; padding: 2px 3px; }
#seritSayfa QToolButton:hover { background: %hover%; border-color: %cizgi%; }
#seritSayfa QToolButton:checked { background: %secili%; border-color: %vurgu%; }
#dosyaDugme { background: %vurgu%; color: white; border: none; padding: 6px 18px; font-weight: 600; font-size: 13px; }
#dosyaDugme:hover { background: #1f5bb5; }
#hizliCubuk { background: %serit%; border-bottom: 1px solid %cizgi%; }
#hizliCubuk QToolButton { border: none; padding: 2px; }
#hizliCubuk QToolButton:hover { background: %hover%; }
#kart { background: %kart%; border: 1px solid %cizgi%; border-radius: 10px; }
#kart:hover { border: 1px solid %vurgu%; background: %hover%; }
#kartBaslik { font-size: 14px; font-weight: 600; }
#kartAciklama { color: %soluk%; font-size: 11px; }
#baslikBuyuk { font-size: 24px; font-weight: 700; }
#kategori { border: 1px solid %cizgi%; border-radius: 14px; padding: 5px 14px; background: %kart%; }
#kategori:checked { background: %vurgu%; color: white; border-color: %vurgu%; }
#arkaSahne { background: %vurgu%; }
#arkaSahne QPushButton { color: white; background: transparent; border: none; text-align: left; padding: 7px 16px; font-size: 13px; }
#arkaSahne QPushButton:hover { background: rgba(255,255,255,40); }
#arkaSahne QPushButton:disabled { color: rgba(255,255,255,110); }
#bulCubugu { background: %serit%; border-bottom: 1px solid %cizgi%; }
QDockWidget::title { padding: 5px; background: %serit%; }
)";

struct Renkler {
    const char *vurgu, *cizgi, *serit, *soluk, *hover, *secili, *kart;
};

const Renkler ACIK{"#2b6fd6", "#d5d9df", "#f7f8fa", "#6b7480", "#e6eefb", "#d6e4fa", "#ffffff"};
const Renkler KOYU{"#2b6fd6", "#3b4250", "#262a31", "#9aa3ad", "#323a47", "#2c4466", "#2b3038"};

} // namespace

bool isDarkTheme() { return g_dark; }

void applyTheme(bool dark)
{
    g_dark = dark;
    setIconTheme(dark);
    qApp->setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette p;
    auto r = [&](QPalette::ColorRole rol, const char *renk) { p.setColor(rol, QColor(renk)); };
    if (dark) {
        r(QPalette::Window, "#202329"); r(QPalette::WindowText, "#e3e7ec"); r(QPalette::Base, "#1a1d22");
        r(QPalette::AlternateBase, "#252930"); r(QPalette::Text, "#e3e7ec"); r(QPalette::Button, "#2b3038");
        r(QPalette::ButtonText, "#e3e7ec"); r(QPalette::ToolTipBase, "#2b3038"); r(QPalette::ToolTipText, "#e3e7ec");
        r(QPalette::PlaceholderText, "#7d8590"); r(QPalette::Link, "#6ea8ff"); r(QPalette::Mid, "#3b4250");
    } else {
        r(QPalette::Window, "#eef0f3"); r(QPalette::WindowText, "#1d232b"); r(QPalette::Base, "#ffffff");
        r(QPalette::AlternateBase, "#f4f6f8"); r(QPalette::Text, "#1d232b"); r(QPalette::Button, "#f5f6f8");
        r(QPalette::ButtonText, "#1d232b"); r(QPalette::ToolTipBase, "#ffffff"); r(QPalette::ToolTipText, "#1d232b");
        r(QPalette::PlaceholderText, "#8a9099"); r(QPalette::Link, "#2b6fd6");
    }
    r(QPalette::Highlight, "#2b6fd6");
    r(QPalette::HighlightedText, "#ffffff");
    for (auto rol : {QPalette::ButtonText, QPalette::WindowText, QPalette::Text})
        p.setColor(QPalette::Disabled, rol, QColor("#8a9099"));
    qApp->setPalette(p);

    const Renkler &k = dark ? KOYU : ACIK;
    QString s = QString::fromUtf8(STIL);
    s.replace("%vurgu%", k.vurgu).replace("%cizgi%", k.cizgi).replace("%serit%", k.serit)
        .replace("%soluk%", k.soluk).replace("%hover%", k.hover).replace("%secili%", k.secili)
        .replace("%kart%", k.kart);
    qApp->setStyleSheet(s);
}

} // namespace pa::ui
