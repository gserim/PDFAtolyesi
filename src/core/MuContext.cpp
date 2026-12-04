#include "core/MuContext.h"

#include <mutex>

namespace pa {

namespace {

// MuPDF'in çok iş parçacıklı kullanımı için kilit tablosu.
std::mutex g_kilitler[FZ_LOCK_MAX];

void kilitle(void *, int i) { g_kilitler[i].lock(); }
void birak(void *, int i) { g_kilitler[i].unlock(); }

fz_locks_context g_kilit_baglami = {nullptr, kilitle, birak};

fz_context *olustur()
{
    fz_context *c = fz_new_context(nullptr, &g_kilit_baglami, 256 << 20);
    if (!c)
        throw MuError("MuPDF başlatılamadı (bellek yetersiz)");
    muCall(c, [&] { fz_register_document_handlers(c); });
    fz_set_warning_callback(c, nullptr, nullptr); // uyarıları sessiz tut
    return c;
}

} // namespace

fz_context *ctx()
{
    static fz_context *c = olustur();
    return c;
}

fz_context *cloneContext()
{
    return fz_clone_context(ctx());
}

} // namespace pa
