#pragma once
// Bir belge sekmesi: belge + görüntüleyici + arama + gezinme geçmişi.

#include <QWidget>
#include <functional>
#include <memory>

#include "core/Annotations.h"
#include "core/Document.h"
#include "ui/PageView.h"

namespace pa::ui {

// Yorum (açıklama) araçları. Her biri görüntüleyicide bir fare hareketi türüne karşılık gelir.
enum class AnnotTool {
    None,
    Note, Typewriter, TextBox, Callout, FileAttach,
    Highlight, AreaHighlight, FreeHighlight, Underline, StrikeOut, Squiggly, Replace, Caret,
    Line, Arrow, Rectangle, Ellipse, Polygon, Polyline, Cloud,
    Stamp, Signature, Pen, Eraser,
    Distance, Perimeter, Area,
    Link
};

class DocumentTab : public QWidget {
    Q_OBJECT
public:
    explicit DocumentTab(QWidget *parent = nullptr);

    // Parola gerekiyorsa sorar. Başarısızsa false.
    bool open(const QString &path);
    void createNew(int pages, QSizeF size);
    void openBuffer(const QByteArray &data, const QString &name, bool asNew);

    Document &doc() { return *m_doc; }
    const Document &doc() const { return *m_doc; }
    PageView *view() const { return m_view; }
    QString title() const;
    QString suggestedName() const;

    // Belge işlemini hata denetimiyle çalıştırır ve görünümü yeniler.
    bool run(const std::function<void()> &fn, const QString &okMessage = {});
    void refresh();

    // arama
    void find(const QString &text, bool backward);
    void clearFind();

    // gezinme
    int currentPage() const { return m_view->currentPage(); }
    void goTo(int page, QPointF pos = QPointF(-1, -1), bool record = true);
    void historyBack();
    void historyForward();

    // seçili sayfalar (küçük resim panelinden)
    std::function<QList<int>()> selectedPages;

    enum class Mode { Normal, BookmarkFromText };
    void setMode(Mode m) { m_mode = m; }

    // ---- yorum araçları ----
    void setAnnotTool(AnnotTool t);
    AnnotTool annotTool() const { return m_annotTool; }
    std::function<AnnotStyle(AnnotTool)> styleFor;          // araç biçimi (MainWindow sağlar)
    std::function<MeasureScale()> measureScale;
    std::function<QImage(QString *name)> currentStamp;      // seçili damga resmi ve adı
    std::function<QImage()> currentSignature;                // boşsa iptal

    // seçili yorum
    int selectedAnnotPage() const { return m_view->selectedPage(); }
    int selectedAnnot() const { return m_view->selectedId(); }
    void selectAnnot(int page, int id);                      // sayfaya gider ve seçer
    void editAnnot(int page, int id);                        // özellikler diyaloğu
    void deleteSelectedAnnot();
    void saveAttachment(int page, int id);
    void stepAnnot(int delta);                               // önceki / sonraki yorum
    // Kalem vb. ile yeni oluşturulan son yorum (testler ve "biçimi uygula" için)
    int lastCreatedPage() const { return m_lastPage2; }
    int lastCreatedId() const { return m_lastId; }

signals:
    void changed();                     // belge içeriği değişti
    void pageChanged(int page);
    void status(const QString &text, int timeoutMs);
    void annotSelectionChanged(int page, int id);
    void escapePressed();

private:
    void onRect(Tool tool, int page, QRectF rect);
    void onClick(int page, QPointF pos, Qt::KeyboardModifiers mods);
    void onTextSelected(int page, QPointF a, QPointF b);
    void onLine(int page, QPointF a, QPointF b);
    void onFreehand(int page, const QList<QPointF> &pts);
    void onPoly(int page, const QList<QPointF> &pts);
    void onContextMenu(int page, QPointF pos, QPoint global);
    AnnotStyle style(AnnotTool t) const;
    void created(int page, int id, const QString &message = {});
    QRectF fitOnPage(int page, QRectF r) const;
    void placeImage(int page, QRectF area, bool clicked);
    void typeText(int page, QRectF box, bool border, bool clicked);

    std::unique_ptr<Document> m_doc;
    PageView *m_view;
    QString m_searchText;
    QList<SearchHit> m_hits;
    int m_hitIndex = -1;
    QList<int> m_back, m_forward;
    int m_lastPage = 0;
    Mode m_mode = Mode::Normal;
    AnnotTool m_annotTool = AnnotTool::None;
    int m_lastPage2 = -1, m_lastId = 0;
};

} // namespace pa::ui
