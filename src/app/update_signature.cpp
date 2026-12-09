#include "update_signature.h"

#include <QCryptographicHash>
#include <QFile>

#include <openssl/evp.h>
#include <openssl/x509.h>
#include <memory>

namespace app {

bool verifyUpdatePackage(const QString& path, const QString& version, const QString& assetName,
                         const QByteArray& signature, const QByteArray& publicKeyDer)
{
    if (signature.size() != 64 || publicKeyDer.isEmpty())
        return false;

    const auto* cursor = reinterpret_cast<const unsigned char*>(publicKeyDer.constData());
    const auto* end = cursor + publicKeyDer.size();
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        d2i_PUBKEY(nullptr, &cursor, publicKeyDer.size()), EVP_PKEY_free);
    if (!key || cursor != end || EVP_PKEY_base_id(key.get()) != EVP_PKEY_ED25519)
        return false;

    QFile file(path);
    QCryptographicHash sha256(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !sha256.addData(&file))
        return false;

    // Keep this format in sync with scripts/update-signature.sh.
    const QByteArray message = QByteArrayLiteral("open-solar-energy-update-v1\n")
        + version.toUtf8() + '\n' + assetName.toUtf8() + '\n' + sha256.result().toHex() + '\n';
    const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    return ctx && EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) == 1
        && EVP_DigestVerify(ctx.get(),
               reinterpret_cast<const unsigned char*>(signature.constData()), signature.size(),
               reinterpret_cast<const unsigned char*>(message.constData()), message.size()) == 1;
}

bool verifyReleasePackage(const QString& path, const QString& version, const QString& assetName,
                          const QByteArray& signature)
{
    return verifyUpdatePackage(path, version, assetName, signature,
                               QByteArray::fromBase64(QByteArrayLiteral(OSE_UPDATE_PUBKEY)));
}

} // namespace app
