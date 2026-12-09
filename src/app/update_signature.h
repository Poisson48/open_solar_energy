#pragma once

#include <QByteArray>
#include <QString>

namespace app {

bool verifyUpdatePackage(const QString& path, const QString& version, const QString& assetName,
                         const QByteArray& signature, const QByteArray& publicKeyDer);
bool verifyReleasePackage(const QString& path, const QString& version, const QString& assetName,
                          const QByteArray& signature);

} // namespace app
