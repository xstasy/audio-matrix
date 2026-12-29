#include "visualizer.h"
#include "audio_session.h"
#include "mixer_theme.h"
#include "visual_canvas.h"
#include "visual_track.h"
#include "visual_art.h"
#include <QQuickItem>
#include <QtWidgets>
#include <QtTest/QTest>

#define CHECK(expr)                                                                                               \
    do {                                                                                                          \
        if (!(expr)) {                                                                                            \
            fprintf(stderr, "Visualizer check failed at %d: %s\n", __LINE__, #expr);                              \
            return 1;                                                                                             \
        }                                                                                                         \
    } while (false)

namespace {
void settle() {
    QTest::qWait(70);
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
void capture(QWidget *widget, QString name) {
    const auto path = qEnvironmentVariable("MATRIX_VISUAL_TEST_IMAGES");
    if (!path.isEmpty())
        widget->grab().save(path + "/ui-" + name + ".png");
}
bool themedPanel(QWidget *view, const QString &id) {
    // Sample padding inside the frame, clear of its border and contents.
    bool visible = false;
    for (auto frame : view->findChildren<QFrame *>(id)) {
        if (frame->isVisible()) {
            visible = true;
            const auto image = frame->grab().toImage();
            if (image.pixelColor(qRound(3 * image.devicePixelRatio()), image.height() / 2) !=
                mixerTheme().window.background)
                return false;
        }
    }
    return visible;
}
int checkFavorites(QWidget *page, QLineEdit *search) {
    auto list = page->findChild<QListWidget *>("visualList");
    CHECK(list && list->count() == Viz::catalog().size());
    auto shuffle = page->findChild<QPushButton *>("visualToggleShuffle");
    CHECK(shuffle && !shuffle->isEnabled() && !shuffle->isChecked());
    auto star = [&](QString name) {
        auto matches = list->findItems(name, Qt::MatchFixedString);
        if (matches.size() != 1)
            return false;
        list->scrollToItem(matches.first());
        const auto y = list->visualItemRect(matches.first()).center().y();
        QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, {list->viewport()->width() - 15, y});
        return true;
    };
    auto drag = [&](int from, int to, bool cancel = false) {
        const auto start = list->visualItemRect(list->item(from)).center();
        const auto target = list->visualItemRect(list->item(to));
        const QPoint end(start.x(), from > to ? target.top() + 2 : target.bottom() - 2);
        QTest::mousePress(list->viewport(), Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(list->viewport(), end);
        if (cancel)
            QTest::keyClick(list, Qt::Key_Escape);
        QTest::mouseRelease(list->viewport(), Qt::LeftButton, Qt::NoModifier, end);
    };
    search->setText("Meter");
    CHECK(star("Peak Meter"));
    CHECK(!shuffle->isEnabled());
    CHECK(page->findChild<QPushButton *>("visualBrowser")->text() == "Galaxy");
    search->clear();
    CHECK(star("Galaxy") && star("VU Meter"));
    CHECK(shuffle->isEnabled());
    list->scrollToTop();
    CHECK(list->item(0)->text() == "Peak Meter" && list->item(1)->text() == "Galaxy");
    CHECK(list->item(2)->text() == "VU Meter" && list->count() == Viz::catalog().size());
    drag(2, 0, true);
    CHECK(list->item(0)->text() == "Peak Meter");
    drag(2, 0);
    CHECK(list->item(0)->text() == "VU Meter" && list->item(2)->text() == "Galaxy");
    drag(0, 2);
    CHECK(list->item(2)->text() == "VU Meter");
    search->setText("Meter");
    drag(0, 1);
    search->clear();
    CHECK(list->item(0)->text() == "VU Meter" && list->item(1)->text() == "Galaxy");
    CHECK(list->item(2)->text() == "Peak Meter" && list->currentRow() == 1);
    QTest::keyClick(list, Qt::Key_Up, Qt::AltModifier);
    CHECK(list->currentRow() == 0 && list->currentItem()->text() == "Galaxy");
    QTest::keyClick(list, Qt::Key_Space);
    CHECK(list->item(0)->text() == "VU Meter" && list->currentItem()->text() == "Galaxy");
    QTest::keyClick(list, Qt::Key_Space);
    CHECK(list->currentRow() == 2);
    CHECK(star("Peak Meter"));
    CHECK(list->item(1)->text() == "Galaxy" && list->item(2)->text() == Viz::catalog().first().name);
    CHECK(list->findItems("Peak Meter", Qt::MatchFixedString).size() == 1);
    capture(page, "favorites");
    return 0;
}

int checkNavigation(QTabWidget &tabs, Viz::Page *page, QWidget *view) {
    auto title = page->findChild<QPushButton *>("visualBrowser");
    auto search = page->findChild<QLineEdit *>("visualSearch");
    auto list = page->findChild<QListWidget *>("visualList");
    CHECK(title && search && list && search->isVisible() && title->text() == "Galaxy");
    CHECK(QTest::qWaitForWindowActive(&tabs));
    search->setFocus();
    search->setText("Galaxy");
    QTest::keyClick(search, Qt::Key_Down);
    CHECK(search->hasFocus() && !page->stepVisual(1) && title->text() == "Galaxy");
    QTest::keyClick(view, Qt::Key_Escape);
    CHECK(!search->isVisible() && view->hasFocus());
    QTest::keyClick(view, Qt::Key_Up, Qt::ControlModifier);
    QTest::keyClick(view, Qt::Key_MediaNext);
    QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier, {}, true);
    QApplication::sendEvent(view, &repeat);
    CHECK(!page->stepVisual(0) && title->text() == "Galaxy");

    // The hidden search is kept, but stepping uses the entire favorites-first list.
    QTest::keyClick(view, Qt::Key_Up);
    CHECK(view->hasFocus() && title->text() == "VU Meter" && !search->isVisible());
    CHECK(list->currentRow() == -1 && search->text() == "Galaxy");
    search->clear();
    tabs.tabBar()->setFocus();
    QTest::keyClick(tabs.tabBar(), Qt::Key_Up);
    CHECK(tabs.tabBar()->hasFocus() && list->currentRow() == list->count() - 1);
    CHECK(page->stepVisual(1) && list->currentRow() == 0);
    QTest::keyClick(tabs.tabBar(), Qt::Key_Down);
    CHECK(title->text() == "Galaxy" && !search->isVisible());
    tabs.setCurrentIndex(0);
    CHECK(!page->stepVisual(-1));
    tabs.setCurrentWidget(page);
    view->setFocus();
    title->click();
    CHECK(search->isVisible());
    return 0;
}

int checkShuffle(QTabWidget &tabs, Viz::Page *page) {
    auto canvas = static_cast<Viz::Canvas *>(page->findChild<QQuickWidget *>());
    auto toggle = page->findChild<QPushButton *>("visualToggleShuffle");
    auto title = page->findChild<QPushButton *>("visualBrowser");
    auto settings = page->findChild<QPushButton *>("visualSettings");
    auto search = page->findChild<QLineEdit *>("visualSearch");
    auto list = page->findChild<QListWidget *>("visualList");
    CHECK(canvas && toggle && title && settings && search && list);
    CHECK(title->text() == "Galaxy" && !canvas->transitioning());
    search->setText("Galaxy");
    settings->click();
    auto shuffle = page->findChild<QCheckBox *>("visualShuffle");
    auto interval = page->findChild<QSpinBox *>("visualShuffleInterval");
    auto fade = page->findChild<QDoubleSpinBox *>("visualShuffleFade");
    CHECK(shuffle && interval && fade && !shuffle->isChecked());
    CHECK(interval->value() == 30 && fade->value() == 5.);
    interval->setValue(5);
    fade->setValue(2.5);
    shuffle->click();
    CHECK(toggle->isChecked());
    capture(page, "shuffle");
    tabs.setCurrentIndex(0);
    QTest::qWait(5200);
    CHECK(title->text() == "Galaxy" && !canvas->transitioning());
    tabs.setCurrentWidget(page);
    settle();
    QDialog dialog(page);
    dialog.setModal(true);
    dialog.show();
    CHECK(!page->stepVisual(1));
    QTest::qWait(5200);
    CHECK(title->text() == "Galaxy" && !canvas->transitioning());
    dialog.close();
    CHECK(QTest::qWaitFor([&] { return canvas->transitioning(); }, 1500));
    CHECK(title->text() == "VU Meter" && list->currentRow() == -1);
    page->findChild<QPushButton *>("visualDetach")->click();
    settle();
    QPointer<QWidget> window;
    for (auto widget : QApplication::topLevelWidgets())
        if (widget->objectName() == "visualView" && widget->isVisible())
            window = widget;
    CHECK(window);
    auto remote = static_cast<Viz::Canvas *>(window->findChild<QQuickWidget *>());
    CHECK(!canvas->transitioning() && remote && remote->transitioning());
    auto other = window->findChild<QPushButton *>("visualToggleShuffle");
    CHECK(other && other->isChecked());
    fade = window->findChild<QDoubleSpinBox *>("visualShuffleFade");
    CHECK(fade && fade->value() == 2.5);
    fade->setValue(1.5);
    CHECK(page->findChild<QDoubleSpinBox *>("visualShuffleFade")->value() == 1.5);
    window->close();
    settle();
    CHECK(!window && canvas->transitioning());
    CHECK(QTest::qWaitFor([&] { return !canvas->transitioning(); }, 3500));
    CHECK(title->text() == "VU Meter");
    QElapsedTimer hold;
    hold.start();
    CHECK(QTest::qWaitFor([&] { return canvas->transitioning(); }, 6200));
    CHECK(hold.elapsed() >= 4800 && title->text() == "Galaxy");
    // Disabling stops future draws, leaving the current fade to complete.
    toggle->click();
    CHECK(!page->findChild<QCheckBox *>("visualShuffle")->isChecked() && canvas->transitioning());
    CHECK(QTest::qWaitFor([&] { return !canvas->transitioning(); }, 2300));
    search->clear();
    CHECK(list->currentItem() && list->currentItem()->text() == "Galaxy");
    title->click();
    settle();
    CHECK(search->isVisible());
    // Enabling from a nonfavorite goes straight into a fade. Picking
    // another visual by hand cancels it and resets the interval.
    auto row = [&](const QString &name) { return list->findItems(name, Qt::MatchFixedString).first(); };
    list->setCurrentItem(row("Peak Meter"));
    toggle->click();
    CHECK(QTest::qWaitFor([&] { return canvas->transitioning(); }, 1200));
    CHECK(title->text() == "Galaxy" || title->text() == "VU Meter");
    list->setCurrentItem(row("Oscilloscope"));
    CHECK(!canvas->transitioning() && title->text() == "Oscilloscope");
    toggle->click();
    return 0;
}

int checkTracks(Viz::Page *page, QWidget *view, const QString &captureName) {
    auto left = static_cast<Viz::TrackOverlay *>(view->findChild<QWidget *>("visualTrackLeft"));
    auto right = static_cast<Viz::TrackOverlay *>(view->findChild<QWidget *>("visualTrackRight"));
    auto tools = view->findChild<QWidget *>("visualTools");
    CHECK(left && right && tools && !left->isVisible() && !right->isVisible());
    QImage cover(120, 120, QImage::Format_RGB32);
    cover.fill(QColor("#453e90"));
    QPainter painter(&cover);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#ffae66"));
    painter.drawEllipse(29, 17, 62, 62);
    painter.setBrush(QColor("#241638"));
    painter.drawEllipse(-20, 62, 167, 90);
    painter.end();
    QBuffer bytes;
    CHECK(bytes.open(QIODevice::WriteOnly) && cover.save(&bytes, "PNG"));
    Viz::Player first{"a",
                      "Music",
                      {},
                      "Summer Tides",
                      "After Hours",
                      QUrl::fromEncoded("data:image/png;base64," + bytes.data().toBase64())};
    Viz::Player second{"b", "Radio", {}, "Evening Signal", "Night Drive", {}};
    using Style = Viz::TrackStyle;
    CHECK(left->setTrack(first, Style::FlyingCover) && !left->setTrack(first, Style::FlyingCover));
    // Exercise the actual overlay-to-canvas mapping in both windows.
    const auto arrange = [&] {
        page->refreshTheme();
        settle();
    };
    arrange();
    CHECK(left->isVisible() && !right->isVisible() && left->testAttribute(Qt::WA_TransparentForMouseEvents));
    CHECK(left->accessibleName() == "Summer Tides – After Hours");
    auto art = left->findChild<Viz::CoverArt *>();
    CHECK(art && QTest::qWaitFor([&] { return !art->image().isNull(); }, 1500));
    CHECK(art->image().pixelColor(60, 48) == cover.pixelColor(60, 48));
    right->setTrack(second, Style::FlyingCover);
    arrange();
    CHECK(right->isVisible() && !left->geometry().intersects(right->geometry()));
    CHECK(left->x() < 30 && right->geometry().right() > view->width() - 30);
    CHECK(left->y() == right->y());
    if (tools->isVisible()) {
        CHECK(!tools->geometry().intersects(left->geometry()) && !tools->geometry().intersects(right->geometry()));
        if (!view->isWindow())
            QTest::keyClick(view, Qt::Key_Escape);
    }
    CHECK(left->geometry().bottom() > view->height() - 30);
    CHECK(left->flyingTitle() == "Summer Tides\nAfter Hours");
    CHECK(right->flyingTitle() == "Evening Signal\nNight Drive");
    CHECK(Viz::trackLabel({}, second.title, "\n") == second.title);
    CHECK(Viz::trackLabel(first.artist, {}, "\n") == first.artist);
    CHECK(left->titleArea().left() > left->x() && left->titleArea().right() == left->geometry().right());
    CHECK(right->titleArea().right() < right->geometry().right() && right->titleArea().left() == right->x());
    CHECK(!right->titleArea().intersects(left->titleArea()));
    const auto renderTrack = [](Viz::TrackOverlay *track, float time, float level, float beat) {
        track->setMotion(time, level, beat);
        QImage image(track->size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        track->render(&image, {}, {}, QWidget::DrawChildren);
        return image;
    };
    const auto paintedBounds = [](const QImage &image) {
        QRect bounds;
        for (int y = 0; y < image.height(); ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x)
                if (qAlpha(row[x]))
                    bounds |= QRect(x, y, 1, 1);
        }
        return bounds;
    };
    // Test the loaded sleeve and the fallback icon at fixed phases, independent of the render timer.
    for (auto track : {left, right}) {
        const auto geometry = track->geometry();
        const auto title = track->titleArea();
        const auto area = title.translated(-track->pos());
        const int side = track->width() - area.width();
        const QPoint center(track == left ? side / 2 : track->width() - side / 2, area.center().y());
        const auto start = renderTrack(track, 0.f, .35f, 0.f);
        const auto drift = renderTrack(track, 2.8f, .35f, 0.f);
        const auto pulse = renderTrack(track, 2.8f, 1.f, 1.f);
        // Sample the forward and backward extremes of the 3D turn. The two
        // corners have different phase offsets but the same range of travel.
        const float offset = track == right ? 1.75f : 0.f;
        const auto forward = renderTrack(track, (float(2.5 * M_PI) - offset) / .98f, .35f, 0.f);
        const auto back = renderTrack(track, (float(1.5 * M_PI) - offset) / .98f, .35f, 0.f);
        CHECK(forward != back);
        CHECK(start != drift && drift != pulse);
        CHECK(track->geometry() == geometry && track->titleArea() == title);
        for (const auto &image : {start, drift, pulse, forward, back}) {
            const auto sleeve = paintedBounds(image);
            CHECK(qAlpha(image.pixel(center)) > 0 && !sleeve.intersects(area));
            CHECK((sleeve.center() - center).manhattanLength() < side / 8);
            CHECK(sleeve.width() >= side * .7 && sleeve.width() < side);
        }
    }
    settle();
    capture(view, captureName + "-combined");
    // Reveal the center controls, then hide both covers and both GPU labels in one click.
    QTest::mouseClick(view, Qt::LeftButton, {}, view->rect().center());
    auto toggle = tools->findChild<QPushButton *>("visualToggleTracks");
    auto style = view->findChild<QComboBox *>("visualNowPlaying");
    CHECK(toggle && toggle->isVisible() && toggle->isChecked() && style);
    const int previous = style->currentIndex();
    CHECK(previous != int(Style::Off));
    capture(view, captureName + "-controls");
    QTest::mouseClick(toggle, Qt::LeftButton);
    CHECK(!toggle->isChecked() && style->currentIndex() == int(Style::Off));
    left->setMotion(4.f, 1.f, 1.f);
    right->setMotion(4.f, 1.f, 1.f);
    CHECK(left->isHidden() && right->isHidden() && art->image().isNull());
    CHECK(left->flyingTitle().isEmpty() && right->flyingTitle().isEmpty());
    QTest::mouseClick(toggle, Qt::LeftButton);
    CHECK(toggle->isChecked() && style->currentIndex() == previous);
    left->setTrack(first, Style::StaticCover);
    right->setTrack(second, Style::StaticCover);
    arrange();
    CHECK(left->flyingTitle().isEmpty() && right->flyingTitle().isEmpty());
    for (auto track : {left, right}) {
        const auto still = renderTrack(track, 0.f, 0.f, 0.f);
        const auto secondStill = renderTrack(track, 2.8f, 1.f, 1.f);
        // Qt's glyph edge rasterization can vary on the first draw. Compare
        // every sleeve pixel independently from the adjacent text.
        const int side = track->width() - track->titleArea().width();
        const QRect sleeve(track == left ? 0 : track->width() - side, 0, side, track->height());
        CHECK(side > 0 && still.copy(sleeve) == secondStill.copy(sleeve));
    }
    capture(view, captureName);
    // A maximized 4K tab at 110% desktop scaling, then native fullscreen.
    for (const QSize size : {QSize(3491, 1890), QSize(3840, 2160)}) {
        const QRect picture(QPoint(), size);
        Viz::TrackOverlay::arrange(left, right, picture, {});
        CHECK(left->titleArea().left() - left->x() >= 220);
        CHECK(right->geometry().right() - right->titleArea().right() >= 220);
        CHECK(left->titleArea().height() >= 220 && left->height() == right->height());
        CHECK(picture.contains(left->geometry()) && picture.contains(right->geometry()));
        CHECK(!left->geometry().intersects(right->geometry()));
    }
    Viz::TrackOverlay::arrange(left, right, QRect(0, 0, 1920, 1080), {});
    CHECK(left->height() >= 120 && left->height() <= 145);
    Viz::TrackOverlay::arrange(left, right, QRect(0, 0, 960, 540), {});
    CHECK(left->height() == 80 && right->height() == 80);
    left->setTrack(first, Style::Flying);
    arrange();
    CHECK(art->image().isNull() && left->titleArea() == left->geometry());
    CHECK(paintedBounds(renderTrack(left, 2.8f, 1.f, 1.f)).isEmpty());
    Viz::TrackOverlay::arrange(left, right, QRect(20, 10, 330, 310), {});
    CHECK(left->width() < 165 && !left->geometry().intersects(right->geometry()));
    left->setTrack({}, Style::Off);
    right->setTrack({}, Style::Off);
    arrange();
    CHECK(!left->isVisible() && !right->isVisible() && art->image().isNull());
    QTest::mouseMove(view, QPoint(8, 8));
    return 0;
}
// Count scene graph updates without grabFramebuffer or QTest::qWait
// in the sample interval. Both interfere with high-frequency scheduling.
bool checkDisplay(QWidget *window, QSize &pixels) {
    if (!qEnvironmentVariableIsSet("MATRIX_VISUAL_CHECK_OUTPUT"))
        return true;
    auto *canvas = window->findChild<QQuickWidget *>();
    auto *label = window->findChild<QLabel *>("visualRateDetail");
    if (!canvas || !label)
        return false;
    int frames = 0;
    QEventLoop loop;
    QObject::connect(canvas->quickWindow(), &QQuickWindow::afterRendering, &loop, [&] { ++frames; });
    QElapsedTimer duration;
    duration.start();
    QTimer::singleShot(500, Qt::PreciseTimer, &loop, &QEventLoop::quit);
    loop.exec();
    auto display = window->screen();
    const auto elapsed = duration.elapsed();
    pixels = canvas->grabFramebuffer().size();
    fprintf(stderr, "%s %.2f Hz, %s, %d frames in %lld ms, framebuffer %d × %d\n", qPrintable(display->name()),
            display->refreshRate(), qPrintable(label->text()), frames, (long long)elapsed, pixels.width(), pixels.height());
    return !pixels.isEmpty() && frames > 0 &&
           label->text() == QString("High · Match display · %1 Hz").arg(display->refreshRate(), 0, 'g', 5);
}
} // namespace

int main(int argc, char **argv) {
    if (!qEnvironmentVariableIsSet("DISPLAY") && !qEnvironmentVariableIsSet("WAYLAND_DISPLAY"))
        return 77;
    QTemporaryDir config;
    CHECK(config.isValid());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, config.path());
    QSettings::setPath(QSettings::NativeFormat, QSettings::SystemScope, config.path());
    QApplication app(argc, argv);
    Viz::Canvas::configureGraphics();
    AudioSession audio; // Never connect this UI test to the host audio server.
    QTabWidget tabs;
    tabs.setStyleSheet("QWidget { background:#15161a;color:#f1f1f6;font:10pt 'Noto Sans'; }");
    tabs.setWindowTitle("Audio Matrix isolated window test");
    tabs.addTab(new QWidget, "Mixer");
    auto page = new Viz::Page(&audio);
    auto canvas = page->findChild<QQuickWidget *>();
    CHECK(canvas && canvas->rootObject());
    QPointer<QQuickItem> root = canvas->rootObject();
    // Match startup: reparent the hidden page before the first source sync.
    tabs.addTab(page, "Visualizer");
    CHECK(root && canvas->rootObject() == root && root->window() == canvas->quickWindow());
    page->setSources({{"voice_out", "Voice Mic", 0, {}},
                      {"bus_aux", "Aux", 1, {"A0"}},
                      {"bus_media", "Media", 2, {"A0"}},
                      {"A0", "A0", 3, {}}});
    tabs.resize(1040, 654);
    tabs.show();
    tabs.setCurrentWidget(page);
    settle();
    auto view = page->findChild<QWidget *>("visualView");
    CHECK(view);
    const auto click = [&](QString id) {
        auto b = page->findChild<QPushButton *>(id);
        if (!b || !b->isVisible())
            return false;
        QTest::mouseClick(b, Qt::LeftButton);
        settle();
        return true;
    };
    CHECK(canvas->isVisible() && canvas->width() == view->width());
    CHECK(root && root->size().toSize() == canvas->size());
    CHECK(!canvas->grabFramebuffer().isNull());
#if QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
    if (app.platformName().startsWith("wayland") && !qEnvironmentVariableIsSet("QSG_RHI_BACKEND") &&
        !qEnvironmentVariableIsSet("QT_QUICK_BACKEND"))
        CHECK(canvas->quickWindow()->rendererInterface()->graphicsApi() == QSGRendererInterface::OpenGL);
#endif
    CHECK(page->findChildren<QQuickWidget *>().size() == 1);
    int renders = 0;
    QObject::connect(canvas->quickWindow(), &QQuickWindow::afterRendering, canvas, [&] { ++renders; });
    capture(page, "home");
    CHECK(checkTracks(page, view, "tracks") == 0);
    QContextMenuEvent event(QContextMenuEvent::Mouse, view->rect().center(),
                            view->mapToGlobal(view->rect().center()));
    QApplication::sendEvent(view, &event);
    auto aux = page->findChild<QCheckBox *>("visualInput_bus_aux");
    auto media = page->findChild<QCheckBox *>("visualInput_bus_media");
    CHECK(aux && media && aux->isChecked() && !media->isChecked());
    auto mode = page->findChild<QComboBox *>("visualLevelMode");
    auto custom = page->findChild<QCheckBox *>("visualOverride");
    CHECK(mode && custom && mode->count() == 3);
    custom->click();
    mode->setCurrentIndex(2);
    emit mode->activated(2);
    settle();
    auto gains = page->findChild<QWidget *>("visualMix")->findChildren<QDoubleSpinBox *>();
    const auto selected = std::find_if(gains.cbegin(), gains.cend(), [](auto box) { return box->isEnabled(); });
    CHECK(selected != gains.cend() && (*selected)->isVisible());
    auto gain = *selected;
    gain->setFocus();
    const double before = gain->value();
    QTest::keyClick(gain, Qt::Key_Up);
    CHECK(gain->value() > before && !page->stepVisual(1));
    gain->setValue(before);
    MixerTheme::select(1);
    page->refreshTheme();
    settle();
    CHECK(themedPanel(page, "visualMix") && themedPanel(page, "visualTools"));
    CHECK(gain->palette().color(QPalette::Base) == mixerTheme().window.field);
    mode->view()->ensurePolished();
    CHECK(mode->view()->palette().color(QPalette::Highlight) == mixerTheme().window.checked);
    custom->click();
    settle();
    CHECK(mode->currentIndex() == 0);
    media = page->findChild<QCheckBox *>("visualInput_bus_media");
    CHECK(media);
    media->click();
    QPointer<QCheckBox> stable = media;
    emit audio.endpointChanged(2);
    settle();
    CHECK(stable);
    capture(page, "audio");
    CHECK(page->findChild<QPushButton *>("visualSources")->text() == "Aux + Media");
    auto mic = page->findChild<QCheckBox *>("visualInput_voice_out");
    CHECK(mic && !mic->isChecked());
    mic->click();
    auto source = page->findChild<QPushButton *>("visualSources");
    CHECK(source->text().startsWith("Voice Mic"));
    tabs.resize(550, 530);
    settle();
    CHECK(source->text() == "Mic + 2" && source->toolTip().contains("Media"));
    mic->click();
    tabs.resize(1040, 654);
    settle();
    QTest::keyClick(view, Qt::Key_Escape);
    CHECK(click("visualBrowser"));
    auto search = page->findChild<QLineEdit *>("visualSearch");
    CHECK(search && search->isVisible());
    CHECK(checkFavorites(page, search) == 0);
    CHECK(checkNavigation(tabs, page, view) == 0);
    CHECK(checkShuffle(tabs, page) == 0);
    search->setText("Oscilloscope");
    QTest::keyClick(search, Qt::Key_Return);
    CHECK(click("visualPinBrowser"));
    CHECK(click("visualSettings"));
    CHECK(click("visualPinSettings"));
    CHECK(canvas->width() < view->width() - 400);
#ifdef MATRIX_GOLD_RIVERS
    search->setText("Gold Rivers");
    QTest::keyClick(search, Qt::Key_Return);
    settle();
    auto seed = page->findChild<QSpinBox *>("goldTerrainSeed");
    CHECK(seed && seed->value() != 42);
    const int firstTerrain = seed->value();
    search->setText("Oscilloscope");
    QTest::keyClick(search, Qt::Key_Return);
    search->setText("Gold Rivers");
    QTest::keyClick(search, Qt::Key_Return);
    settle();
    seed = page->findChild<QSpinBox *>("goldTerrainSeed");
    CHECK(seed && seed->value() != firstTerrain);
    const int nextTerrain = seed->value();
    tabs.setCurrentIndex(0);
    tabs.setCurrentWidget(page);
    settle();
    seed = page->findChild<QSpinBox *>("goldTerrainSeed");
    CHECK(seed && seed->value() != nextTerrain);
    const int playing = seed->value();
    // Returning from fullscreen can also make a hidden controller visible.
    // That handoff must retain the current landscape.
    QTest::keyClick(view, Qt::Key_F11);
    settle();
    CHECK(!canvas->isVisible());
    tabs.setCurrentIndex(0);
    page->returnToTab();
    settle();
    seed = page->findChild<QSpinBox *>("goldTerrainSeed");
    CHECK(canvas->isVisible() && seed && seed->value() == playing);
    auto automatic = page->findChild<QCheckBox *>("goldAutoTerrain");
    CHECK(automatic && automatic->isChecked());
    auto buttons = page->findChildren<QPushButton *>();
    auto generate = std::find_if(buttons.cbegin(), buttons.cend(), [](auto b) { return b->text() == "New terrain"; });
    CHECK(generate != buttons.cend());
    (*generate)->click();
    CHECK(seed->value() != playing && automatic->isChecked());
    auto terrainPresets = page->findChild<QComboBox *>("visualPresets");
    CHECK(terrainPresets);
    terrainPresets->setCurrentIndex(0);
    emit terrainPresets->activated(0);
    settle();
    seed = page->findChild<QSpinBox *>("goldTerrainSeed");
    automatic = page->findChild<QCheckBox *>("goldAutoTerrain");
    CHECK(seed && seed->value() == 42 && automatic && !automatic->isChecked());
    automatic->click();
    CHECK(automatic->isChecked());
    seed->setValue(73);
    CHECK(!automatic->isChecked());
    auto paint = page->findChild<QComboBox *>("goldPaintPalette");
    CHECK(paint && paint->count() == 6 && paint->currentIndex() == 0);
    CHECK(paint->itemText(4) == "Garnet · Copper · Pearl");
    auto marbling = page->findChild<QSlider *>("goldMarbling");
    CHECK(marbling && marbling->accessibleName() == "Marbling" && marbling->value() == 780);
    auto focusDistance = page->findChild<QSlider *>("goldFocusDistance");
    auto aperture = page->findChild<QSlider *>("goldAperture");
    auto travel = page->findChild<QSlider *>("goldCameraTravel");
    CHECK(travel && travel->accessibleName() == "Camera travel" && travel->value() == 360);
    CHECK(focusDistance && focusDistance->accessibleName() == "Focus distance" && focusDistance->value() == 780);
    auto reactions = page->findChild<QCheckBox *>("goldMusicReactions");
    auto trigger = page->findChild<QComboBox *>("goldDropTrigger");
    CHECK(reactions && reactions->isChecked() && trigger && trigger->currentText() == "Beat");
    reactions->click();
    trigger->setCurrentIndex(trigger->findText("Bass"));
    emit trigger->activated(trigger->currentIndex());
    CHECK(aperture && aperture->accessibleName() == "Aperture" && aperture->value() == 580);
    CHECK(!focusDistance->toolTip().isEmpty() && !aperture->toolTip().isEmpty());
    paint->setCurrentIndex(1);
    emit paint->activated(1);
    marbling->setValue(325);
    focusDistance->setValue(213);
    aperture->setValue(0);
    travel->setValue(0);
    auto landscape = page->findChild<QComboBox *>("goldLandscape");
    auto relief = page->findChild<QSlider *>("goldRelief");
    CHECK(landscape && landscape->count() == 5 && landscape->currentIndex() == 0);
    CHECK(landscape->itemText(1) == "Winding channel" && landscape->itemText(2) == "Flat oil sheet");
    CHECK(landscape->itemText(3) == "Branching delta" && landscape->itemText(4) == "Suspended gold");
    CHECK(relief && relief->accessibleName() == "Relief" && relief->value() == 667);
    landscape->setCurrentIndex(3);
    emit landscape->activated(3);
    relief->setValue(0);
    CHECK(seed->value() == 73 && !automatic->isChecked());
    auto placementMode = page->findChild<QComboBox *>("goldVortexPlacement");
    auto whirlX = page->findChild<QDoubleSpinBox *>("goldWhirlpoolX");
    auto whirlY = page->findChild<QDoubleSpinBox *>("goldWhirlpoolY");
    auto liftX = page->findChild<QDoubleSpinBox *>("goldUpdraftX");
    auto liftY = page->findChild<QDoubleSpinBox *>("goldUpdraftY");
    CHECK(placementMode && placementMode->currentIndex() == 0 && whirlX && whirlY && liftX && liftY);
    CHECK(!whirlX->isVisible());
    placementMode->setCurrentIndex(1);
    emit placementMode->activated(1);
    CHECK(whirlX->isVisible() && liftY->isVisible());
    auto seeded = Viz::catalog().at(Viz::findVisual("Gold Rivers")).presets.first();
    seeded.values[8] = 73;
    seeded.landscape = 3;
    CHECK(qAbs(whirlX->value() - seeded.vortices().x()) < .001);
    CHECK(qAbs(whirlY->value() - seeded.vortices().y()) < .001);
    whirlX->setValue(.22);
    whirlY->setValue(.33);
    liftX->setValue(.66);
    liftY->setValue(.77);
    CHECK(paint->currentIndex() == 1 && seed->value() == 73);
    paint->setCurrentIndex(4);
    emit paint->activated(4);
    CHECK(paint->currentIndex() == 4 && marbling->value() == 325 && seed->value() == 73);
    CHECK(focusDistance->value() == 213 && aperture->value() == 0 && travel->value() == 0);
    for (int i = 1; i <= 3; ++i) {
        auto swatch = page->findChild<QPushButton *>(QString("goldPaint%1").arg(i));
        CHECK(swatch && swatch->isEnabled() && !swatch->icon().isNull());
    }
    settle();
    search->setText("Oscilloscope");
    QTest::keyClick(search, Qt::Key_Return);
    settle();
    CHECK(!page->findChild<QComboBox *>("goldPaintPalette"));
    CHECK(!page->findChild<QSlider *>("goldMarbling"));
    CHECK(!page->findChild<QSlider *>("goldFocusDistance") && !page->findChild<QSlider *>("goldAperture"));
    CHECK(!page->findChild<QSlider *>("goldCameraTravel"));
    CHECK(!page->findChild<QCheckBox *>("goldMusicReactions") && !page->findChild<QComboBox *>("goldDropTrigger"));
    CHECK(!page->findChild<QComboBox *>("goldVortexPlacement"));
    CHECK(!page->findChild<QComboBox *>("goldLandscape") && !page->findChild<QSlider *>("goldRelief"));
    search->setText("Gold Rivers");
    QTest::keyClick(search, Qt::Key_Return);
    settle();
    paint = page->findChild<QComboBox *>("goldPaintPalette");
    CHECK(paint && paint->currentIndex() == 4);
    seed = page->findChild<QSpinBox *>("goldTerrainSeed");
    automatic = page->findChild<QCheckBox *>("goldAutoTerrain");
    CHECK(seed && seed->value() == 73 && automatic && !automatic->isChecked());
    marbling = page->findChild<QSlider *>("goldMarbling");
    CHECK(marbling && marbling->value() == 325);
    focusDistance = page->findChild<QSlider *>("goldFocusDistance");
    aperture = page->findChild<QSlider *>("goldAperture");
    travel = page->findChild<QSlider *>("goldCameraTravel");
    CHECK(travel && travel->value() == 0);
    reactions = page->findChild<QCheckBox *>("goldMusicReactions");
    trigger = page->findChild<QComboBox *>("goldDropTrigger");
    CHECK(reactions && !reactions->isChecked() && trigger && trigger->currentText() == "Bass");
    placementMode = page->findChild<QComboBox *>("goldVortexPlacement");
    landscape = page->findChild<QComboBox *>("goldLandscape");
    relief = page->findChild<QSlider *>("goldRelief");
    CHECK(landscape && landscape->currentIndex() == 3 && relief && relief->value() == 0);
    liftY = page->findChild<QDoubleSpinBox *>("goldUpdraftY");
    CHECK(placementMode && placementMode->currentIndex() == 1);
    CHECK(liftY && liftY->isVisible() && qAbs(liftY->value() - .77) < .001);
    CHECK(focusDistance && focusDistance->value() == 213 && aperture && aperture->value() == 0);
    search->setText("Oscilloscope");
    QTest::keyClick(search, Qt::Key_Return);
    settle();
#endif
    auto bands = page->findChild<QComboBox *>("visualSpectrumBands");
    CHECK(bands && bands->isVisible() && bands->accessibleName() == "Spectrum fidelity");
    CHECK(bands->currentData().toInt() == 512 && bands->count() == int(Viz::bandCounts.size()));
    for (int count : Viz::bandCounts)
        CHECK(bands->findData(count) >= 0);
    bands->setCurrentIndex(bands->findData(4096));
    emit bands->activated(bands->currentIndex());
    CHECK(bands->currentText() == "4096 bands" && bands->width() >= bands->minimumSizeHint().width());
    auto rate = page->findChild<QComboBox *>("visualRate");
    CHECK(rate && rate->isVisible() && rate->currentData().toInt() == Viz::Settings::followSettings);
    auto detail = page->findChild<QLabel *>("visualRateDetail");
    CHECK(detail && detail->text().startsWith("High · Match display"));
    fprintf(stderr, "Default rate %s\n", qPrintable(detail->text()));
    audio.setMeterPerformance({MeterPerformance::Medium});
    settle();
    CHECK(detail->text() == "Medium · 60 Hz");
    audio.setMeterPerformance({MeterPerformance::High});
    settle();
    CHECK(detail->text().startsWith("High · Match display"));
    audio.setMeterPerformance({MeterPerformance::High, 0, 137});
    settle();
    CHECK(detail->text() == "High · Display override · 137 Hz");
    audio.setMeterPerformance({MeterPerformance::Medium, 0, 137});
    settle();
    CHECK(detail->text() == "Medium · Display override · 137 Hz");
    CHECK(bands->currentData().toInt() == 4096);
    audio.setMeterPerformance({MeterPerformance::High});
    settle();
    CHECK(detail->text().startsWith("High · Match display"));
    auto measure = [&](int fps) {
        rate->setCurrentIndex(rate->findData(fps));
        emit rate->activated(rate->currentIndex());
        QEventLoop events;
        const int before = renders;
        QTimer::singleShot(500, &events, &QEventLoop::quit);
        events.exec();
        fprintf(stderr, "Target %s, observed %d renders in 500 ms\n", qPrintable(rate->currentText()),
                renders - before);
        return renders - before;
    };
    CHECK(measure(Viz::Settings::followSettings) > 0);
    const int slow = measure(24), fast = measure(120);
    CHECK(slow > 0 && fast > 0);
    if (qEnvironmentVariableIsSet("MATRIX_VISUAL_CHECK_OUTPUT"))
        CHECK(fast > 2 * slow);
    auto presets = page->findChild<QComboBox *>("visualPresets");
    CHECK(presets && presets->isVisible() && presets->count() > 1);
    presets->setCurrentIndex(1);
    emit presets->activated(1);
    settle();
    CHECK(renders >= 2);
    // The rate measurements and panel rebuilds may outlast the toolbar's
    // idle timer. Reveal it as a user would before testing its colors.
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, canvas->geometry().center());
    capture(page, "panels");
    MixerTheme::select(2);
    page->refreshTheme();
    settle();
    CHECK(themedPanel(page, "visualPanel"));
    CHECK(themedPanel(page, "visualTools"));
    CHECK(search->palette().color(QPalette::Base) == mixerTheme().window.field);
    CHECK(page->findChild<QLabel *>("visualNotice")->palette().color(QPalette::WindowText) == mixerTheme().accent);
    capture(page, "theme");
    CHECK(click("visualDetach"));
    QPointer<QWidget> pop;
    for (auto top : QApplication::topLevelWidgets())
        if (top->objectName() == "visualView" && top->isVisible())
            pop = top;
    CHECK(pop && !pop->isFullScreen() && !canvas->isVisible());
    auto otherList = pop->findChild<QListWidget *>("visualList");
    CHECK(otherList && otherList->item(0)->text() == "VU Meter");
    CHECK(QTest::qWaitForWindowActive(pop));
    pop->setFocus();
    const int original = otherList->currentRow();
    CHECK(original > 0 && !otherList->isVisible());
    QTest::keyClick(pop, Qt::Key_Up);
    CHECK(pop->hasFocus() && !otherList->isVisible() && otherList->currentRow() == original - 1);
    CHECK(page->stepVisual(1) && otherList->currentRow() == original);
    tabs.setCurrentIndex(0);
    QTest::keyClick(pop, Qt::Key_Up);
    CHECK(!page->stepVisual(-1) && otherList->currentRow() == original);
    tabs.setCurrentWidget(page);
    pop->findChild<QPushButton *>("visualBrowser")->click();
    CHECK(otherList->isVisible());
    QTest::keyClick(otherList, Qt::Key_Space);
    CHECK(page->findChild<QListWidget *>("visualList")->item(0)->text() == "Oscilloscope");
    pop->findChild<QPushButton *>("visualBrowser")->click();
    auto remoteSettings = pop->findChild<QPushButton *>("visualSettings");
    CHECK(remoteSettings);
    remoteSettings->click();
    // Changing the visual preset rebuilds the panel but preserves global fidelity.
    bands = page->findChild<QComboBox *>("visualSpectrumBands");
    auto remoteBands = pop->findChild<QComboBox *>("visualSpectrumBands");
    CHECK(bands && remoteBands && remoteBands->isVisible());
    CHECK(bands->currentData().toInt() == 4096 && remoteBands->currentData().toInt() == 4096);
    remoteBands->setCurrentIndex(remoteBands->findData(64));
    emit remoteBands->activated(remoteBands->currentIndex());
    CHECK(bands->currentData().toInt() == 64);
    bands->setCurrentIndex(bands->findData(1024));
    emit bands->activated(bands->currentIndex());
    CHECK(remoteBands->currentData().toInt() == 1024);
    auto localInfo = page->findChild<QComboBox *>("visualNowPlaying");
    auto playerInfo = pop->findChild<QComboBox *>("visualNowPlaying");
    auto localToggle = page->findChild<QPushButton *>("visualToggleTracks");
    auto playerToggle = pop->findChild<QPushButton *>("visualToggleTracks");
    CHECK(localToggle && playerToggle && localToggle->isVisible() && playerToggle->isVisible());
    CHECK(playerInfo && localInfo && playerInfo->count() == 4);
    CHECK(localInfo->currentIndex() == int(Viz::Settings().trackStyle));
    for (auto style : {Viz::TrackStyle::Off, Viz::TrackStyle::StaticCover, Viz::TrackStyle::FlyingCover,
                       Viz::TrackStyle::Flying}) {
        playerInfo->setCurrentIndex(int(style));
        emit playerInfo->activated(int(style));
        CHECK(localInfo->currentIndex() == int(style));
        CHECK(localToggle->isChecked() == (style != Viz::TrackStyle::Off));
        CHECK(playerToggle->isChecked() == localToggle->isChecked());
        if (style != Viz::TrackStyle::Off) {
            localToggle->click();
            CHECK(!playerToggle->isChecked() && playerInfo->currentIndex() == int(Viz::TrackStyle::Off));
            playerToggle->click();
            CHECK(localToggle->isChecked() && localInfo->currentIndex() == int(style));
        }
    }
    for (int theme : {3, 4, 0}) {
        MixerTheme::select(theme);
        page->refreshTheme();
        settle();
        CHECK(themedPanel(page, "visualPanel") && themedPanel(pop, "visualPanel"));
        CHECK(themedPanel(pop, "visualTools"));
        CHECK(pop->findChild<QComboBox *>("visualPresets")->isVisible());
    }
    remoteSettings->click();
    auto remoteRate = pop->findChild<QComboBox *>("visualRate");
    CHECK(remoteRate && remoteRate->currentData().toInt() == 120);
    remoteRate->setCurrentIndex(0);
    emit remoteRate->activated(0);
    CHECK(page->findChild<QComboBox *>("visualRate")->currentData().toInt() == Viz::Settings::followSettings);
    auto remote = pop->findChild<QQuickWidget *>();
    CHECK(remote && remote->isVisible());
    CHECK(pop->findChildren<QQuickWidget *>().size() == 1);
    auto speed = page->findChild<QSlider *>();
    CHECK(speed);
    speed->setValue(500);
    settle();
    CHECK(pop->findChild<QSlider *>()->value() == 500);
    tabs.setCurrentIndex(0);
    tabs.hide();
    settle();
    CHECK(pop->isVisible() && !remote->grabFramebuffer().isNull());
    QTest::mouseDClick(pop, Qt::LeftButton);
    settle();
    CHECK(pop && pop->isFullScreen());
    CHECK(checkTracks(page, pop, "tracks-fullscreen") == 0);
    QSize firstPixels, targetPixels;
    CHECK(checkDisplay(pop, firstPixels));
    auto firstScreen = pop->screen();
    QTest::keyClick(pop, Qt::Key_Escape);
    settle();
    CHECK(!pop && tabs.isVisible() && tabs.currentWidget() == page && canvas->isVisible());
    auto target = firstScreen;
    for (auto screen : QGuiApplication::screens())
        if (screen != firstScreen)
            target = screen;
    QString targetLabel;
    const auto resolution = [](QSize size) { return QString("%1 × %2").arg(size.width()).arg(size.height()); };
    if (target != firstScreen || !firstPixels.isEmpty()) {
        auto controls = page->findChildren<QPushButton *>();
        auto menuButton = std::find_if(controls.cbegin(), controls.cend(),
                                       [](auto b) { return b->accessibleName() == "Choose fullscreen monitor"; });
        CHECK(menuButton != controls.cend());
        (*menuButton)->click();
        auto menu = page->findChild<QMenu *>();
        CHECK(menu && menu->actions().size() == QGuiApplication::screens().size());
        // A compositor can dismiss a synthetic popup while we process events.
        menu->setAttribute(Qt::WA_DeleteOnClose, false);
        if (!firstPixels.isEmpty()) {
            // Wait for the Wayland output names and current modes, then check
            // actual GPU pixels independently of the logical screen geometry.
            auto first = menu->actions().at(QGuiApplication::screens().indexOf(firstScreen));
            CHECK(QTest::qWaitFor([&] { return first->text().contains(resolution(firstPixels)); }, 1500));
            for (int i = 0; i < menu->actions().size(); ++i) {
                const auto screen = QGuiApplication::screens().at(i);
                const auto text = menu->actions().at(i)->text();
                fprintf(stderr, "Fullscreen menu: %s\n", qPrintable(text));
                CHECK(text.startsWith(screen->name()));
                CHECK(text.endsWith(QString("%1 Hz").arg(screen->refreshRate(), 0, 'g', 5)));
            }
            CHECK(!menu->isVisible() || menu->width() >= menu->sizeHint().width());
        }
        auto entry = menu->actions().at(QGuiApplication::screens().indexOf(target));
        targetLabel = entry->text();
        entry->trigger();
        menu->close();
        menu->deleteLater();
        QTest::qWait(350);
    } else
        CHECK(click("visualFullscreen"));
    for (auto top : QApplication::topLevelWidgets())
        if (top->objectName() == "visualView" && top->isVisible())
            pop = top;
    CHECK(pop && pop->isFullScreen());
    fprintf(stderr, "Fullscreen requested on %s, placed on %s\n", qPrintable(target->name()),
            qPrintable(pop->screen()->name()));
    if (qEnvironmentVariableIsSet("MATRIX_VISUAL_CHECK_OUTPUT"))
        CHECK(pop->screen() == target);
    CHECK(checkDisplay(pop, targetPixels));
    if (!targetPixels.isEmpty())
        CHECK(targetLabel.contains(resolution(targetPixels)));
    pop->close();
    settle();
    CHECK(!pop && canvas->isVisible());
    tabs.removeTab(1);
    delete page;
    Viz::Settings restored;
    CHECK(restored.visual().name == "Oscilloscope");
    CHECK(restored.favorites == QStringList({"VU Meter", "Galaxy", "Oscilloscope"}));
    CHECK(restored.frameRate == Viz::Settings::followSettings);
    CHECK(restored.spectrumBands == 1024);
    CHECK(!restored.shuffle && restored.shuffleInterval == 5 && restored.shuffleTransitionMs == 1500);
    CHECK(restored.libraryPinned && restored.settingsPinned);
    CHECK(restored.trackStyle == Viz::TrackStyle::Flying);
    CHECK(restored.mix().ids == QStringList({"bus_aux", "bus_media"}));
    CHECK(qAbs(restored.look.speed - 1.5f) < .01f);
