#include "project_share.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaMethod>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSslSocket>
#include <QTimer>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <limits>
#include <utility>
#include <memory>
#include <QUrl>

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <secp256k1.h>
#include <secp256k1_extrakeys.h>
#include <secp256k1_schnorrsig.h>

namespace ose {
namespace {

QByteArray b64url(const QByteArray& in)
{
    return in.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

QByteArray b64urlDecode(const QString& s)
{
    QByteArray t = s.toUtf8();
    while (t.size() % 4)
        t.append('=');
    return QByteArray::fromBase64(t, QByteArray::Base64UrlEncoding);
}

} // namespace

ProjectShare::ProjectShare(QObject* parent) : QObject(parent) {}

ProjectShare::ProjectShare(const QStringList& relays, QObject* parent)
    : QObject(parent), m_relays(relays) {}

ProjectShare::~ProjectShare()
{
    for (QSslSocket* s : m_sockets) {
        s->abort();
        s->deleteLater();
    }
}

void ProjectShare::setBusy(bool v)
{
    if (m_busy == v)
        return;
    m_busy = v;
    emit busyChanged();
}

void ProjectShare::setStatus(const QString& s)
{
    if (m_status == s)
        return;
    m_status = s;
    emit statusChanged();
}

QByteArray ProjectShare::sha256(const QByteArray& data) const
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

QString ProjectShare::encodeShortKey(const QByteArray& keyBytes) const
{
    // Les dix octets sont nécessaires pour retrouver le même canal que l'URI.
    const QString hex = QString::fromLatin1(keyBytes.left(10).toHex()).toUpper();
    QString result = QStringLiteral("OSE");
    for (qsizetype i = 0; i < hex.size(); i += 4)
        result += QLatin1Char('-') + hex.mid(i, 4);
    return result;
}

QByteArray ProjectShare::decodeShortKey(const QString& shortKey) const
{
    QString s = shortKey.toUpper();
    s.remove(QLatin1Char('-'));
    s.remove(QStringLiteral("OSE"));
    s.remove(QLatin1Char(' '));
    // Accept raw hex of 20 chars (10 bytes) or longer
    QByteArray hex = s.toLatin1();
    if (hex.size() < 16)
        return {};
    return QByteArray::fromHex(hex.left(20));
}

QByteArray ProjectShare::getXOnlyPubkey(const QByteArray& privKey) const
{
    secp256k1_context* ctx = secp256k1_context_create(SECP256K1_CONTEXT_NONE);
    secp256k1_keypair keypair;
    if (!secp256k1_keypair_create(ctx, &keypair, reinterpret_cast<const unsigned char*>(privKey.constData()))) {
        secp256k1_context_destroy(ctx);
        return {};
    }
    secp256k1_xonly_pubkey xonly;
    if (!secp256k1_keypair_xonly_pub(ctx, &xonly, nullptr, &keypair)) {
        secp256k1_context_destroy(ctx);
        return {};
    }
    unsigned char out[32];
    secp256k1_xonly_pubkey_serialize(ctx, out, &xonly);
    secp256k1_context_destroy(ctx);
    return QByteArray(reinterpret_cast<char*>(out), 32);
}

ProjectShare::Material ProjectShare::deriveMaterial(const QByteArray& keyBytes) const
{
    Material m;
    const QByteArray ch = sha256(QByteArray("opensolar/v1/channel") + keyBytes);
    m.channelTag = QString::fromLatin1(ch.toHex().left(32));
    m.aesRaw = sha256(QByteArray("opensolar/v1/aes") + keyBytes);
    QByteArray seed = sha256(QByteArray("opensolar/v1/nostrkey") + keyBytes);
    for (int i = 0; i < 8; ++i) {
        m.privKey = seed;
        m.pubKey = getXOnlyPubkey(m.privKey);
        if (!m.pubKey.isEmpty())
            return m;
        seed = sha256(seed);
    }
    return m;
}

QString ProjectShare::encryptPayload(const QByteArray& aesRaw, const QString& channelTag,
                                     const QString& plaintext) const
{
    unsigned char iv[12];
    if (RAND_bytes(iv, 12) != 1)
        return {};
    QByteArray pt = plaintext.toUtf8();
    QByteArray ad = channelTag.toUtf8();
    QByteArray ct(pt.size() + 16, 0);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    int len = 0;
    int ctLen = 0;
    if (!ctx)
        return {};
    const bool initialized = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr,
        reinterpret_cast<const unsigned char*>(aesRaw.constData()), iv) == 1;
    const bool authenticated = initialized && EVP_EncryptUpdate(ctx, nullptr, &len,
        reinterpret_cast<const unsigned char*>(ad.constData()), int(ad.size())) == 1;
    const bool encrypted = authenticated && EVP_EncryptUpdate(ctx,
        reinterpret_cast<unsigned char*>(ct.data()), &len,
        reinterpret_cast<const unsigned char*>(pt.constData()), int(pt.size())) == 1;
    ctLen = encrypted ? len : 0;
    const bool finalized = encrypted && EVP_EncryptFinal_ex(ctx,
        reinterpret_cast<unsigned char*>(ct.data()) + ctLen, &len) == 1;
    if (finalized)
        ctLen += len;
    unsigned char tag[16];
    const bool tagged = finalized && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!tagged)
        return {};

