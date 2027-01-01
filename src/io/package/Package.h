#pragma once

// Project package (.wpkg): a ZIP (stored) holding
//   manifest.json  app version, creation date, scene and cut information
//   project.json   the project JSON, bitmaps referenced as {"asset": "assets/..."}
//   assets/*.png   every bitmap canvas as the original lossless PNG

#include "core/Scene.h"

#include <QDateTime>
#include <QString>

#include <functional>

#include <memory>

namespace wp::io {

inline constexpr const char *kPackageExtension = "wpkg";
constexpr int kPackageVersion = 1;

struct PackageInfo {
    QString appVersion;
    QDateTime created;
    QString sceneName;
    int width = 0;
    int height = 0;
    double fps = 0;
    int frameCount = 0;
    int assetCount = 0;
    CutInfo cut;
};

// `goOn` is asked while writing; false cancels and leaves any old file.
bool savePackage(const Scene &scene, const QString &path, QString *error = nullptr,
    const std::function<bool()> &goOn = {});
std::unique_ptr<Scene> loadPackage(
    const QString &path, QString *error = nullptr, PackageInfo *info = nullptr);
bool readPackageInfo(const QString &path, PackageInfo *info, QString *error = nullptr);

// In-memory variants (used by the tests).
QByteArray packageToBytes(const Scene &scene, QString *error = nullptr);
std::unique_ptr<Scene> packageFromBytes(
    const QByteArray &bytes, QString *error = nullptr, PackageInfo *info = nullptr);

} // namespace wp::io
