#pragma once

#include <QObject>
#include <QVariantMap>
#include <QByteArray>
#include <QStringList>
#include <QJsonObject>
#include <memory>

class QSslSocket;
class TstResponsiveness;

namespace ose {

class ProjectShare : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString lastInvite READ lastInvite NOTIFY lastInviteChanged)

public:
    explicit ProjectShare(QObject* parent = nullptr);
    explicit ProjectShare(const QStringList& relays, QObject* parent = nullptr);
    ~ProjectShare() override;

    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    QString lastInvite() const { return m_lastInvite; }

    Q_INVOKABLE QString makeInvitePayload(const QString& projectJson) const;
    Q_INVOKABLE QVariantMap parseInvitePayload(const QString& payload) const;

    /** Active le partage Nostr : génère clé courte + publie le projet chiffré. */
    Q_INVOKABLE void publish(const QString& projectId, const QString& projectJson,
                             const QString& title);
    bool publishSnapshot(const QString& projectId, const QJsonObject& project,
                         const QString& title);
    /** Rejoint via URI opensolar:// ou clé OSE-…. */
    Q_INVOKABLE void join(const QString& invite);
    Q_INVOKABLE void cancelJoin();
    Q_INVOKABLE QString encodeShortKey(const QByteArray& keyBytes) const;
    Q_INVOKABLE QByteArray decodeShortKey(const QString& shortKey) const;

signals:
    void busyChanged();
    void statusChanged();
    void lastInviteChanged();
    void projectReceived(const QVariantMap& project);
    void projectObjectReceived(const QJsonObject& project);
    void published(const QString& shortKey, const QString& uri);

private:
    struct Material {
        QString channelTag;
        QByteArray privKey; // 32 bytes
        QByteArray pubKey;  // 32 bytes x-only
        QByteArray aesRaw;  // 32 bytes
    };

    struct ParsedInvite {
        bool ok = false;
        bool hasProject = false;
        QJsonObject project;
        QByteArray key;
        QString title;
    };
    struct PreparedJoin {
        ParsedInvite invite;
        Material material;
    };
    ParsedInvite parseInvite(const QString& payload) const;
    static PreparedJoin prepareJoin(const QString& invite);
    void deliverProject(const QJsonObject& project);
    Material deriveMaterial(const QByteArray& keyBytes) const;
    QByteArray sha256(const QByteArray& data) const;
    QString encryptPayload(const QByteArray& aesRaw, const QString& channelTag,
                           const QString& plaintext) const;
    QString decryptPayload(const QByteArray& aesRaw, const QString& channelTag,
                           const QString& b64) const;
    QString signEvent(const QJsonObject& evt, const QByteArray& privKey) const;
    QByteArray getXOnlyPubkey(const QByteArray& privKey) const;
    void setBusy(bool v);
    void setStatus(const QString& s);
    struct PreparedPublication {
        QByteArray frame;
        QString shortKey;
        QString uri;
        QString error;
    };
    static PreparedPublication preparePublication(const QString& projectId, const QJsonObject& project,
                                                   const QString& projectJson, const QString& title,
                                                   bool parseJson);
    bool startPublish(const QString& projectId, const QJsonObject& project,
                      const QString& projectJson, const QString& title, bool parseJson);
    void clearSockets();
    void connectAndPublish(const QByteArray& frame, quint64 operation);
    struct RelayDecoder {
        QByteArray buffer;
        QByteArray fragments;
        bool handshakeDone = false;
        bool fragmented = false;
        bool failed = false;
    };
    struct RelayStream;
    struct RelayResult {
        bool handshakeDone = false;
        bool failed = false;
        QJsonObject project;
        QList<QByteArray> responses;
    };
    static RelayResult decodeRelayChunk(const std::shared_ptr<RelayDecoder>& decoder,
                                        const Material& material, const QByteArray& chunk);
    void startRelayWorker(const std::shared_ptr<RelayStream>& stream, const Material& material,
                          quint64 operation);
    void connectAndSubscribe(const Material& mat, quint64 operation);
    friend class ::TstResponsiveness;

    quint64 m_operation = 0;
    bool m_busy = false;
    bool m_joining = false;
    QString m_status;
    QString m_lastInvite;
    QList<QSslSocket*> m_sockets;
    QStringList m_relays = {
        QStringLiteral("wss://nos.lol"),
        QStringLiteral("wss://relay.damus.io"),
        QStringLiteral("wss://relay.nostr.band"),
    };
};

} // namespace ose