    QByteArray out;
    out.append(reinterpret_cast<char*>(iv), 12);
    out.append(ct.constData(), ctLen);
    out.append(reinterpret_cast<char*>(tag), 16);
    return QString::fromLatin1(out.toBase64());
}

QString ProjectShare::decryptPayload(const QByteArray& aesRaw, const QString& channelTag,
                                     const QString& b64) const
{
    const QByteArray all = QByteArray::fromBase64(b64.toLatin1());
    if (all.size() < 12 + 16 || all.size() > std::numeric_limits<int>::max())
        return {};
    const unsigned char* iv = reinterpret_cast<const unsigned char*>(all.constData());
    const QByteArray ad = channelTag.toUtf8();
    const int ctLen = all.size() - 12 - 16;
    const unsigned char* ct = iv + 12;
    const unsigned char* tag = iv + 12 + ctLen;
    QByteArray pt(ctLen, 0);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx || aesRaw.size() != 32) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }
    int len = 0;
    const bool initialized = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr,
                       reinterpret_cast<const unsigned char*>(aesRaw.constData()), iv) == 1;
    const bool authenticated = initialized && EVP_DecryptUpdate(ctx, nullptr, &len,
        reinterpret_cast<const unsigned char*>(ad.constData()), int(ad.size())) == 1;
    const bool decrypted = authenticated && EVP_DecryptUpdate(ctx,
        reinterpret_cast<unsigned char*>(pt.data()), &len, ct, ctLen) == 1;
    int ptLen = decrypted ? len : 0;
    const bool tagSet = decrypted && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16,
                                                        const_cast<unsigned char*>(tag)) == 1;
    const bool ok = tagSet && EVP_DecryptFinal_ex(ctx,
        reinterpret_cast<unsigned char*>(pt.data()) + ptLen, &len) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok)
        return {};
    ptLen += len;
    pt.resize(ptLen);
    return QString::fromUtf8(pt);
}

QString ProjectShare::signEvent(const QJsonObject& evt, const QByteArray& privKey) const
{
    // Serialize [0, pubkey, created_at, kind, tags, content]
    const QJsonArray ser{0, evt.value(QStringLiteral("pubkey")),
                         evt.value(QStringLiteral("created_at")), evt.value(QStringLiteral("kind")),
                         evt.value(QStringLiteral("tags")), evt.value(QStringLiteral("content"))};
    const QByteArray msg = sha256(QJsonDocument(ser).toJson(QJsonDocument::Compact));

    secp256k1_context* ctx = secp256k1_context_create(SECP256K1_CONTEXT_NONE);
    if (!ctx || privKey.size() != 32) {
        if (ctx)
            secp256k1_context_destroy(ctx);
        return {};
    }
    secp256k1_keypair keypair;
    unsigned char sig[64];
    const bool signedOk = secp256k1_keypair_create(ctx, &keypair,
        reinterpret_cast<const unsigned char*>(privKey.constData())) == 1
        && secp256k1_schnorrsig_sign32(ctx, sig,
            reinterpret_cast<const unsigned char*>(msg.constData()), &keypair, nullptr) == 1;
    secp256k1_context_destroy(ctx);
    return signedOk ? QString::fromLatin1(QByteArray(reinterpret_cast<char*>(sig), 64).toHex())
                    : QString();
}

