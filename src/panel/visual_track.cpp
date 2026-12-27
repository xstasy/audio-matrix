#include "visual_track.h"
#include "mixer_theme.h"
#include "visual_art.h"
#include <QPainter>
#include <QPainterPath>

namespace Viz {
namespace {
QFont trackFont(QFont font, int height) {
    font.setPixelSize(qRound(height * .245));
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

QString trackLabel(const QString &artist, const QString &title) {
    if (artist.isEmpty() || title.isEmpty())
        return artist + title;
    return artist + " – " + title;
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
    const int h = qBound(60, picture.height() / 15, 92);
    const int margin = h / 5;
    picture.adjust(margin, margin, -margin, -margin);
    const bool pair = !right->description().isEmpty();
    const int available = pair ? (picture.width() - margin) / 2 : picture.width();
    for (auto card : {left, right}) {
        if (card->description().isEmpty() || available < 60) {
            card->hide();
            continue;
        }
        QFontMetrics metrics(trackFont(card->font(), h));
        const int natural =
            qMax(metrics.horizontalAdvance(card->description()), metrics.horizontalAdvance(card->playerName));
        const int width = qMin(available, qBound(3 * h, natural + h + margin * 2, 7 * h));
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
    p.setBrush(backdrop);
    auto border = text;
    border.setAlpha(50);
    p.setPen(border);
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), pad + 3, pad + 3);

    int x = pad + 3;
    if (width() >= h * 2 + 20) {
        const QRect cover(pad, pad, h - pad * 2, h - pad * 2);
        QPainterPath clip;
        clip.addRoundedRect(cover, pad, pad);
        p.save();
        p.setClipPath(clip);
        const auto image = art->image();
        if (!image.isNull()) {
            const int size = qMin(image.width(), image.height());
            p.drawImage(cover, image, QRect((image.width() - size) / 2, (image.height() - size) / 2, size, size));
        } else {
            p.fillRect(cover, theme.window.control);
            p.setBrush(accent);
            p.setPen(Qt::NoPen);
            p.translate(cover.center());
            p.scale(h / 60., h / 60.);
            p.drawEllipse(QPointF(-7, 8), 5, 4);
            p.drawEllipse(QPointF(7, 5), 5, 4);
            p.fillRect(-5, -9, 3, 17, accent);
            p.fillRect(9, -12, 3, 17, accent);
            p.drawPolygon(QPolygonF{{-5, -9}, {12, -12}, {12, -6}, {-5, -3}});
        }
        p.restore();
        x = cover.right() + 1 + pad + 3;
    }
    const int room = width() - x - pad - 4;
    const int midpoint = h / 2;
    if (!playerName.isEmpty()) {
        auto font = this->font();
        font.setPixelSize(qRound(h * .20));
        font.setWeight(QFont::Medium);
        p.setFont(font);
        p.setPen(accent);
        p.drawText(QRect(x, pad, room, midpoint - pad), Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(playerName, Qt::ElideRight, room));
    }
    p.setFont(trackFont(font(), h));
    p.setPen(text);
    const auto metrics = p.fontMetrics();
    const auto line = description();
    const auto top = playerName.isEmpty() ? 0 : midpoint - 2;
    const QRect lineRect(x, top, room, h - top - (top ? pad : 0));
    if (metrics.horizontalAdvance(line) > room && !artist.isEmpty() && !title.isEmpty() && room >= 90) {
        const auto by = metrics.elidedText(artist, Qt::ElideRight, room * 2 / 5) + " – ";
        p.drawText(lineRect, Qt::AlignVCenter | Qt::AlignLeft,
                   by + metrics.elidedText(title, Qt::ElideRight, room - metrics.horizontalAdvance(by)));
    } else {
        p.drawText(lineRect, Qt::AlignVCenter | Qt::AlignLeft, metrics.elidedText(line, Qt::ElideRight, room));
    }
}
} // namespace Viz