#ifdef MATRIX_GOLD_RIVERS
    restored.select(Viz::findVisual("Gold Rivers"));
    CHECK(restored.look.color == QColor("#862013") && restored.look.second == QColor("#ca793d"));
    CHECK(restored.look.third == QColor("#f5e8d5") && restored.look.values[8] == 73);
    CHECK(qAbs(restored.look.marbling - .325f) < .001f);
    CHECK(qAbs(restored.look.focusDistance - .213f) < .001f && restored.look.aperture == 0);
    CHECK(restored.look.cameraTravel == 0);
    CHECK(restored.look.landscape == 3 && restored.look.relief == 0);
    CHECK(restored.look.vortexOverride && restored.look.vortices() == QVector4D(.22f, .33f, .66f, .77f));
    restored.personal["Mineral paint"] = restored.look;
    restored.look.second = QColor("#ab5691");
    restored.look.third = QColor("#edbfed");
    restored.look.marbling = .92f;
    restored.look.focusDistance = .91f;
    restored.look.aperture = 1;
    restored.look.cameraTravel = .69f;
    restored.look.landscape = 4;
    restored.look.relief = 1.5f;
    restored.look.vortexOverride.reset();
    restored.personal["Custom paint"] = restored.look;
    restored.save();
    const Viz::Settings saved;
    CHECK(saved.visual().name == "Gold Rivers");
    CHECK(!saved.newTerrainOnOpen);
    CHECK(saved.look.save() == restored.look.save());
    CHECK(saved.personal.value("Custom paint").save() == restored.look.save());
    CHECK(saved.personal.value("Mineral paint").save() == restored.personal.value("Mineral paint").save());
#endif
    fprintf(stderr, "Visualizer window, controls and persistence checks passed\n");
}