QString ProjectShare::makeInvitePayload(const QString& projectJson) const
{
    QByteArray key(10, '\0');
    RAND_bytes(reinterpret_cast<unsigned char*>(key.data()), key.size());
    const Material mat = deriveMaterial(key);
    const QString enc = encryptPayload(mat.aesRaw, mat.channelTag, projectJson);
    QJsonObject wrap{{QStringLiteral("ose"), 1},
                     {QStringLiteral("key"), QString::fromLatin1(key.toHex())},
                     {QStringLiteral("enc"), enc}};
    return QStringLiteral("opensolar:")
           + QString::fromLatin1(QJsonDocument(wrap).toJson(QJsonDocument::Compact).toBase64(
               QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

ProjectShare::ParsedInvite ProjectShare::parseInvite(const QString& payload) const
{
    QString p = payload.trimmed();
    // URI opensolar://join/1/<b64key>/title
    const QRegularExpression uriRe(
        QStringLiteral(R"(^(?:opensolar://|https?://opensolar\.app/)join/1/([^/\s]+)(?:/([^\s]*))?)"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch um = uriRe.match(p);
    if (um.hasMatch()) {
        QByteArray key = b64urlDecode(um.captured(1));
        if (key.size() > 10)
            key = key.left(10);
        return {true, false, {}, key, QUrl::fromPercentEncoding(um.captured(2).toUtf8())};
    }
    if (p.startsWith(QStringLiteral("opensolar:"))) {
        QByteArray raw = b64urlDecode(p.mid(10));
        const QJsonObject o = QJsonDocument::fromJson(raw).object();
        if (o.contains(QStringLiteral("enc"))) {
            const QByteArray key = QByteArray::fromHex(o.value(QStringLiteral("key")).toString().toLatin1());
            const Material mat = deriveMaterial(key);
            const QString json = decryptPayload(mat.aesRaw, mat.channelTag,
                                                o.value(QStringLiteral("enc")).toString());
            const QJsonObject proj = QJsonDocument::fromJson(json.toUtf8()).object();
            return {!proj.isEmpty(), true, proj, {}, {}};
        }
        if (o.contains(QStringLiteral("project")))
            return {true, true, o.value(QStringLiteral("project")).toObject(), {}, {}};
    }
    if (p.contains(QStringLiteral("OSE"), Qt::CaseInsensitive)) {
        const QByteArray key = decodeShortKey(p);
        if (!key.isEmpty())
            return {true, false, {}, key, {}};
    }
    return {};
}

QVariantMap ProjectShare::parseInvitePayload(const QString& payload) const
{
    const ParsedInvite parsed = parseInvite(payload);
    QVariantMap result{{QStringLiteral("ok"), parsed.ok}};
    if (parsed.hasProject)
        result.insert(QStringLiteral("project"), parsed.project.toVariantMap());
    else if (parsed.ok) {
        result.insert(QStringLiteral("keyHex"), QString::fromLatin1(parsed.key.toHex()));
        if (!parsed.title.isEmpty() || payload.trimmed().startsWith(QStringLiteral("opensolar://"), Qt::CaseInsensitive)
            || payload.trimmed().startsWith(QStringLiteral("http"), Qt::CaseInsensitive))
            result.insert(QStringLiteral("title"), parsed.title);
    }
    return result;
}

ProjectShare::PreparedJoin ProjectShare::prepareJoin(const QString& invite)
{
    ProjectShare helper(QStringList{});
    PreparedJoin result;
    result.invite = helper.parseInvite(invite);
    if (result.invite.ok && !result.invite.hasProject && !result.invite.key.isEmpty())
        result.material = helper.deriveMaterial(result.invite.key);
    return result;
}

void ProjectShare::deliverProject(const QJsonObject& project)
{
    QPointer<ProjectShare> guard(this);
    emit projectObjectReceived(project);
    if (guard && isSignalConnected(QMetaMethod::fromSignal(&ProjectShare::projectReceived)))
        emit projectReceived(project.toVariantMap());
}

void ProjectShare::clearSockets()
{
    const auto sockets = std::exchange(m_sockets, {});
    for (QSslSocket* socket : sockets) {
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
}

ProjectShare::PreparedPublication ProjectShare::preparePublication(
    const QString& projectId, const QJsonObject& snapshot, const QString& projectJson,
    const QString& title, bool parseJson)
{
    // Instance locale au worker : aucune référence au QObject de l'interface.
    ProjectShare crypto;
    PreparedPublication result;
    QByteArray key(10, '\0');
    if (RAND_bytes(reinterpret_cast<unsigned char*>(key.data()), int(key.size())) != 1) {
        result.error = QStringLiteral("Échec génération clé Nostr");
        return result;
    }
    const Material mat = crypto.deriveMaterial(key);
    if (mat.pubKey.isEmpty()) {
        result.error = QStringLiteral("Échec dérivation clé Nostr");
        return result;
    }
    const QJsonObject project = parseJson ? QJsonDocument::fromJson(projectJson.toUtf8()).object() : snapshot;
    const QJsonObject payload{{QStringLiteral("projectId"), projectId},
                              {QStringLiteral("savedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                              {QStringLiteral("project"), project}};
    const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    if (json.size() > std::numeric_limits<int>::max() - 16) {
        result.error = QStringLiteral("Projet trop volumineux pour le chiffrement");
        return result;
    }
    const QString content = crypto.encryptPayload(mat.aesRaw, mat.channelTag, QString::fromUtf8(json));
    if (content.isEmpty()) {
        result.error = QStringLiteral("Échec chiffrement du projet");
        return result;
    }
    const qint64 created = QDateTime::currentSecsSinceEpoch();
    QJsonObject evt{{QStringLiteral("pubkey"), QString::fromLatin1(mat.pubKey.toHex())},
                    {QStringLiteral("created_at"), created},
                    {QStringLiteral("kind"), 30078},
                    {QStringLiteral("tags"), QJsonArray{QJsonArray{QStringLiteral("d"), mat.channelTag},
                                                         QJsonArray{QStringLiteral("t"), mat.channelTag}}},
                    {QStringLiteral("content"), content}};
    evt.insert(QStringLiteral("id"), QString::fromLatin1(crypto.sha256(
        QJsonDocument(QJsonArray{0, evt.value(QStringLiteral("pubkey")), created, 30078,
                                  evt.value(QStringLiteral("tags")), content})
            .toJson(QJsonDocument::Compact)).toHex()));
    const QString signature = crypto.signEvent(evt, mat.privKey);
    if (signature.isEmpty()) {
        result.error = QStringLiteral("Échec signature de l’événement Nostr");
        return result;
    }
    evt.insert(QStringLiteral("sig"), signature);
    QByteArray msg = QJsonDocument(QJsonArray{QStringLiteral("EVENT"), evt}).toJson(QJsonDocument::Compact);
    QByteArray frame;
    frame.append(char(0x81));
    const quint64 length = quint64(msg.size());
    if (length < 126) {
        frame.append(char(0x80 | length));
    } else if (length <= 65535) {
        frame.append(char(0x80 | 126));
        frame.append(char((length >> 8) & 0xff));
        frame.append(char(length & 0xff));
    } else {
        frame.append(char(0x80 | 127));
        for (int shift = 56; shift >= 0; shift -= 8)
            frame.append(char((length >> shift) & 0xff));
    }
    unsigned char mask[4];
    if (RAND_bytes(mask, sizeof(mask)) != 1) {
        result.error = QStringLiteral("Échec génération masque WebSocket");
        return result;
    }
    frame.append(reinterpret_cast<const char*>(mask), 4);
    for (qsizetype i = 0; i < msg.size(); ++i)
        msg[i] = char(quint8(msg[i]) ^ mask[i % 4]);
    frame.append(msg);
    result.frame = std::move(frame);
    result.shortKey = crypto.encodeShortKey(key);
    result.uri = QStringLiteral("opensolar://join/1/%1/%2")
                     .arg(QString::fromLatin1(b64url(key)), QString::fromUtf8(QUrl::toPercentEncoding(title)));
    return result;
}

void ProjectShare::publish(const QString& projectId, const QString& projectJson, const QString& title)
{
    startPublish(projectId, {}, projectJson, title, true);
}

bool ProjectShare::publishSnapshot(const QString& projectId, const QJsonObject& project, const QString& title)
{
    return startPublish(projectId, project, {}, title, false);
}

bool ProjectShare::startPublish(const QString& projectId, const QJsonObject& project,
                                const QString& projectJson, const QString& title, bool parseJson)
{
    if (m_busy)
        return false;
    clearSockets();
    const quint64 operation = ++m_operation;
    setBusy(true);
    setStatus(QStringLiteral("Préparation du partage Nostr…"));
    auto* watcher = new QFutureWatcher<PreparedPublication>(this);
    connect(watcher, &QFutureWatcher<PreparedPublication>::finished, this, [this, watcher, operation] {
        PreparedPublication result;
        try {
            result = watcher->result();
        } catch (...) {
            result.error = QStringLiteral("Erreur inattendue pendant la préparation du partage");
        }
        watcher->deleteLater();
        if (operation != m_operation)
            return;
        if (!result.error.isEmpty()) {
            setStatus(result.error);
            setBusy(false);
            return;
        }
        m_lastInvite = result.shortKey + QLatin1Char('\n') + result.uri;
        emit lastInviteChanged();
        emit published(result.shortKey, result.uri);
        setStatus(QStringLiteral("Publication Nostr…"));
        connectAndPublish(result.frame, operation);
    });
    watcher->setFuture(QtConcurrent::run([projectId, project, projectJson, title, parseJson] {
        return preparePublication(projectId, project, projectJson, title, parseJson);
    }));
    return true;
}

void ProjectShare::connectAndPublish(const QByteArray& frame, quint64 operation)
{
    for (const QString& relay : m_relays) {
        const QUrl url(relay);
        auto* sock = new QSslSocket(this);
        m_sockets.append(sock);
        connect(sock, &QSslSocket::encrypted, this, [sock, url]() {
            // WebSocket handshake
            const QByteArray key = QByteArray(16, 'x').toBase64();
            QByteArray req = "GET " + url.path(QUrl::FullyEncoded).toUtf8() + " HTTP/1.1\r\n"
                             "Host: " + url.host().toUtf8() + "\r\n"
                             "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                             "Sec-WebSocket-Key: " + key + "\r\n"
                             "Sec-WebSocket-Version: 13\r\n\r\n";
            if (url.path().isEmpty())
                req = "GET / HTTP/1.1\r\n"
                      "Host: " + url.host().toUtf8() + "\r\n"
                      "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                      "Sec-WebSocket-Key: " + key + "\r\n"
                      "Sec-WebSocket-Version: 13\r\n\r\n";
            sock->write(req);
            sock->flush();
        });
        connect(sock, &QSslSocket::readyRead, this, [this, sock, frame, operation]() {
            if (operation != m_operation)
                return;
            const QByteArray data = sock->readAll();
            if (data.contains("101") && data.contains("Upgrade")) {
                sock->write(frame);
                sock->flush();
                setStatus(QStringLiteral("Publié sur un relais"));
                setBusy(false);
            }
        });
        sock->connectToHostEncrypted(url.host(), quint16(url.port(443)));
        QTimer::singleShot(12000, sock, [this, sock, operation]() {
            if (operation == m_operation && m_busy) {
                setStatus(QStringLiteral("Timeout relais — invite locale prête"));
                setBusy(false);
            }
            sock->disconnectFromHost();
        });
    }
    if (m_relays.isEmpty()) {
        setStatus(QStringLiteral("Invite locale prête (hors ligne)"));
        setBusy(false);
    }
}

void ProjectShare::join(const QString& invite)
{
    if (m_busy)
        return;
    clearSockets();
    const quint64 operation = ++m_operation;
    m_joining = true;
    QPointer<ProjectShare> guard(this);
    setBusy(true);
    if (!guard || operation != m_operation || !m_joining)
        return;
    setStatus(QStringLiteral("Analyse de l’invitation…"));
    if (!guard || operation != m_operation || !m_joining)
        return;
    auto* watcher = new QFutureWatcher<PreparedJoin>(this);
    connect(watcher, &QFutureWatcher<PreparedJoin>::finished, this, [this, watcher, operation] {
        PreparedJoin result;
        try {
            result = watcher->result();
        } catch (...) {
            // Une erreur de décodage est traitée comme une invitation invalide.
        }
        watcher->deleteLater();
        if (operation != m_operation || !m_joining)
            return;
        if (!result.invite.ok || (!result.invite.hasProject && result.invite.key.isEmpty())) {
            m_joining = false;
            setStatus(result.invite.ok ? QStringLiteral("Clé manquante") : QStringLiteral("Invite invalide"));
            setBusy(false);
            return;
        }
        if (result.invite.hasProject) {
            m_joining = false;
            setStatus(QStringLiteral("Projet reçu depuis l’invite"));
            QPointer<ProjectShare> guard(this);
            deliverProject(result.invite.project);
            if (guard)
                setBusy(false);
            return;
        }
        QPointer<ProjectShare> guard(this);
        setStatus(QStringLiteral("Écoute des relais Nostr…"));
        if (guard && operation == m_operation && m_joining)
            connectAndSubscribe(result.material, operation);
    });
    watcher->setFuture(QtConcurrent::run([invite] { return prepareJoin(invite); }));
}

void ProjectShare::cancelJoin()
{
    if (!m_joining)
        return;
    m_joining = false;
    ++m_operation;
    clearSockets();
    setStatus(QStringLiteral("Import annulé"));
    setBusy(false);
}

namespace {
constexpr qsizetype kRelayLimit = 32 * 1024 * 1024;
constexpr qsizetype kHandshakeLimit = 64 * 1024;

QByteArray clientFrame(quint8 opcode, QByteArray payload)
{
    QByteArray frame;
    frame.append(char(0x80 | opcode));
    const quint64 size = quint64(payload.size());
    if (size < 126) {
        frame.append(char(0x80 | size));
    } else if (size <= 65535) {
        frame.append(char(0x80 | 126));
        frame.append(char(size >> 8));
        frame.append(char(size));
    } else {
        frame.append(char(0x80 | 127));
        for (int shift = 56; shift >= 0; shift -= 8)
            frame.append(char(size >> shift));
    }
    const quint32 random = QRandomGenerator::global()->generate();
    char mask[4];
    for (int i = 0; i < 4; ++i)
        mask[i] = char(random >> (8 * i));
    frame.append(mask, 4);
    for (qsizetype i = 0; i < payload.size(); ++i)
        payload[i] = char(quint8(payload[i]) ^ quint8(mask[i % 4]));
    frame.append(payload);
    return frame;
}
} // namespace

struct ProjectShare::RelayStream {
    QPointer<QSslSocket> socket;
    std::shared_ptr<RelayDecoder> decoder = std::make_shared<RelayDecoder>();
    QList<QByteArray> pending;
    qsizetype queuedBytes = 0;
    bool running = false;
    bool failed = false;
    QByteArray requestFrame;
};

ProjectShare::RelayResult ProjectShare::decodeRelayChunk(
    const std::shared_ptr<RelayDecoder>& decoder, const Material& material, const QByteArray& chunk)
{
    RelayResult result;
    auto fail = [&] { decoder->failed = true; result.failed = true; };
    if (decoder->failed || chunk.size() > kRelayLimit - decoder->buffer.size()) {
        fail();
        return result;
    }
    decoder->buffer.append(chunk);
    if (!decoder->handshakeDone) {
        const qsizetype end = decoder->buffer.indexOf("\r\n\r\n");
        if (end < 0) {
            if (decoder->buffer.size() > kHandshakeLimit) fail();
            return result;
        }
        if (end > kHandshakeLimit) { fail(); return result; }
        const QByteArray headers = decoder->buffer.left(end).toLower();
        if (!headers.startsWith("http/1.1 101 ")
            || !headers.contains("upgrade: websocket")
            || !headers.contains("sec-websocket-accept: s3pplmbitxaq9kygzzhzrbk+xoo=")) {
            fail();
            return result;
        }
        decoder->buffer.remove(0, end + 4);
        decoder->handshakeDone = true;
        result.handshakeDone = true;
    }
    ProjectShare crypto(QStringList{});
    for (;;) {
        const QByteArray& buffer = decoder->buffer;
        if (buffer.size() < 2) break;
        const quint8 first = quint8(buffer.at(0)), second = quint8(buffer.at(1));
        const quint8 opcode = first & 0x0f;
        const bool fin = first & 0x80;
        if ((first & 0x70) || (second & 0x80)) { fail(); break; }
        quint64 length = second & 0x7f;
        qsizetype header = 2;
        if (length == 126 || length == 127) {
            const int bytes = length == 126 ? 2 : 8;
            if (buffer.size() < header + bytes) break;
            length = 0;
            for (int i = 0; i < bytes; ++i)
                length = (length << 8) | quint8(buffer.at(header + i));
            header += bytes;
        }
        if (length > quint64(kRelayLimit) || ((opcode & 8) && (!fin || length > 125))) {
            fail(); break;
        }
        if (quint64(buffer.size() - header) < length) break;
        QByteArray payload = buffer.mid(header, qsizetype(length));
        decoder->buffer.remove(0, header + qsizetype(length));
        if (opcode == 8) { fail(); break; }
        if (opcode == 9) { result.responses.append(clientFrame(10, std::move(payload))); continue; }
        if (opcode == 10) continue;
        if (opcode == 1) {
            if (decoder->fragmented) { fail(); break; }
            if (!fin) {
                decoder->fragmented = true;
                decoder->fragments = std::move(payload);
                continue;
            }
        } else if (opcode == 0) {
            if (!decoder->fragmented || payload.size() > kRelayLimit - decoder->fragments.size()) {
                fail(); break;
            }
            decoder->fragments.append(payload);
            if (!fin) continue;
            decoder->fragmented = false;
            payload = std::move(decoder->fragments);
            decoder->fragments.clear();
        } else { fail(); break; }
        const QJsonArray message = QJsonDocument::fromJson(payload).array();
        if (message.size() < 3 || message.at(0).toString() != QLatin1String("EVENT"))
            continue;
        const QString content = message.at(2).toObject().value(QStringLiteral("content")).toString();
        const QString json = crypto.decryptPayload(material.aesRaw, material.channelTag, content);
        const QJsonObject wrapper = QJsonDocument::fromJson(json.toUtf8()).object();
        result.project = wrapper.value(QStringLiteral("project")).toObject();
        if (!result.project.isEmpty()) break;
    }
    return result;
}

void ProjectShare::startRelayWorker(const std::shared_ptr<RelayStream>& stream,
                                    const Material& material, quint64 operation)
{
    if (stream->running || stream->pending.isEmpty() || operation != m_operation)
        return;
    stream->running = true;
    QByteArray chunk = stream->pending.takeFirst();
    stream->queuedBytes -= chunk.size();
    auto* watcher = new QFutureWatcher<RelayResult>(this);
    connect(watcher, &QFutureWatcher<RelayResult>::finished, this, [this, watcher, stream, material, operation] {
        RelayResult result;
        try { result = watcher->result(); } catch (...) { result.failed = true; }
        watcher->deleteLater();
        stream->running = false;
        if (operation != m_operation || !m_joining || !stream->socket || stream->failed)
            return;
        if (result.failed) {
            stream->failed = true;
            stream->socket->abort();
            return;
        }
        if (result.handshakeDone)
            stream->socket->write(stream->requestFrame);
        for (const QByteArray& frame : result.responses)
            stream->socket->write(frame);
        if (!result.project.isEmpty()) {
            m_joining = false;
            const quint64 completedOperation = ++m_operation;
            clearSockets();
            QPointer<ProjectShare> guard(this);
            setStatus(QStringLiteral("Projet reçu via Nostr"));
            if (!guard || m_operation != completedOperation) return;
            deliverProject(result.project);
            if (guard && m_operation == completedOperation) setBusy(false);
            return;
        }
        startRelayWorker(stream, material, operation);
    });
    const auto decoder = stream->decoder;
    watcher->setFuture(QtConcurrent::run([decoder, material, chunk = std::move(chunk)] {
        return decodeRelayChunk(decoder, material, chunk);
    }));
}

void ProjectShare::connectAndSubscribe(const Material& mat, quint64 operation)
{
    const QString subId = QStringLiteral("ose_") + mat.channelTag.left(12);
    QJsonObject filter{{QStringLiteral("kinds"), QJsonArray{30078}},
                      {QStringLiteral("#d"), QJsonArray{mat.channelTag}},
                      {QStringLiteral("limit"), 5}};
    const QByteArray req = QJsonDocument(QJsonArray{QStringLiteral("REQ"), subId, filter})
                               .toJson(QJsonDocument::Compact);

    if (m_relays.isEmpty()) {
        m_joining = false;
        setStatus(QStringLiteral("Aucun relais configuré"));
        setBusy(false);
        return;
    }
    for (const QString& relay : m_relays) {
        const QUrl url(relay);
        auto* sock = new QSslSocket(this);
        m_sockets.append(sock);
        auto stream = std::make_shared<RelayStream>();
        stream->socket = sock;
        stream->requestFrame = clientFrame(1, req);
        sock->setReadBufferSize(1024 * 1024);
        connect(sock, &QSslSocket::encrypted, this, [sock, url]() {
            QByteArray hs = "GET / HTTP/1.1\r\nHost: " + url.host().toUtf8()
                            + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                              "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                              "Sec-WebSocket-Version: 13\r\n\r\n";
            sock->write(hs);
        });
        connect(sock, &QSslSocket::readyRead, this, [this, sock, mat, stream, operation]() {
            if (operation != m_operation || !m_joining)
                return;
            QByteArray chunk = sock->readAll();
            if (chunk.size() > kRelayLimit - stream->queuedBytes) {
                stream->failed = true;
                sock->abort();
                stream->pending.clear();
                stream->queuedBytes = 0;
                return;
            }
            stream->queuedBytes += chunk.size();
            stream->pending.append(std::move(chunk));
            startRelayWorker(stream, mat, operation);
        });
        sock->connectToHostEncrypted(url.host(), quint16(url.port(443)));
        QTimer::singleShot(15000, this, [this, operation]() {
            if (operation == m_operation && m_joining) {
                m_joining = false;
                const quint64 completedOperation = ++m_operation;
                clearSockets();
                QPointer<ProjectShare> guard(this);
                setStatus(QStringLiteral("Aucun événement reçu (timeout)"));
                if (guard && m_operation == completedOperation) setBusy(false);
            }
        });
    }
}

} // namespace ose
