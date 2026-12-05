#pragma once
// Küçük, bağımlılıksız DER/BER çözümleyici ve üretici. Dijital imza modülünün platformdan
// bağımsız bölümleri (LTV, zaman damgası, OCSP isteği, doğrulama raporu) bunu kullanır.
// Yalnızca ihtiyaç duyulan yapıları tanır: X.509 sertifika, CMS SignedData, TSTInfo, OCSP, CRL.

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <functional>

namespace pa::der {

struct Node {
    int tag = -1;
    qsizetype hdr = 0, len = 0, total = 0;
    const uchar *p = nullptr;
    bool ok() const { return tag >= 0; }
    bool constructed() const { return tag & 0x20; }
    const uchar *val() const { return p + hdr; }
    QByteArray raw() const { return QByteArray(reinterpret_cast<const char *>(p), total); }
    QByteArray value() const { return QByteArray(reinterpret_cast<const char *>(p + hdr), len); }
};

inline Node parse(const uchar *p, qsizetype n)
{
    Node r;
    if (n < 2)
        return r;
    const int tag = p[0];
    if ((tag & 0x1f) == 0x1f)
        return r;
    qsizetype hdr = 2, len = 0;
    if (p[1] < 0x80) {
        len = p[1];
    } else if (p[1] == 0x80) { // belirsiz uzunluk (BER)
        if (!(tag & 0x20))
            return r;
        qsizetype pos = 2;
        for (;;) {
            if (pos + 2 > n)
                return r;
            if (p[pos] == 0 && p[pos + 1] == 0)
                break;
            const Node c = parse(p + pos, n - pos);
            if (!c.ok())
                return r;
            pos += c.total;
        }
        r.tag = tag;
        r.hdr = 2;
        r.len = pos - 2;
        r.p = p;
        r.total = pos + 2;
        return r;
    } else {
        const int k = p[1] & 0x7f;
        if (k > 4 || 2 + k > n)
            return r;
        for (int i = 0; i < k; ++i)
            len = (len << 8) | p[2 + i];
        hdr = 2 + k;
    }
    if (len < 0 || hdr + len > n)
        return r;
    r.tag = tag;
    r.hdr = hdr;
    r.len = len;
    r.p = p;
    r.total = hdr + len;
    return r;
}

inline Node parse(const QByteArray &b) { return parse(reinterpret_cast<const uchar *>(b.constData()), b.size()); }

inline QList<Node> kids(const Node &n)
{
    QList<Node> l;
    if (!n.ok() || !n.constructed())
        return l;
    qsizetype pos = 0;
    while (pos < n.len) {
        if (n.val()[pos] == 0 && pos + 1 < n.len && n.val()[pos + 1] == 0 && n.len - pos == 2)
            break;
        const Node c = parse(n.val() + pos, n.len - pos);
        if (!c.ok())
            break;
        l.append(c);
        pos += c.total;
    }
    return l;
}

// OCTET STRING içeriği (BER'deki parçalı biçim dahil)
inline QByteArray octets(const Node &n)
{
    if (!n.ok())
        return {};
    if (!n.constructed())
        return n.value();
    QByteArray b;
    for (const Node &c : kids(n))
        b += octets(c);
    return b;
}

inline QString oidText(const Node &n)
{
    if (!n.ok() || n.tag != 0x06 || n.len < 1)
        return {};
    QString s;
    quint64 v = 0;
    bool ilk = true;
    for (qsizetype i = 0; i < n.len; ++i) {
        v = (v << 7) | (n.val()[i] & 0x7f);
        if (!(n.val()[i] & 0x80)) {
            if (ilk) {
                const quint64 a = v < 80 ? v / 40 : 2;
                s = QString::number(a) + QLatin1Char('.') + QString::number(v - a * 40);
                ilk = false;
            } else {
                s += QLatin1Char('.') + QString::number(v);
            }
            v = 0;
        }
    }
    return s;
}

inline QDateTime timeValue(const Node &n)
{
    if (!n.ok() || (n.tag != 0x17 && n.tag != 0x18))
        return {};
    const QString s = QString::fromLatin1(n.value());
    QString d = s;
    if (n.tag == 0x17) {
        if (d.size() < 12)
            return {};
        const int yy = d.left(2).toInt();
        d = QString::number(yy >= 50 ? 1900 + yy : 2000 + yy) + d.mid(2);
    }
    if (d.size() < 14)
        return {};
    const QDate dt(d.mid(0, 4).toInt(), d.mid(4, 2).toInt(), d.mid(6, 2).toInt());
    const QTime tm(d.mid(8, 2).toInt(), d.mid(10, 2).toInt(), d.mid(12, 2).toInt());
    if (!dt.isValid() || !tm.isValid())
        return {};
    return QDateTime(dt, tm, QTimeZone::UTC);
}

inline QString stringValue(const Node &n)
{
    if (!n.ok())
        return {};
    const QByteArray v = n.value();
    switch (n.tag) {
    case 0x0C: return QString::fromUtf8(v);
    case 0x1E: {
        QString s;
        for (qsizetype i = 0; i + 1 < v.size(); i += 2)
            s += QChar((uchar(v[i]) << 8) | uchar(v[i + 1]));
        return s;
    }
    default: return QString::fromLatin1(v);
    }
}

// ------------------------------------------------------------------ üretim

inline QByteArray tlv(int tag, const QByteArray &icerik)
{
    QByteArray r;
    r.append(char(tag));
    const qsizetype n = icerik.size();
    if (n < 0x80) {
        r.append(char(n));
    } else {
        QByteArray l;
        for (qsizetype k = n; k > 0; k >>= 8)
            l.prepend(char(k & 0xff));
        r.append(char(0x80 | l.size()));
        r += l;
    }
    return r + icerik;
}
inline QByteArray seq(const QByteArray &c) { return tlv(0x30, c); }
inline QByteArray nullv() { return QByteArray("\x05\x00", 2); }
inline QByteArray octetString(const QByteArray &c) { return tlv(0x04, c); }
inline QByteArray intValue(qint64 v)
{
    QByteArray b;
    quint64 u = quint64(v);
    do {
        b.prepend(char(u & 0xff));
        u >>= 8;
    } while (u);
    if (uchar(b[0]) & 0x80)
        b.prepend('\0');
    return tlv(0x02, b);
}
inline QByteArray oid(const char *text)
{
    const QStringList p = QString::fromLatin1(text).split(QLatin1Char('.'));
    QByteArray b;
    b.append(char(p[0].toInt() * 40 + p[1].toInt()));
    for (int i = 2; i < p.size(); ++i) {
        quint64 v = p[i].toULongLong();
        QByteArray t;
        t.prepend(char(v & 0x7f));
        v >>= 7;
        while (v) {
            t.prepend(char(0x80 | (v & 0x7f)));
            v >>= 7;
        }
        b += t;
    }
    return tlv(0x06, b);
}

inline QCryptographicHash::Algorithm hashFromOid(const QString &o, bool *ok = nullptr)
{
    if (ok)
        *ok = true;
    if (o == QLatin1String("1.3.14.3.2.26")) return QCryptographicHash::Sha1;
    if (o == QLatin1String("2.16.840.1.101.3.4.2.1")) return QCryptographicHash::Sha256;
    if (o == QLatin1String("2.16.840.1.101.3.4.2.2")) return QCryptographicHash::Sha384;
    if (o == QLatin1String("2.16.840.1.101.3.4.2.3")) return QCryptographicHash::Sha512;
    if (ok)
        *ok = false;
    return QCryptographicHash::Sha256;
}
inline QString hashName(const QString &o)
{
    if (o == QLatin1String("1.3.14.3.2.26")) return QStringLiteral("SHA-1");
    if (o == QLatin1String("2.16.840.1.101.3.4.2.1")) return QStringLiteral("SHA-256");
    if (o == QLatin1String("2.16.840.1.101.3.4.2.2")) return QStringLiteral("SHA-384");
    if (o == QLatin1String("2.16.840.1.101.3.4.2.3")) return QStringLiteral("SHA-512");
    if (o == QLatin1String("1.2.840.113549.2.5")) return QStringLiteral("MD5");
    return o;
}

// ------------------------------------------------------------------ X.509

struct Cert {
    QByteArray der, issuerRaw, subjectRaw, serialValue, keyBits;
    QString subjectCn, issuerCn, ocspUrl, caIssuersUrl;
    QStringList crlUrls;
    QDateTime from, to;
    bool selfSigned() const { return !subjectRaw.isEmpty() && issuerRaw == subjectRaw; }
    QByteArray sha1() const { return QCryptographicHash::hash(der, QCryptographicHash::Sha1); }
};

inline QString nameText(const Node &name, const QString &oidWanted)
{
    for (const Node &rdn : kids(name))
        for (const Node &atv : kids(rdn)) {
            const QList<Node> k = kids(atv);
            if (k.size() == 2 && oidText(k[0]) == oidWanted)
                return stringValue(k[1]);
        }
    return {};
}

inline void collectUris(const Node &n, QStringList &out)
{
    if (n.tag == 0x86 && !n.constructed()) {
        out << QString::fromLatin1(n.value());
        return;
    }
    for (const Node &c : kids(n))
        collectUris(c, out);
}

inline bool parseCert(const QByteArray &der, Cert &c)
{
    const Node root = parse(der);
    if (!root.ok() || root.tag != 0x30)
        return false;
    const QList<Node> rk = kids(root);
    if (rk.isEmpty())
        return false;
    const QList<Node> t = kids(rk[0]);
    int i = 0;
    if (i < t.size() && t[i].tag == 0xA0)
        ++i;
    if (t.size() < i + 6)
        return false;
    c = Cert();
    c.der = QByteArray(reinterpret_cast<const char *>(root.p), root.total);
    c.serialValue = t[i].value();
    c.issuerRaw = t[i + 2].raw();
    const QList<Node> val = kids(t[i + 3]);
    if (val.size() == 2) {
        c.from = timeValue(val[0]);
        c.to = timeValue(val[1]);
    }
    c.subjectRaw = t[i + 4].raw();
    c.subjectCn = nameText(t[i + 4], QStringLiteral("2.5.4.3"));
    if (c.subjectCn.isEmpty())
        c.subjectCn = nameText(t[i + 4], QStringLiteral("2.5.4.10"));
    c.issuerCn = nameText(t[i + 2], QStringLiteral("2.5.4.3"));
    if (c.issuerCn.isEmpty())
        c.issuerCn = nameText(t[i + 2], QStringLiteral("2.5.4.10"));
    const QList<Node> spki = kids(t[i + 5]);
    if (spki.size() == 2 && spki[1].tag == 0x03 && spki[1].len > 1)
        c.keyBits = QByteArray(reinterpret_cast<const char *>(spki[1].val() + 1), spki[1].len - 1);
    for (int j = i + 6; j < t.size(); ++j) {
        if (t[j].tag != 0xA3)
            continue;
        const QList<Node> exts = kids(t[j]).isEmpty() ? QList<Node>() : kids(kids(t[j]).first());
        for (const Node &e : exts) {
            const QList<Node> ek = kids(e);
            if (ek.size() < 2)
                continue;
            const QString o = oidText(ek[0]);
            const Node &deger = ek.last();
            if (deger.tag != 0x04)
                continue;
            const QByteArray icerik = deger.value();
            const Node ic = parse(icerik);
            if (o == QLatin1String("1.3.6.1.5.5.7.1.1")) { // AIA
                for (const Node &ad : kids(ic)) {
                    const QList<Node> ak = kids(ad);
                    if (ak.size() != 2 || ak[1].tag != 0x86)
                        continue;
                    const QString m = oidText(ak[0]);
                    if (m == QLatin1String("1.3.6.1.5.5.7.48.1") && c.ocspUrl.isEmpty())
                        c.ocspUrl = QString::fromLatin1(ak[1].value());
                    else if (m == QLatin1String("1.3.6.1.5.5.7.48.2") && c.caIssuersUrl.isEmpty())
                        c.caIssuersUrl = QString::fromLatin1(ak[1].value());
                }
            } else if (o == QLatin1String("2.5.29.31")) { // CRL dağıtım noktaları
                QStringList u;
                collectUris(ic, u);
                for (const QString &s : u)
                    if (s.startsWith(QLatin1String("http"), Qt::CaseInsensitive))
                        c.crlUrls << s;
            }
        }
    }
    return true;
}

// ------------------------------------------------------------------ CMS

struct Tst {
    QString hashOid;
    QByteArray hash;
    QDateTime time;
    bool ok = false;
};

inline Tst parseTst(const QByteArray &icerik)
{
    Tst r;
    const Node n = parse(icerik);
    const QList<Node> k = kids(n);
    // version, policy, messageImprint, serial, genTime
    if (!n.ok() || k.size() < 5)
        return r;
    const QList<Node> imp = kids(k[2]);
    if (imp.size() != 2)
        return r;
    const QList<Node> alg = kids(imp[0]);
    if (alg.isEmpty())
        return r;
    r.hashOid = oidText(alg[0]);
    r.hash = octets(imp[1]);
    r.time = timeValue(k[4]);
    r.ok = true;
    return r;
}

struct Cms {
    bool ok = false;
    QList<QByteArray> certs;          // iletideki sertifikalar (DER)
    QByteArray signerIssuer, signerSerial; // imzacı kimliği (issuerAndSerialNumber)
    QString digestOid, sigAlgOid;
    QString contentType;              // encapContentInfo türü
    QByteArray content;               // gömülü içerik (zaman damgası için TSTInfo)
    QByteArray timestampToken;        // imza zaman damgası (öznitelik), DER
    QByteArray signature;             // imza değeri (SignerInfo.signature)
    QDateTime signingTime;
};

inline Cms parseCms(const QByteArray &der)
{
    Cms r;
    const Node root = parse(der);
    if (!root.ok() || root.tag != 0x30)
        return r;
    const QList<Node> rk = kids(root);
    if (rk.size() < 2 || oidText(rk[0]) != QLatin1String("1.2.840.113549.1.7.2") || rk[1].tag != 0xA0)
        return r;
    const QList<Node> ak = kids(rk[1]);
    if (ak.isEmpty())
        return r;
    const QList<Node> sd = kids(ak[0]);
    if (sd.size() < 4)
        return r;
    const QList<Node> enc = kids(sd[2]);
    if (!enc.isEmpty())
        r.contentType = oidText(enc[0]);
    if (enc.size() > 1 && enc[1].tag == 0xA0) {
        const QList<Node> ek = kids(enc[1]);
        if (!ek.isEmpty())
            r.content = octets(ek[0]);
    }
    Node signerInfos;
    for (int i = 3; i < sd.size(); ++i) {
        if (sd[i].tag == 0xA0) {
            for (const Node &c : kids(sd[i]))
                if (c.tag == 0x30)
                    r.certs << c.raw();
        } else if (sd[i].tag == 0x31) {
            signerInfos = sd[i];
        }
    }
    const QList<Node> sis = kids(signerInfos);
    if (!sis.isEmpty()) {
        const QList<Node> si = kids(sis[0]);
        // version, sid, digestAlg, [0] signedAttrs, sigAlg, signature, [1] unsignedAttrs
        if (si.size() >= 5) {
            const QList<Node> sid = kids(si[1]);
            if (si[1].tag == 0x30 && sid.size() == 2) {
                r.signerIssuer = sid[0].raw();
                r.signerSerial = sid[1].value();
            }
            const QList<Node> da = kids(si[2]);
            if (!da.isEmpty())
                r.digestOid = oidText(da[0]);
            int j = 3;
            if (si[j].tag == 0xA0) {
                for (const Node &at : kids(si[j])) {
                    const QList<Node> av = kids(at);
                    if (av.size() == 2 && oidText(av[0]) == QLatin1String("1.2.840.113549.1.9.5")) {
                        const QList<Node> vv = kids(av[1]);
                        if (!vv.isEmpty())
                            r.signingTime = timeValue(vv[0]);
                    }
                }
                ++j;
            }
            if (j < si.size()) {
                const QList<Node> sa = kids(si[j]);
                if (!sa.isEmpty())
                    r.sigAlgOid = oidText(sa[0]);
                if (j + 1 < si.size() && si[j + 1].tag == 0x04)
                    r.signature = octets(si[j + 1]);
            }
            for (; j < si.size(); ++j) {
                if (si[j].tag != 0xA1)
                    continue;
                for (const Node &at : kids(si[j])) {
                    const QList<Node> av = kids(at);
                    if (av.size() == 2 && oidText(av[0]) == QLatin1String("1.2.840.113549.1.9.16.2.14")) {
                        const QList<Node> vv = kids(av[1]);
                        if (!vv.isEmpty())
                            r.timestampToken = vv[0].raw();
                    }
                }
            }
        }
    }
    r.ok = true;
    return r;
}

// ------------------------------------------------------------------ OCSP / CRL

// issuer: veren sertifika. İstek SHA-1 CertID kullanır.
inline QByteArray ocspRequest(const Cert &subject, const Cert &issuer)
{
    const QByteArray nameHash = QCryptographicHash::hash(subject.issuerRaw, QCryptographicHash::Sha1);
    const QByteArray keyHash = QCryptographicHash::hash(issuer.keyBits, QCryptographicHash::Sha1);
    const QByteArray certId = seq(seq(oid("1.3.14.3.2.26") + nullv()) + octetString(nameHash) + octetString(keyHash) +
                                  tlv(0x02, subject.serialValue));
    return seq(seq(seq(seq(certId))));
}

struct OcspInfo {
    int status = -1;                  // 0 iyi, 1 iptal, 2 bilinmiyor, -1 geçersiz yanıt
    QList<QByteArray> responderCerts;
    QByteArray serial;
    QDateTime producedAt;
};

inline OcspInfo parseOcsp(const QByteArray &der)
{
    OcspInfo r;
    const Node root = parse(der);
    const QList<Node> rk = kids(root);
    if (!root.ok() || rk.size() < 2 || rk[0].tag != 0x0A || rk[0].len != 1 || rk[0].val()[0] != 0 || rk[1].tag != 0xA0)
        return r;
    const QList<Node> rb = kids(rk[1]);
    if (rb.isEmpty())
        return r;
    const QList<Node> rbk = kids(rb[0]);
    if (rbk.size() < 2)
        return r;
    const QByteArray basicDer = octets(rbk[1]);
    const Node basic = parse(basicDer);
    const QList<Node> bk = kids(basic);
    if (!basic.ok() || bk.size() < 3)
        return r;
    for (int i = 3; i < bk.size(); ++i)
        if (bk[i].tag == 0xA0)
            for (const Node &c : kids(bk[i]))
                if (c.tag == 0x30)
                    r.responderCerts << c.raw();
    const QList<Node> tbs = kids(bk[0]);
    int i = 0;
    if (i < tbs.size() && tbs[i].tag == 0xA0)
        ++i;
    i += 1; // responderID
    if (i >= tbs.size())
        return r;
    r.producedAt = timeValue(tbs[i]);
    ++i;
    if (i >= tbs.size())
        return r;
    const QList<Node> singles = kids(tbs[i]);
    if (singles.isEmpty())
        return r;
    const QList<Node> sr = kids(singles[0]);
    if (sr.size() < 2)
        return r;
    const QList<Node> cid = kids(sr[0]);
    if (cid.size() == 4)
        r.serial = cid[3].value();
    const int st = sr[1].tag;
    r.status = st == 0x80 ? 0 : (st == 0xA1 ? 1 : 2);
    return r;
}

struct CrlInfo {
    bool ok = false;
    QByteArray issuerRaw;
    QList<QByteArray> revoked;
    QDateTime thisUpdate, nextUpdate;
};

inline CrlInfo parseCrl(const QByteArray &der)
{
    CrlInfo r;
    const Node root = parse(der);
    const QList<Node> rk = kids(root);
    if (!root.ok() || root.tag != 0x30 || rk.isEmpty())
        return r;
    const QList<Node> t = kids(rk[0]);
    int i = 0;
    if (i < t.size() && t[i].tag == 0x02)
        ++i;
    i += 1; // imza algoritması
    if (i + 2 >= t.size() + 1 || i >= t.size())
        return r;
    r.issuerRaw = t[i].raw();
    ++i;
    if (i < t.size())
        r.thisUpdate = timeValue(t[i++]);
    if (i < t.size() && (t[i].tag == 0x17 || t[i].tag == 0x18))
        r.nextUpdate = timeValue(t[i++]);
    if (i < t.size() && t[i].tag == 0x30) {
        for (const Node &e : kids(t[i])) {
            const QList<Node> ek = kids(e);
            if (!ek.isEmpty() && ek[0].tag == 0x02)
                r.revoked << ek[0].value();
        }
    }
    r.ok = true;
    return r;
}

// RFC 3161 isteği
inline QByteArray timestampRequest(const QByteArray &hash, const QByteArray &nonce8)
{
    const QByteArray imprint = seq(seq(oid("2.16.840.1.101.3.4.2.1") + nullv()) + octetString(hash));
    QByteArray n = nonce8.isEmpty() ? QByteArray(8, '\x2a') : nonce8;
    n[0] = char((uchar(n[0]) & 0x7f) | 0x01);
    const QByteArray nonce = tlv(0x02, n);
    return seq(intValue(1) + imprint + nonce + QByteArray("\x01\x01\xFF", 3)); // certReq TRUE
}

// TimeStampResp içinden belirteci (ContentInfo) çıkarır; durum başarısızsa boş döner
inline QByteArray timestampToken(const QByteArray &yanit, int *durum = nullptr)
{
    const Node root = parse(yanit);
    const QList<Node> k = kids(root);
    if (!root.ok() || k.isEmpty())
        return {};
    const QList<Node> st = kids(k[0]);
    const int s = (!st.isEmpty() && st[0].tag == 0x02 && st[0].len == 1) ? st[0].val()[0] : -1;
    if (durum)
        *durum = s;
    if ((s != 0 && s != 1) || k.size() < 2)
        return {};
    return k[1].raw();
}

} // namespace pa::der
