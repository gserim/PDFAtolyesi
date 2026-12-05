#pragma once
// OOXML (docx/xlsx/pptx) paketleri için basit zip yazıcı (MuPDF zip yazıcısı üzerinde)
#include <QDir>
#include <QFile>
#include <QString>

#include "core/MuContext.h"

namespace pa {

class ZipWriter {
public:
    explicit ZipWriter(const QString &yol)
    {
        m_yol = yol + QStringLiteral(".yaziliyor");
        const QByteArray y = m_yol.toUtf8();
        muCall([&] { m_z = fz_new_zip_writer(ctx(), y.constData()); });
    }
    ~ZipWriter()
    {
        if (m_z)
            fz_drop_zip_writer(ctx(), m_z);
        if (!m_bitti)
            QFile::remove(m_yol);
    }
    ZipWriter(const ZipWriter &) = delete;
    ZipWriter &operator=(const ZipWriter &) = delete;

    void ekle(const QString &ad, const QByteArray &veri, bool sikistir = true)
    {
        const QByteArray a = ad.toUtf8();
        fz_buffer *b = nullptr;
        try {
            muCall([&] {
                b = fz_new_buffer_from_copied_data(ctx(), reinterpret_cast<const unsigned char *>(veri.constData()), size_t(veri.size()));
                fz_write_zip_entry(ctx(), m_z, a.constData(), b, sikistir ? 1 : 0);
            });
        } catch (...) {
            fz_drop_buffer(ctx(), b);
            throw;
        }
        fz_drop_buffer(ctx(), b);
    }
    void ekle(const QString &ad, const QString &metin, bool sikistir = true) { ekle(ad, metin.toUtf8(), sikistir); }

    void kapat(const QString &hedef)
    {
        muCall([&] { fz_close_zip_writer(ctx(), m_z); });
        fz_drop_zip_writer(ctx(), m_z);
        m_z = nullptr;
        QFile::remove(hedef);
        if (!QFile::rename(m_yol, hedef))
            throw MuError(("Dosya yazılamadı: " + QDir::toNativeSeparators(hedef)).toStdString());
        m_bitti = true;
    }

private:
    fz_zip_writer *m_z = nullptr;
    QString m_yol;
    bool m_bitti = false;
};

} // namespace pa
