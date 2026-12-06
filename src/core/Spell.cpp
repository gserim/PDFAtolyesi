#include "core/Spell.h"

#include <QLocale>
#include <QRegularExpression>

#include "core/Annotations.h"
#include "core/Document.h"
#include "core/Forms.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <spellcheck.h>
#endif

namespace pa::spell {

namespace {

class ListChecker : public Checker {
public:
    explicit ListChecker(const QSet<QString> &w)
    {
        for (const QString &s : w)
            m_words.insert(norm(s));
    }
    QList<Miss> check(const QString &text) override
    {
        QList<Miss> r;
        static const QRegularExpression re(QStringLiteral("[\\p{L}][\\p{L}'’]*"));
        auto it = re.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString w = norm(m.captured());
            if (!m_words.contains(w) && !m_ignored.contains(w))
                r.append({int(m.capturedStart()), int(m.capturedLength())});
        }
        return r;
    }
    QStringList suggest(const QString &word) override
    {
        // Düzenleme uzaklığı <= 2 olan en yakın sözcükler
        const QString w = norm(word);
        QList<QPair<int, QString>> adaylar;
        for (const QString &s : m_words) {
            const int d = uzaklik(w, s);
            if (d <= 2)
                adaylar.append({d, s});
        }
        std::sort(adaylar.begin(), adaylar.end());
        QStringList r;
        for (const auto &a : adaylar.mid(0, 5))
            r << a.second;
        return r;
    }
    void ignore(const QString &word) override { m_ignored.insert(norm(word)); }
    void add(const QString &word) override { m_words.insert(norm(word)); }

private:
    static QString norm(const QString &s) { return QLocale(QStringLiteral("tr_TR")).toLower(s); }
    static int uzaklik(const QString &a, const QString &b)
    {
        QList<int> onceki(b.size() + 1), simdi(b.size() + 1);
        for (int j = 0; j <= b.size(); ++j) onceki[j] = j;
        for (int i = 1; i <= a.size(); ++i) {
            simdi[0] = i;
            for (int j = 1; j <= b.size(); ++j)
                simdi[j] = qMin(qMin(simdi[j - 1], onceki[j]) + 1, onceki[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1));
            std::swap(onceki, simdi);
        }
        return onceki[b.size()];
    }
    QSet<QString> m_words, m_ignored;
};

#ifdef _WIN32

struct ComBaslat {
    ComBaslat() { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); }
};

// spellcheck.h GUID'leri yalnızca bildirir; bağlayıcıda tanımsız kalmaması için burada ayrıca tanımlıyoruz.
static const GUID kSpellFactoryClsid = {0x7ab36653, 0x1796, 0x484b, {0xbd, 0xfa, 0xe7, 0x4f, 0x1d, 0xb7, 0xc1, 0xdc}};
static const GUID kSpellFactoryIid = {0x8e018a9d, 0x2415, 0x4677, {0xbf, 0x08, 0x79, 0x4e, 0xa6, 0x1f, 0x94, 0xbb}};

ISpellCheckerFactory *fabrika()
{
    static ComBaslat once;
    ISpellCheckerFactory *f = nullptr;
    if (FAILED(CoCreateInstance(kSpellFactoryClsid, nullptr, CLSCTX_INPROC_SERVER, kSpellFactoryIid,
                                reinterpret_cast<void **>(&f))))
        return nullptr;
    return f;
}

