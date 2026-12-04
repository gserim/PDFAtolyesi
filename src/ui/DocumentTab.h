#pragma once
// Bir belge sekmesi: belge + görüntüleyici + arama + gezinme geçmişi.

#include <QWidget>
#include <functional>
#include <memory>

#include "core/Document.h"
#include "ui/PageView.h"

namespace pa::ui {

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

signals:
    void changed();                     // belge içeriği değişti
    void pageChanged(int page);
    void status(const QString &text, int timeoutMs);

private:
    void onRect(Tool tool, int page, QRectF rect);
    void onClick(int page, QPointF pos, Qt::KeyboardModifiers mods);

    std::unique_ptr<Document> m_doc;
    PageView *m_view;
    QString m_searchText;
    QList<SearchHit> m_hits;
    int m_hitIndex = -1;
    QList<int> m_back, m_forward;
    int m_lastPage = 0;
    Mode m_mode = Mode::Normal;
};

} // namespace pa::ui
