#include "visual_track.h"
#include "mixer_theme.h"
#include "visual_art.h"
#include "visual_track_motion.h"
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

TrackOverlay::TrackOverlay(QWidget *parent) : QWidget(parent), art(new CoverArt(this)) {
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

bool TrackOverlay::setTrack(const Player &player, TrackStyle next) {
    const bool cover = next == TrackStyle::StaticCover || next == TrackStyle::FlyingCover;
    const auto nextUrl = cover ? player.artUrl : QUrl{};
    const auto name = (player.identity.isEmpty() ? player.desktopEntry : player.identity).left(80).simplified();
    const auto by = player.artist.left(256).simplified();
    const auto song = player.title.left(512).simplified();
    if (style == next && playerName == name && artist == by && title == song && url == nextUrl)
        return false;
    // Some players replace the contents of one local cover file on every song.
    if (url.isLocalFile() && url == nextUrl && (artist != by || title != song))
        art->setUrl({});
    playerName = name;
    artist = by;
    title = song;
    style = next;
    roll = yaw = pitch = lift = 0;
    scale = 1;
    url = nextUrl;
    setAccessibleName(description());
    setAccessibleDescription(playerName);
    art->setUrl(url);
    update();
    return true;
}

void TrackOverlay::setMotion(float time, float level, float beat) {
    if (style != TrackStyle::FlyingCover || isHidden())
        return;
    const int h = coverWidth();
    if (!h)
        return;
    const TrackMotion motion(time, beat, rightSide);
    // Keep the tilt shallow. A beat lifts the cover a little farther than
    // the lettering, then the audio envelope eases both back into place.
    roll = 1.55f * motion.tilt + (rightSide ? -.65f : .65f) * beat;
    yaw = 6.f * (motion.depth - .5f) - 1.4f * beat;
    // A quarter-cycle offset from the horizontal turn traces a small oval.
    pitch = 2.f * std::sin(motion.phase);
    lift = .0042f * (motion.lift - 1.f) + .011f * beat + .003f * level;
    scale = .975f + .02f * motion.depth + .009f * level + .017f * beat;
    update(rightSide ? width() - h : 0, 0, h, height());
}

int TrackOverlay::coverWidth() const {
    if (style == TrackStyle::Flying || width() < 112)
        return 0;
    return qMin(height(), width() * 2 / 5);
}

// The GPU layer and the static text share one rectangle in view coordinates.
QRect TrackOverlay::titleArea() const {
    return geometry().adjusted(rightSide ? 0 : coverWidth(), 0, rightSide ? -coverWidth() : 0, 0);
}

QString TrackOverlay::flyingTitle() const {
    if (isHidden() || (style != TrackStyle::Flying && style != TrackStyle::FlyingCover))
        return {};
    return trackLabel(artist, title, "\n");
}

void TrackOverlay::arrange(TrackOverlay *left, TrackOverlay *right, QRect picture, QRect toolbar) {
    // Size both corners from the visible canvas, including maximized tabs.
    // Limit growth in portrait windows so two labels still fit side by side.
    const int h = qBound(80, qMin(qRound(picture.height() * .12), picture.width() / 7), 288);
    const int margin = qMin(h / 5, 24);
    picture.adjust(margin, margin, -margin, -margin);
    const bool pair = !right->description().isEmpty();
    const int available = pair ? (picture.width() - margin) / 2 : picture.width();
    for (auto overlay : {left, right}) {
        if (overlay->style == TrackStyle::Off || overlay->description().isEmpty() || available < 60) {
            overlay->hide();
            continue;
        }
        overlay->rightSide = overlay == right;
        QFontMetrics metrics(trackFont(overlay->font(), h));
        const int natural =
            qMax(metrics.horizontalAdvance(overlay->artist), metrics.horizontalAdvance(overlay->title));
        const int cover = overlay->style == TrackStyle::Flying ? 0 : h;
        const int label = qBound(2 * h, natural + margin * 2, 5 * h);
        const int width = qMin(available, cover + label);
        overlay->resize(width, h);
        overlay->move(overlay == left ? picture.left() : picture.right() - width + 1, picture.bottom() - h + 1);
        overlay->show();
    }
    // Move the artwork and text together when the toolbar needs their space.
    if (!toolbar.isEmpty() &&
        (left->geometry().intersects(toolbar) || (pair && right->geometry().intersects(toolbar)))) {
        for (auto overlay : {left, right})
            overlay->move(overlay->x(), toolbar.top() - margin - h);
    }
}

void TrackOverlay::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto &theme = mixerTheme();
    const QColor text = theme.highContrast ? QColor(Qt::white) : theme.icon;
    const QColor accent = theme.highContrast ? text : theme.accent;
    const int h = coverWidth();
    if (h) {
        // Project a square sleeve toward the middle of the picture. The
        // camera distance scales with the widget so the tilt stays constant.
        const int side = rightSide ? -1 : 1;
        QMatrix4x4 pose;
        pose.rotate(-3.f * side + roll, 0, 0, 1);
        pose.rotate((19.f + yaw) * side, 0, 1, 0);
        pose.rotate(-5.f + pitch, 1, 0, 0);
        pose.scale(scale);
        const qreal half = h * .407;
        const QRectF face(-half, -half, 2 * half, 2 * half);
        QPainterPath sleeve;
        sleeve.addRoundedRect(face, h * .055, h * .055);
        p.save();
        p.translate(rightSide ? width() - h * .5 : h * .5, height() * .5 - h * lift);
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
        // Move the soft edge of the reflection with the sleeve's orientation.
        gloss.setColorAt(.42 + .031 * pitch - .017 * yaw, Qt::transparent);
        gloss.setColorAt(1, QColor(0, 0, 0, 40));
        p.fillRect(face, gloss);
        p.strokePath(sleeve, QPen(QColor(255, 255, 255, 105), 1.5));
        p.restore();
    }
    if (style != TrackStyle::StaticCover)
        return;

    // Outline individual glyphs for contrast without covering the visual.
    const auto area = titleArea().translated(-pos()).adjusted(4, 0, -4, 0);
    const auto by = artist.isEmpty() || title.isEmpty() ? playerName : artist;
    auto drawLine = [&](const QString &line, QFont font, int center, QColor color) {
        const QFontMetrics fm(font);
        const auto value = fm.elidedText(line, Qt::ElideRight, area.width());
        const int x = rightSide ? area.right() - fm.horizontalAdvance(value) : area.left();
        const QPoint baseline(x, center + (fm.ascent() - fm.descent()) / 2);
        QPainterPath glyphs;
        glyphs.addText(baseline, font, value);
        const qreal outline = qBound(3., height() * .024, 6.);
        p.strokePath(glyphs, QPen(QColor(0, 0, 0, 210), outline, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setFont(font);
        p.setPen(color);
        p.drawText(baseline, value);
    };
    if (!by.isEmpty()) {
        auto small = font();
        small.setPixelSize(qRound(height() * .17));
        small.setWeight(QFont::Medium);
        drawLine(by, small, height() * .36, accent);
    }
    drawLine(title.isEmpty() ? artist : title, trackFont(font(), height()), height() * (by.isEmpty() ? .5 : .63),
             text);
}
} // namespace Viz
