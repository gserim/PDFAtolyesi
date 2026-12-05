#pragma once
// MuPDF bağlamı ve hata yönetimi.
//
// MuPDF hataları setjmp/longjmp ile bildirir (fz_try / fz_catch). Bu dosyadaki
// muCall() yardımcısı bir MuPDF çağrı bloğunu güvenle çalıştırır ve hatayı C++
// istisnasına (MuError) çevirir. ÖNEMLİ: muCall'a verilen lambda içinde yıkıcısı
// olan C++ nesneleri (QString, std::vector...) OLUŞTURULMAMALIDIR; longjmp onları
// atlar. Sonuçları dışarıdaki değişkenlere yazın.

#include <stdexcept>
#include <string>

extern "C" {
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
}

namespace pa {

class MuError : public std::runtime_error {
public:
    explicit MuError(const std::string &msg) : std::runtime_error(msg) {}
};

// Ana iş parçacığının MuPDF bağlamı (ilk çağrıda oluşturulur).
fz_context *ctx();

// Başka iş parçacığında kullanmak için klon bağlam (kilitler paylaşılır).
fz_context *cloneContext();

template <class F>
void muCall(fz_context *c, F &&f)
{
    volatile bool hata = false;
    char mesaj[512] = {0};
    fz_try(c) {
        f();
    }
    fz_catch(c) {
        hata = true;
        fz_strlcpy(mesaj, fz_caught_message(c), sizeof mesaj);
    }
    if (hata)
        throw MuError(mesaj);
}

template <class F>
void muCall(F &&f) { muCall(ctx(), std::forward<F>(f)); }

} // namespace pa
