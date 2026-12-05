#include "core/Barcode.h"

#include <QGuiApplication>
#include <QPainter>
#include <algorithm>
#include <vector>

#include "core/MuContext.h"

namespace pa::barcode {

QString typeName(Type t)
{
    switch (t) {
    case Type::QR: return QStringLiteral("QR kod");
    case Type::Code128: return QStringLiteral("Code 128");
    case Type::Code39: return QStringLiteral("Code 39");
    case Type::EAN13: return QStringLiteral("EAN-13");
    }
    return {};
}

namespace {

// ============================================================ 1B kodlar

const char *kCode128[107] = {
    "212222", "222122", "222221", "121223", "121322", "131222", "122213", "122312", "132212", "221213", "221312", "231212",
    "112232", "122132", "122231", "113222", "123122", "123221", "223211", "221132", "221231", "213212", "223112", "312131",
    "311222", "321122", "321221", "312212", "322112", "322211", "212123", "212321", "232121", "111323", "131123", "131321",
    "112313", "132113", "132311", "211313", "231113", "231311", "112133", "112331", "132131", "113123", "113321", "133121",
    "313121", "211331", "231131", "213113", "213311", "213131", "311123", "311321", "331121", "312113", "312311", "332111",
    "314111", "221411", "431111", "111224", "111422", "121124", "121421", "141122", "141221", "112214", "112412", "122114",
    "122411", "142112", "142211", "241211", "221114", "413111", "241112", "134111", "111242", "121142", "121241", "114212",
    "124112", "124211", "411212", "421112", "421211", "212141", "214121", "412121", "111143", "111341", "131141", "114113",
    "114311", "411113", "411311", "113141", "114131", "311141", "411131", "211412", "211214", "211232", "2331112"};

const char *kCode39Karakter = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%*";
const char *kCode39[44] = {
    "nnnwwnwnn", "wnnwnnnnw", "nnwwnnnnw", "wnwwnnnnn", "nnnwwnnnw", "wnnwwnnnn", "nnwwwnnnn", "nnnwnnwnw", "wnnwnnwnn",
    "nnwwnnwnn", "wnnnnwnnw", "nnwnnwnnw", "wnwnnwnnn", "nnnnwwnnw", "wnnnwwnnn", "nnwnwwnnn", "nnnnnwwnw", "wnnnnwwnn",
    "nnwnnwwnn", "nnnnwwwnn", "wnnnnnnww", "nnwnnnnww", "wnwnnnnwn", "nnnnwnnww", "wnnnwnnwn", "nnwnwnnwn", "nnnnnnwww",
    "wnnnnnwwn", "nnwnnnwwn", "nnnnwnwwn", "wwnnnnnnw", "nwwnnnnnw", "wwwnnnnnn", "nwnnwnnnw", "wwnnwnnnn", "nwwnwnnnn",
    "nwnnnnwnw", "wwnnnnwnn", "nwwnnnwnn", "nwnwnwnnn", "nwnwnnnwn", "nwnnnwnwn", "nnnwnwnwn", "nwnnwnwnn"};

const char *kEanL[10] = {"0001101", "0011001", "0010011", "0111101", "0100011", "0110001", "0101111", "0111011", "0110111", "0001011"};
const char *kEanG[10] = {"0100111", "0110011", "0011011", "0100001", "0011101", "0111001", "0000101", "0010001", "0001001", "0010111"};
const char *kEanPariteler[10] = {"LLLLLL", "LLGLGG", "LLGGLG", "LLGGGL", "LGLLGG", "LGGLLG", "LGGGLL", "LGLGLG", "LGLGGL", "LGGLGL"};

// Çubuk/boşluk genişlikleri (modül) dizisi: ilki çubuk
std::vector<int> code128Genislik(const QString &metin)
{
    const QByteArray b = metin.toLatin1();
    std::vector<int> degerler;
    bool cAlt = b.size() >= 2 && b.size() % 2 == 0 && std::all_of(b.begin(), b.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
    if (cAlt) {
        degerler.push_back(105);
        for (int i = 0; i < b.size(); i += 2)
            degerler.push_back((b[i] - '0') * 10 + (b[i + 1] - '0'));
    } else {
        degerler.push_back(104);
        for (char ch : b)
            degerler.push_back(ch - 32);
    }
    long toplam = degerler[0];
    for (size_t i = 1; i < degerler.size(); ++i)
        toplam += long(degerler[i]) * long(i);
    degerler.push_back(int(toplam % 103));
    degerler.push_back(106);
    std::vector<int> w;
    for (int v : degerler)
        for (const char *p = kCode128[v]; *p; ++p)
            w.push_back(*p - '0');
    return w;
}

std::vector<int> code39Genislik(const QString &metin)
{
    const QString tam = QStringLiteral("*") + metin.toUpper() + QStringLiteral("*");
    std::vector<int> w;
    for (int i = 0; i < tam.size(); ++i) {
        const char *p = strchr(kCode39Karakter, tam[i].toLatin1());
        const int idx = int(p - kCode39Karakter);
        for (const char *d = kCode39[idx]; *d; ++d)
            w.push_back(*d == 'w' ? 3 : 1);
        if (i + 1 < tam.size())
            w.push_back(1);     // karakterler arası boşluk
    }
    return w;
}

QString ean13Tamamla(const QString &metin)
{
    QString m = metin;
    if (m.size() == 12) {
        int t = 0;
        for (int i = 0; i < 12; ++i)
            t += (m[i].digitValue()) * (i % 2 ? 3 : 1);
        m += QChar('0' + (10 - t % 10) % 10);
    }
    return m;
}

QString ean13Bitleri(const QString &m13)
{
    QString bits = QStringLiteral("101");
    const char *parite = kEanPariteler[m13[0].digitValue()];
    for (int i = 1; i <= 6; ++i)
        bits += QString::fromLatin1((parite[i - 1] == 'L' ? kEanL : kEanG)[m13[i].digitValue()]);
    bits += QStringLiteral("01010");
    for (int i = 7; i <= 12; ++i) {
        QString r = QString::fromLatin1(kEanL[m13[i].digitValue()]);
        for (QChar &ch : r)
            ch = ch == QLatin1Char('0') ? QLatin1Char('1') : QLatin1Char('0');
        bits += r;
    }
    bits += QStringLiteral("101");
    return bits;
}

// ============================================================ QR (ISO 18004, bayt kipi)

const int kEccBlokBasina[4][41] = {
    {-1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
    {-1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {-1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30}};
const int kBlokSayisi[4][41] = {
    {-1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
    {-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
    {-1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
    {-1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81}};

int formatBiti(QrLevel l)
{
    switch (l) { case QrLevel::Low: return 1; case QrLevel::Medium: return 0; case QrLevel::Quartile: return 3; default: return 2; }
}

int hamModulSayisi(int v)
{
    int r = (16 * v + 128) * v + 64;
    if (v >= 2) {
        const int n = v / 7 + 2;
        r -= (25 * n - 10) * n - 55;
        if (v >= 7)
            r -= 36;
    }
    return r;
}

int veriKodSayisi(int v, QrLevel l)
{
    const int e = int(l);
    return hamModulSayisi(v) / 8 - kEccBlokBasina[e][v] * kBlokSayisi[e][v];
}

bool bit(long x, int i) { return ((x >> i) & 1) != 0; }

// GF(256) Reed-Solomon
std::vector<uint8_t> rsBolen(int derece)
{
    std::vector<uint8_t> r(size_t(derece), 0);
    r[size_t(derece) - 1] = 1;
    uint8_t kok = 1;
    for (int i = 0; i < derece; ++i) {
        for (size_t j = 0; j < r.size(); ++j) {
            // r[j] = r[j] * kok (GF)
            int a = r[j], b = kok, z = 0;
            for (int k = 7; k >= 0; --k) {
                z = (z << 1) ^ ((z >> 7) * 0x11D);
                z ^= ((b >> k) & 1) * a;
            }
            r[j] = uint8_t(z);
            if (j + 1 < r.size())
                r[j] ^= r[j + 1];
        }
        int a = kok, b = 2, z = 0;
        for (int k = 7; k >= 0; --k) {
            z = (z << 1) ^ ((z >> 7) * 0x11D);
            z ^= ((b >> k) & 1) * a;
        }
        kok = uint8_t(z);
    }
    return r;
}

std::vector<uint8_t> rsKalan(const std::vector<uint8_t> &veri, const std::vector<uint8_t> &bolen)
{
    std::vector<uint8_t> r(bolen.size(), 0);
    for (uint8_t bayt : veri) {
        const uint8_t f = bayt ^ r.front();
        r.erase(r.begin());
        r.push_back(0);
        for (size_t i = 0; i < r.size(); ++i) {
            int a = bolen[i], b = f, z = 0;
            for (int k = 7; k >= 0; --k) {
                z = (z << 1) ^ ((z >> 7) * 0x11D);
                z ^= ((b >> k) & 1) * a;
            }
            r[i] ^= uint8_t(z);
        }
    }
    return r;
}

struct Qr {
    int ver = 1, size = 21;
    std::vector<std::vector<bool>> m, fn;

    void fnSet(int x, int y, bool k)
    {
        m[size_t(y)][size_t(x)] = k;
        fn[size_t(y)][size_t(x)] = true;
    }
    void bul(int x, int y)
    {
        for (int dy = -4; dy <= 4; ++dy)
            for (int dx = -4; dx <= 4; ++dx) {
                const int d = std::max(std::abs(dx), std::abs(dy));
                const int xx = x + dx, yy = y + dy;
                if (xx >= 0 && xx < size && yy >= 0 && yy < size)
                    fnSet(xx, yy, d != 2 && d != 4);
            }
    }
    void hiza(int x, int y)
    {
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
                fnSet(x + dx, y + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
    }
    std::vector<int> hizaKonumlari() const
    {
        if (ver == 1)
            return {};
        const int n = ver / 7 + 2;
        const int adim = (ver == 32) ? 26 : (ver * 4 + n * 2 + 1) / (n * 2 - 2) * 2;
        std::vector<int> r{6};
        for (int pos = size - 7; int(r.size()) < n; pos -= adim)
            r.insert(r.begin() + 1, pos);
        return r;
    }
    void islevDesenleri()
    {
        for (int i = 0; i < size; ++i) {
            fnSet(6, i, i % 2 == 0);
            fnSet(i, 6, i % 2 == 0);
        }
        bul(3, 3);
        bul(size - 4, 3);
        bul(3, size - 4);
        const std::vector<int> a = hizaKonumlari();
        const int n = int(a.size());
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
                if (!((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)))
                    hiza(a[size_t(i)], a[size_t(j)]);
        formatCiz(QrLevel::Low, 0);     // alanı ayır
        if (ver >= 7) {
            int rem = ver;
            for (int i = 0; i < 12; ++i)
                rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
            const long bits = (long(ver) << 12) | rem;
            for (int i = 0; i < 18; ++i) {
                const bool b = bit(bits, i);
                const int x = size - 11 + i % 3, y = i / 3;
                fnSet(x, y, b);
                fnSet(y, x, b);
            }
        }
    }
    void formatCiz(QrLevel l, int mask)
    {
        const int veri = formatBiti(l) << 3 | mask;
        int rem = veri;
        for (int i = 0; i < 10; ++i)
            rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        const int bits = (veri << 10 | rem) ^ 0x5412;
        for (int i = 0; i <= 5; ++i) fnSet(8, i, bit(bits, i));
        fnSet(8, 7, bit(bits, 6));
        fnSet(8, 8, bit(bits, 7));
        fnSet(7, 8, bit(bits, 8));
        for (int i = 9; i < 15; ++i) fnSet(14 - i, 8, bit(bits, i));
        for (int i = 0; i < 8; ++i) fnSet(size - 1 - i, 8, bit(bits, i));
        for (int i = 8; i < 15; ++i) fnSet(8, size - 15 + i, bit(bits, i));
        fnSet(8, size - 8, true);
    }
    void veriYerlestir(const std::vector<uint8_t> &veri)
    {
        size_t i = 0;
        for (int sag = size - 1; sag >= 1; sag -= 2) {
            if (sag == 6)
                sag = 5;
            for (int dikey = 0; dikey < size; ++dikey)
                for (int j = 0; j < 2; ++j) {
                    const int x = sag - j;
                    const bool yukari = ((sag + 1) & 2) == 0;
                    const int y = yukari ? size - 1 - dikey : dikey;
                    if (!fn[size_t(y)][size_t(x)] && i < veri.size() * 8) {
                        m[size_t(y)][size_t(x)] = bit(veri[i >> 3], 7 - int(i & 7));
                        ++i;
                    }
                }
        }
    }
    void maske(int k)
    {
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                bool ters = false;
                switch (k) {
                case 0: ters = (x + y) % 2 == 0; break;
                case 1: ters = y % 2 == 0; break;
                case 2: ters = x % 3 == 0; break;
                case 3: ters = (x + y) % 3 == 0; break;
                case 4: ters = (x / 3 + y / 2) % 2 == 0; break;
                case 5: ters = x * y % 2 + x * y % 3 == 0; break;
                case 6: ters = (x * y % 2 + x * y % 3) % 2 == 0; break;
                default: ters = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
                }
                if (ters && !fn[size_t(y)][size_t(x)])
                    m[size_t(y)][size_t(x)] = !m[size_t(y)][size_t(x)];
            }
    }
    long ceza() const
    {
        long r = 0;
        for (int pass = 0; pass < 2; ++pass)
            for (int a = 0; a < size; ++a) {
                int seri = 1;
                for (int b = 1; b <= size; ++b) {
                    const bool prev = pass ? m[size_t(b - 1)][size_t(a)] : m[size_t(a)][size_t(b - 1)];
                    const bool cur = b < size ? (pass ? m[size_t(b)][size_t(a)] : m[size_t(a)][size_t(b)]) : !prev;
                    if (b < size && cur == prev) {
                        ++seri;
                    } else {
                        if (seri >= 5)
                            r += 3 + (seri - 5);
                        seri = 1;
                    }
                }
                // 1:1:3:1:1 deseni
                for (int b = 0; b + 7 <= size; ++b) {
                    auto g = [&](int k) { return pass ? m[size_t(b + k)][size_t(a)] : m[size_t(a)][size_t(b + k)]; };
                    if (g(0) && !g(1) && g(2) && g(3) && g(4) && !g(5) && g(6)) {
                        bool onceBos = b >= 4, sonraBos = b + 7 + 4 <= size;
                        for (int k = 1; k <= 4; ++k) {
                            if (b - k >= 0) onceBos = onceBos && !(pass ? m[size_t(b - k)][size_t(a)] : m[size_t(a)][size_t(b - k)]);
                            if (b + 6 + k < size) sonraBos = sonraBos && !(pass ? m[size_t(b + 6 + k)][size_t(a)] : m[size_t(a)][size_t(b + 6 + k)]);
                        }
                        if (onceBos || sonraBos)
                            r += 40;
                    }
                }
            }
        for (int y = 0; y + 1 < size; ++y)
            for (int x = 0; x + 1 < size; ++x) {
                const bool c = m[size_t(y)][size_t(x)];
                if (c == m[size_t(y)][size_t(x + 1)] && c == m[size_t(y + 1)][size_t(x)] && c == m[size_t(y + 1)][size_t(x + 1)])
                    r += 3;
            }
        long koyu = 0;
        for (auto &s : m)
            for (bool b : s)
                koyu += b;
        const long toplam = long(size) * size;
        const long k = (std::labs(koyu * 20 - toplam * 10) + toplam - 1) / toplam - 1;
        r += k * 10;
        return r;
    }
};

Qr qrUret(const QByteArray &veri, QrLevel l)
{
    int ver = 0;
    for (int v = 1; v <= 40; ++v) {
        const int cc = v < 10 ? 8 : 16;
        if ((4 + cc + 8 * veri.size() + 7) / 8 <= veriKodSayisi(v, l)) {
            ver = v;
            break;
        }
    }
    if (!ver)
        throw MuError("Metin QR koduna sığmayacak kadar uzun.");
    std::vector<bool> bits;
    auto ekle = [&](unsigned val, int n) {
        for (int i = n - 1; i >= 0; --i)
            bits.push_back(((val >> i) & 1) != 0);
    };
    ekle(4, 4);
    ekle(unsigned(veri.size()), ver < 10 ? 8 : 16);
    for (char c : veri)
        ekle(uint8_t(c), 8);
    const size_t kapasite = size_t(veriKodSayisi(ver, l)) * 8;
    ekle(0, int(std::min<size_t>(4, kapasite - bits.size())));
    ekle(0, int((8 - bits.size() % 8) % 8));
    for (uint8_t pad = 0xEC; bits.size() < kapasite; pad ^= 0xEC ^ 0x11)
        ekle(pad, 8);
    std::vector<uint8_t> kod(bits.size() / 8, 0);
    for (size_t i = 0; i < bits.size(); ++i)
        kod[i >> 3] |= uint8_t(bits[i] << (7 - (i & 7)));

    // bloklara ayır, ECC ekle, araya karıştır
    const int e = int(l);
    const int nb = kBlokSayisi[e][ver], eccLen = kEccBlokBasina[e][ver];
    const int ham = hamModulSayisi(ver) / 8;
    const int kisa = nb - ham % nb, kisaUz = ham / nb;
    std::vector<std::vector<uint8_t>> bloklar;
    const std::vector<uint8_t> bolen = rsBolen(eccLen);
    for (int i = 0, k = 0; i < nb; ++i) {
        const int uz = kisaUz - eccLen + (i < kisa ? 0 : 1);
        std::vector<uint8_t> d(kod.begin() + k, kod.begin() + k + uz);
        k += uz;
        const std::vector<uint8_t> ecc = rsKalan(d, bolen);
        if (i < kisa)
            d.push_back(0);
        d.insert(d.end(), ecc.begin(), ecc.end());
        bloklar.push_back(d);
    }
    std::vector<uint8_t> sonuc;
    for (size_t i = 0; i < bloklar[0].size(); ++i)
        for (size_t j = 0; j < bloklar.size(); ++j)
            if (i != size_t(kisaUz - eccLen) || int(j) >= kisa)
                sonuc.push_back(bloklar[j][i]);

    Qr q;
    q.ver = ver;
    q.size = ver * 4 + 17;
    q.m.assign(size_t(q.size), std::vector<bool>(size_t(q.size), false));
    q.fn = q.m;
    q.islevDesenleri();
    q.veriYerlestir(sonuc);
    int enIyi = 0;
    long enAz = -1;
    for (int k = 0; k < 8; ++k) {
        q.maske(k);
        q.formatCiz(l, k);
        const long c = q.ceza();
        if (enAz < 0 || c < enAz) {
            enAz = c;
            enIyi = k;
        }
        q.maske(k);   // geri al
    }
    q.maske(enIyi);
    q.formatCiz(l, enIyi);
    return q;
}

} // namespace

bool valid(Type t, const QString &text, QString *error)
{
    auto hata = [&](const QString &s) {
        if (error)
            *error = s;
        return false;
    };
    if (text.isEmpty())
        return hata(QStringLiteral("Metin boş."));
    switch (t) {
    case Type::QR:
        if (text.toUtf8().size() > 2900)
            return hata(QStringLiteral("Metin çok uzun (en fazla yaklaşık 2900 bayt)."));
        return true;
    case Type::Code128:
        for (QChar c : text)
            if (c.unicode() < 32 || c.unicode() > 126)
                return hata(QStringLiteral("Code 128 yalnızca ASCII yazdırılabilir karakterleri destekler (Türkçe karakterler için QR kod kullanın)."));
        return true;
    case Type::Code39:
        for (QChar c : text.toUpper())
            if (c.unicode() > 127 || c == QLatin1Char('*') || !strchr(kCode39Karakter, c.toLatin1()))
                return hata(QStringLiteral("Code 39 yalnızca A-Z, 0-9 ve - . $ / + % boşluk karakterlerini destekler."));
        return true;
    case Type::EAN13: {
        if (text.size() != 12 && text.size() != 13)
            return hata(QStringLiteral("EAN-13 için 12 ya da 13 rakam girin."));
        for (QChar c : text)
            if (!c.isDigit() || c.unicode() > '9')
                return hata(QStringLiteral("EAN-13 yalnızca rakam içerir."));
        if (text.size() == 13 && ean13Tamamla(text.left(12)) != text)
            return hata(QStringLiteral("Kontrol hanesi yanlış (doğrusu %1).").arg(ean13Tamamla(text.left(12)).right(1)));
        return true;
    }
    }
    return false;
}

QList<QList<bool>> qrModules(const QString &text, QrLevel level, int *version)
{
    const Qr q = qrUret(text.toUtf8(), level);
    if (version)
        *version = q.ver;
    QList<QList<bool>> r;
    for (auto &satir : q.m) {
        QList<bool> s;
        for (bool b : satir)
            s.append(b);
        r.append(s);
    }
    return r;
}

QImage render(Type t, const QString &text, int scale, QrLevel level, int height, bool humanReadable)
{
    QString hata;
    if (!valid(t, text, &hata))
        throw MuError(hata.toStdString());
    scale = std::max(1, scale);
    if (t == Type::QR) {
        const Qr q = qrUret(text.toUtf8(), level);
        const int kenar = 4;
        QImage img(QSize((q.size + 2 * kenar) * scale, (q.size + 2 * kenar) * scale), QImage::Format_RGB32);
        img.fill(Qt::white);
        for (int y = 0; y < q.size; ++y)
            for (int x = 0; x < q.size; ++x)
                if (q.m[size_t(y)][size_t(x)])
                    for (int dy = 0; dy < scale; ++dy) {
                        QRgb *p = reinterpret_cast<QRgb *>(img.scanLine((y + kenar) * scale + dy));
                        for (int dx = 0; dx < scale; ++dx)
                            p[(x + kenar) * scale + dx] = qRgb(0, 0, 0);
                    }
        return img;
    }
    // 1B kodlar: çubuk (ilk), boşluk, çubuk...
    std::vector<int> w;
    QString etiket = text;
    if (t == Type::Code128) {
        w = code128Genislik(text);
    } else if (t == Type::Code39) {
        w = code39Genislik(text);
        etiket = QStringLiteral("*%1*").arg(text.toUpper());
    } else {
        const QString m13 = ean13Tamamla(text);
        const QString bits = ean13Bitleri(m13);
        etiket = m13;
        // bit dizisini genişliklere çevir (ilk bit her zaman çubuk: 1)
        int i = 0;
        while (i < bits.size()) {
            int j = i;
            while (j < bits.size() && bits[j] == bits[i])
                ++j;
            w.push_back(j - i);
            i = j;
        }
    }
    const int sessiz = 10;
    int modul = 0;
    for (int g : w)
        modul += g;
    const int yuk = height > 0 ? height : std::max(40 * scale, modul * scale / 4);
    const int yazi = (humanReadable && QGuiApplication::instance()) ? 14 + 2 * scale : 0;
    QImage img(QSize((modul + 2 * sessiz) * scale, yuk + yazi + 4 * scale), QImage::Format_RGB32);
    img.fill(Qt::white);
    int x = sessiz * scale;
    bool cubuk = true;
    for (int g : w) {
        if (cubuk)
            for (int dy = 0; dy < yuk; ++dy) {
                QRgb *p = reinterpret_cast<QRgb *>(img.scanLine(2 * scale + dy));
                for (int dx = 0; dx < g * scale; ++dx)
                    p[x + dx] = qRgb(0, 0, 0);
            }
        x += g * scale;
        cubuk = !cubuk;
    }
    if (yazi) {
        QPainter p(&img);
        QFont f(QStringLiteral("Sans"));
        f.setPixelSize(10 + scale * 2);
        p.setFont(f);
        p.drawText(QRect(0, 2 * scale + yuk, img.width(), yazi + 2 * scale), Qt::AlignCenter, etiket);
    }
    return img;
}

} // namespace pa::barcode
