#include "visual_track.h"
#include "mixer_theme.h"
#include "visual_art.h"
#include <QMatrix4x4>
#include <QPainter>
#include <QPainterPath>

namespace Viz {
namespace {
QFont trackFont(QFont font, int height) {
    font.setPixelSize(qRound(height * .21));
    font.setWeight(QFont::DemiBold);
    return font;
}
} // namespace

TrackCard::TrackCard(QWidget *parent) : QWidget(parent), art(new CoverArt(this)) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    connect(art, &CoverArt::changed, this, [this] { update(); });
    hide();
}

QString trackLabel(const QString &artist, const QString &title, const QString &separator) {
    if (artist.isEmpty() || title.isEmpty())
        return artist + title;
    return artist + separator + title;
}

bool TrackCard::setTrack(const Player &player) {
    const auto name = (player.identity.isEmpty() ? player.desktopEntry : player.identity).left(80).simplified();
    const auto by = player.artist.left(256).simplified();
    const auto song = player.title.left(512).simplified();
    if (playerName == name && artist == by && title == song && url == player.artUrl)
        return false;
    // Some players replace the contents of one local cover file on every song.
    if (url.isLocalFile() && url == player.artUrl && (artist != by || title != song))
        art->setUrl({});
    playerName = name;
    artist = by;
    title = song;
    url = player.artUrl;
    setAccessibleName(description());
    setAccessibleDescription(playerName);
    art->setUrl(url);
    update();
    return true;
}

void TrackCard::arrange(TrackCard *left, TrackCard *right, QRect picture, QRect toolbar) {
    const int h = qBound(80, picture.height() / 13, 120);
    const int margin = h / 5;
    picture.adjust(margin, margin, -margin, -margin);
    const bool pair = !right->description().isEmpty();
    const int available = pair ? (picture.width() - margin) / 2 : picture.width();
    for (auto card : {left, right}) {
        if (card->description().isEmpty() || available < 60) {
            card->hide();
            continue;
        }
        card->rightSide = card == right;
        QFontMetrics metrics(trackFont(card->font(), h));
        const int natural = qMax(metrics.horizontalAdvance(card->artist), metrics.horizontalAdvance(card->title));
        const int width = qMin(available, qBound(3 * h, natural + h + margin * 2, 6 * h));
        card->resize(width, h);
        card->move(card == left ? picture.left() : picture.right() - width + 1, picture.bottom() - h + 1);
        card->show();
    }
    // Lift both cards together only while the floating controls need their space.
    if (!toolbar.isEmpty() &&
        (left->geometry().intersects(toolbar) || (pair && right->geometry().intersects(toolbar)))) {
        for (auto card : {left, right})
            card->move(card->x(), toolbar.top() - margin - h);
    }
}

void TrackCard::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto &theme = mixerTheme();
    const QColor text = theme.highContrast ? QColor(Qt::white) : theme.icon;
    const QColor accent = theme.highContrast ? text : theme.accent;
    auto backdrop = theme.window.background;
    backdrop.setAlpha(theme.highContrast ? 250 : 224);
    const int h = height(), pad = h / 8;
    const bool withCover = width() >= h * 2;
    const int inset = withCover ? h / 2 : 0;
    p.setBrush(backdrop);
    auto border = text;
    border.setAlpha(50);
    p.setPen(border);
    const QRectF plate(rightSide ? .5 : inset + .5, pad + .5, width() - inset - 1, h - 2 * pad - 1);
    p.drawRoundedRect(plate, pad + 2, pad + 2);

    if (withCover) {
        // Project a square sleeve toward the middle of the picture. The
        // camera distance scales with the widget so the tilt stays constant.
        const int side = rightSide ? -1 : 1;
        QMatrix4x4 pose;
        pose.rotate(-3.f * side, 0, 0, 1);
        pose.rotate(19.f * side, 0, 1, 0);
        pose.rotate(-5.f, 1, 0, 0);
        const qreal half = h * .407;
        const QRectF face(-half, -half, 2 * half, 2 * half);
        QPainterPath sleeve;
        sleeve.addRoundedRect(face, h * .055, h * .055);
        p.save();
        p.translate(rightSide ? width() - h * .5 : h * .5, h * .5);
        p.setWorldTransform(pose.toTransform(h * 2.2f), true);
        p.fillPath(sleeve.translated(-side * h * .037, h * .035), QColor(0, 0, 0, 125));
        p.fillPath(sleeve.translated(-side * h * .029, h * .009), theme.window.slider.darker(180));
        p.setClipPath(sleeve);
        const auto image = art->image();
        p.fillRect(face, theme.window.control);
        if (!image.isNull()) {
            const int size = qMin(image.width(), image.height());
            p.drawImage(face, image, QRectF((image.width() - size) / 2, (image.height() - size) / 2, size, size));
        } else {
            p.save();
            p.setBrush(accent);
            p.setPen(Qt::NoPen);
            p.scale(h / 60., h / 60.);
            p.drawEllipse(QPointF(-7, 8), 5, 4);
            p.drawEllipse(QPointF(7, 5), 5, 4);
            p.fillRect(-5, -9, 3, 17, accent);
            p.fillRect(9, -12, 3, 17, accent);
            p.drawPolygon(QPolygonF{{-5, -9}, {12, -12}, {12, -6}, {-5, -3}});
            p.restore();
        }
        QLinearGradient gloss(-side * half, -half, side * half, half);
        gloss.setColorAt(0, QColor(255, 255, 255, 55));
        gloss.setColorAt(.42, Qt::transparent);
        gloss.setColorAt(1, QColor(0, 0, 0, 40));
        p.fillRect(face, gloss);
        p.strokePath(sleeve, QPen(QColor(255, 255, 255, 105), 1.5));
        p.restore();
    }
    const int room = width() - (withCover ? h : pad) - pad - 4;
    const int x = !withCover || rightSide ? pad + 2 : h + 2;
    const auto alignment = Qt::AlignVCenter | (rightSide ? Qt::AlignRight : Qt::AlignLeft);
    const auto by = artist.isEmpty() || title.isEmpty() ? playerName : artist;
    const int middle = h / 2 - 2;
    if (!by.isEmpty()) {
        auto font = this->font();
        font.setPixelSize(qRound(h * .17));
        font.setWeight(QFont::Medium);
        p.setFont(font);
        p.setPen(accent);
        p.drawText(QRect(x, pad + 3, room, middle - pad - 3), alignment,
                   p.fontMetrics().elidedText(by, Qt::ElideRight, room));
    }
    p.setFont(trackFont(font(), h));
    p.setPen(text);
    const int top = by.isEmpty() ? pad : middle - 2;
    p.drawText(QRect(x, top, room, h - top - pad - 4), alignment,
               p.fontMetrics().elidedText(title.isEmpty() ? artist : title, Qt::ElideRight, room));
}
} // namespace Viz
