// SPDX-License-Identifier: GPL-3.0-only
#include "caption.hpp"
#include <QAbstractTextDocumentLayout>
#include <QFont>
#include <QPainter>
#include <QPen>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextOption>
#include <algorithm>

namespace radiosub {
Band captionBand(int width, int height, const Appearance &style)
{
    if (width <= 0 || height <= 0) return {};
    constexpr double sizes[] = {24., 27., 32.};
    const double w = width, h = height;
    double top = .872 * h, bottom = .95 * h;
    if (style.position == Position::Top) { top = .08 * h; bottom = .36 * h; }
    if (style.position == Position::AboveOfficial) { top = .468 * h; bottom = .748 * h; }
    return {QRectF(.1*w, top, .8*w, bottom-top),
            sizes[std::clamp(style.size, 0, 2)] * std::min(w/1920., h/1080.)};
}

QString captionPrefix(const QString &kind, bool traditional)
{
    if (kind == "radio") return traditional ? QString::fromUtf8("電台:\xc2\xa0") : QString::fromUtf8("电台:\xc2\xa0");
    if (kind == "podcast") return QString::fromUtf8("播客:\xc2\xa0");
    return {};
}

QImage paintCaption(int width, int height, const Caption &caption, const Appearance &style, bool traditional)
{
    QImage image(width, height, QImage::Format_RGBA8888);
    image.fill(Qt::transparent);
    const auto band = captionBand(width, height, style);
    const auto primary = style.language == 2 ? caption.source :
                         (caption.translation.isEmpty() ? caption.source : caption.translation);
    const auto secondary = style.language == 0 && !caption.translation.isEmpty() &&
                           caption.source != caption.translation ? caption.source : QString{};
    if (primary.isEmpty() || band.fontPx < 1.) return image;

    QTextDocument document;
    document.setDocumentMargin(0.);
    QTextOption option;
    option.setAlignment(Qt::AlignHCenter);
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document.setDefaultTextOption(option);
    document.setTextWidth(band.rect.width()-4.);
    double pixelSize = band.fontPx;
    for (int attempt = 0; attempt < 12; ++attempt) {
        document.clear();
        QFont font(style.font);
        font.setPixelSize(std::max(1, qRound(pixelSize)));
        // Match Veyra's normal-weight UI caption font, with the same outline.
        font.setWeight(QFont::Normal);
        document.setDefaultFont(font);
        QTextCursor cursor(&document);
        QTextBlockFormat block;
        block.setAlignment(Qt::AlignHCenter);
        block.setLineHeight(pixelSize*1.2, QTextBlockFormat::FixedHeight);
        cursor.setBlockFormat(block);
        QTextCharFormat text;
        text.setFont(font);
        text.setForeground(QColor("#fafafa"));
        text.setTextOutline(QPen(QColor(20,20,20,245), pixelSize*.09, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QTextCharFormat prefix(text);
        prefix.setForeground(QColor("#f38dbd"));
        cursor.insertText(captionPrefix(caption.kind, traditional), prefix);
        cursor.insertText(primary, text);
        if (!secondary.isEmpty()) {
            block.setTopMargin(pixelSize*.2);
            block.setLineHeight(pixelSize*.82*1.2, QTextBlockFormat::FixedHeight);
            cursor.insertBlock(block);
            font.setPixelSize(std::max(1, qRound(pixelSize*.82)));
            text.setFont(font);
            text.setForeground(QColor("#e5e5e5"));
            cursor.insertText(secondary, text);
        }
        const double needed = document.size().height()+4.;
        if (needed <= band.rect.height() || pixelSize <= band.fontPx*.4) break;
        pixelSize *= std::min(.9, band.rect.height()/needed);
    }
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setClipRect(band.rect);
    const double y = style.position == Position::Top ? band.rect.top()+2. :
                     band.rect.bottom()-document.size().height()-2.;
    painter.translate(band.rect.left()+2., y);
    // Qt's outline pass can cover narrow normal-weight glyph interiors.
    // Match the existing browser's paint-order: stroke, then colored fill.
    document.drawContents(&painter);
    QTextCursor fill(&document);
    fill.select(QTextCursor::Document);
    QTextCharFormat noOutline;
    noOutline.setTextOutline(QPen(Qt::NoPen));
    fill.mergeCharFormat(noOutline);
    document.drawContents(&painter);
    return image;
}
} // namespace radiosub
