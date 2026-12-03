// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QDir>
#include <QFileInfo>
#include <QString>

namespace radiosub {
inline QString findDatabase(const QString &path, bool traditional)
{
    const QFileInfo file(path);
    if (file.isFile()) return file.absoluteFilePath();
    if (!file.isDir()) return {};
    const QString preferred = traditional ? "Radio_library_CHT.sqlite" : "Radio_library_CHS.sqlite";
    const QString other = traditional ? "Radio_library_CHS.sqlite" : "Radio_library_CHT.sqlite";
    for (const auto &name : {preferred, QString("library.sqlite"), other}) {
        const QFileInfo candidate(QDir(path).filePath(name));
        if (candidate.isFile()) return candidate.absoluteFilePath();
    }
    return {};
}
} // namespace radiosub