class WinChecker : public Checker {
public:
    explicit WinChecker(ISpellChecker *c) : m_c(c) {}
    ~WinChecker() override { m_c->Release(); }
    QList<Miss> check(const QString &text) override
    {
        QList<Miss> r;
        IEnumSpellingError *e = nullptr;
        if (FAILED(m_c->Check(reinterpret_cast<LPCWSTR>(text.utf16()), &e)) || !e)
            return r;
        ISpellingError *err = nullptr;
        while (e->Next(&err) == S_OK && err) {
            ULONG b = 0, l = 0;
            CORRECTIVE_ACTION ca = CORRECTIVE_ACTION_NONE;
            err->get_StartIndex(&b);
            err->get_Length(&l);
            err->get_CorrectiveAction(&ca);
            err->Release();
            if (ca != CORRECTIVE_ACTION_NONE || true)
                r.append({int(b), int(l)});
        }
        e->Release();
        return r;
    }
    QStringList suggest(const QString &word) override
    {
        QStringList r;
        IEnumString *e = nullptr;
        if (FAILED(m_c->Suggest(reinterpret_cast<LPCWSTR>(word.utf16()), &e)) || !e)
            return r;
        LPOLESTR s = nullptr;
        while (e->Next(1, &s, nullptr) == S_OK && s) {
            r << QString::fromWCharArray(s);
            CoTaskMemFree(s);
            if (r.size() >= 8)
                break;
        }
        e->Release();
        return r;
    }
    void ignore(const QString &word) override { m_c->Ignore(reinterpret_cast<LPCWSTR>(word.utf16())); }
    void add(const QString &word) override { m_c->Add(reinterpret_cast<LPCWSTR>(word.utf16())); }

private:
    ISpellChecker *m_c;
};

#endif

} // namespace

bool available()
{
#ifdef _WIN32
    if (ISpellCheckerFactory *f = fabrika()) {
        f->Release();
        return true;
    }
#endif
    return false;
}

QStringList languages()
{
    QStringList r;
#ifdef _WIN32
    if (ISpellCheckerFactory *f = fabrika()) {
        IEnumString *e = nullptr;
        if (SUCCEEDED(f->get_SupportedLanguages(&e)) && e) {
            LPOLESTR s = nullptr;
            while (e->Next(1, &s, nullptr) == S_OK && s) {
                r << QString::fromWCharArray(s);
                CoTaskMemFree(s);
            }
            e->Release();
        }
        f->Release();
    }
#endif
    return r;
}

std::unique_ptr<Checker> create(const QString &language)
{
#ifdef _WIN32
    if (ISpellCheckerFactory *f = fabrika()) {
        BOOL destek = FALSE;
        ISpellChecker *c = nullptr;
        std::unique_ptr<Checker> sonuc;
        if (SUCCEEDED(f->IsSupported(reinterpret_cast<LPCWSTR>(language.utf16()), &destek)) && destek &&
            SUCCEEDED(f->CreateSpellChecker(reinterpret_cast<LPCWSTR>(language.utf16()), &c)) && c)
            sonuc = std::make_unique<WinChecker>(c);
        f->Release();
        return sonuc;
    }
#else
    Q_UNUSED(language);
#endif
    return nullptr;
}

std::unique_ptr<Checker> createWordList(const QSet<QString> &words) { return std::make_unique<ListChecker>(words); }

QList<Issue> scanDocument(const Document &doc, Checker &checker, const QList<int> &pages)
{
    QList<Issue> r;
    auto uygun = [&](int p) { return pages.isEmpty() || pages.contains(p); };
    auto tara = [&](int page, int id, Where w, const QString &ad, const QString &metin) {
        if (metin.trimmed().isEmpty())
            return;
        for (const Miss &m : checker.check(metin)) {
            Issue i;
            i.page = page; i.id = id; i.where = w; i.name = ad; i.text = metin;
            i.start = m.start; i.length = m.length;
            r.append(i);
        }
    };
    for (const auto &a : annots::listAll(doc))
        if (uygun(a.page) && a.subtype != QLatin1String("Widget"))
            tara(a.page, a.id, Where::Annotation, a.subtype, a.contents);
    for (const auto &f : forms::listAll(doc))
        if ((f.type == forms::FieldType::Text) && !f.password && uygun(f.page))
            tara(f.page, f.id, Where::Field, f.name, f.value);
    return r;
}

void replaceWord(Document &doc, const Issue &issue, const QString &replacement)
{
    QString yeni = issue.text;
    yeni.replace(issue.start, issue.length, replacement);
    if (issue.where == Where::Field) {
        forms::setValue(doc, issue.page, issue.id, yeni);
    } else {
        AnnotInfo a;
        if (!annots::find(doc, issue.page, issue.id, a))
            throw MuError("Açıklama bulunamadı.");
        a.contents = yeni;
        annots::setProperties(doc, issue.page, issue.id, a);
    }
}

} // namespace pa::spell
