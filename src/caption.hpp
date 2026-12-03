// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QImage>
#include <QString>
#include <QRectF>
#include <cstdint>

namespace radiosub {
enum class Position { BelowOfficial = 0, Top = 1, AboveOfficial = 2 };
struct Appearance {
    int size = 1;
    Position position = Position::BelowOfficial;
    int language = 0; // bilingual, Chinese, original
    QString font;
    bool operator==(const Appearance &) const = default;
};
struct Caption {
    QString source, translation, kind, audioId, state, message;
    int64_t untilUs = 0;
    uint64_t epoch = 0;
};
struct Band { QRectF rect; double fontPx = 0; };
Band captionBand(int width, int height, const Appearance &style);
QString captionPrefix(const QString &kind, bool traditional);
QImage paintCaption(int width, int height, const Caption &caption, const Appearance &style,
                    bool traditional);
} // namespace radiosub
