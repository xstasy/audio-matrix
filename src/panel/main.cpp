#include "mixer_theme.h"
#include "equalizer.h"
#include "filter_pages.h"
#include "filter_settings.h"
#include "mixer_widget.h"
#include "nodes_page.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QScreen>
#include <QWindow>
#include <QtWidgets>

#ifdef MATRIX_HDR
void enableHdrLights(QWidget *);
#endif

class PlainTabs : public QTabBar {
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        for (int i = 0; i < count(); ++i) {
            auto r = tabRect(i);
            painter.setPen(i == currentIndex() ? Qt::white : QColor("#b1b1c0"));
            painter.drawText(r.adjusted(0, 0, 0, -2), Qt::AlignCenter, tabText(i));
        }
    }
};
class TabRule : public QWidget {
  public:
    QTabBar *bar = nullptr;
    using QWidget::QWidget;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), mixerTheme().highContrast ? mixerTheme().edge : QColor("#36373e"));
        if (bar && bar->currentIndex() >= 0) {
            auto r = bar->tabRect(bar->currentIndex());
            auto accent=mixerTheme().accent;
            p.fillRect(bar->x() + r.left(), 0, r.width(), height(), accent);
        }
    }
};
class MatrixTabs : public QTabWidget {
    TabRule *rule = new TabRule(this);

  public:
    MatrixTabs() {
        setTabBar(new PlainTabs);
        tabBar()->installEventFilter(this);
        rule->bar = tabBar();
        connect(this, &QTabWidget::currentChanged, rule, [this] { rule->update(); });
        rule->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    bool eventFilter(QObject *obj, QEvent *e) override {
        if (obj == tabBar() && (e->type() == QEvent::Resize || e->type() == QEvent::Move))
            alignRule();
        return QTabWidget::eventFilter(obj, e);
    }
    void resizeEvent(QResizeEvent *e) override {
        QTabWidget::resizeEvent(e);
        alignRule();
    }
    void alignRule() {
        rule->setGeometry(0, tabBar()->geometry().bottom() - 1, width(), 2);
        rule->raise();
    }
};
int main(int argc, char **argv) {

    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == "--restore") {
        QCoreApplication app(argc, argv);
        FilterSettings settings;
        eq::restore(settings);
        settings.restore();
        return 0;
    }
    QApplication app(argc, argv);
    app.setDesktopFileName(QStringLiteral("audio-matrix"));
    if (argc > 2 && QString::fromLocal8Bit(argv[1]) == "--setup-error") {
        QMessageBox::critical(nullptr, "Audio Matrix setup", QString::fromLocal8Bit(argv[2]));
        return 1;
    }
    FilterSettings settings;
    const QString socket =
        QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/audio-matrix-panel";
    QLockFile lock(socket + ".lock");
    if (!lock.tryLock(100)) {
        QLocalSocket client;
        client.connectToServer(socket);
        client.waitForConnected(500);
        return 0;
    }
    QLocalServer server;
    QLocalServer::removeServer(socket);
    server.listen(socket);
    QWidget w;
    QObject::connect(&server, &QLocalServer::newConnection, &w, [&] {
        while (auto client = server.nextPendingConnection())
            client->deleteLater();
        w.showNormal();
        w.raise();
        w.activateWindow();
    });
    w.setWindowTitle("Audio Matrix");
    w.resize(1340, 820);
    auto applyTheme = [&] {
        const auto &theme = mixerTheme();
        const auto &colors = theme.window;
        auto style = QStringLiteral(R"(
 QWidget{background:%1;color:#f1f1f6;font:10pt "Noto Sans";selection-background-color:%4;selection-color:white}
 QGroupBox{border:none;border-top:1px solid #393940;border-radius:0px;margin-top:13px;padding:12px}
 QGroupBox::title{subcontrol-origin:margin;left:12px;color:%7}
 QTabWidget::pane{border:none}
 QTabBar::tab{color:#b1b1c0;padding:12px 18px;border-bottom:3px solid transparent}
 QTabBar::tab:selected{color:white;border-bottom:3px solid %3}
 QTabBar::tab:hover{color:white}
 QPushButton,QComboBox{background:%2;padding:6px 10px;border-radius:6px;margin:2px}
 QPushButton:hover{background:%6}
 QPushButton:checked{background:%4;border:1px solid %3}
 QLineEdit,QDoubleSpinBox{background:%5;border:1px solid #44454e;padding:5px;border-radius:4px}
 QLineEdit:focus,QDoubleSpinBox:focus{border-color:%3}
 QSlider::groove:horizontal{height:5px;background:#393a43;border-radius:2px}
 QSlider::sub-page:horizontal{background:%3;border-radius:2px}
 QSlider::handle:horizontal{background:white;width:14px;margin:-5px 0;border-radius:7px}
 QSlider::groove:vertical{width:5px;background:#41424b;border-radius:2px}
 QSlider::add-page:vertical{background:%3;border-radius:2px}
 QSlider::handle:vertical{background:white;height:14px;margin:0 -5px;border-radius:7px}
 QCheckBox::indicator{width:18px;height:18px;border-radius:5px;background:#454650}
 QCheckBox::indicator:checked{background:%3;border:2px solid %7;width:14px;height:14px}
 )").arg(colors.background.name(), colors.control.name(), colors.slider.name(), colors.checked.name(),
         colors.field.name(), colors.hover.name(), colors.slider.lighter(125).name());
        if (theme.highContrast)
            style += QStringLiteral(R"(
 QWidget {color:#f5f5f5;selection-background-color:#555;selection-color:white}
 QPushButton,QComboBox,QLineEdit,QSpinBox,QDoubleSpinBox {border:1px solid #646464}
 QPushButton:hover,QComboBox:hover {background:#292929}
 QPushButton:checked {background:#303030;border:1px solid #909090}
 QPushButton:focus,QComboBox:focus,QLineEdit:focus,QSpinBox:focus,QDoubleSpinBox:focus {border:1px solid #b0b0b0}
 QComboBox QAbstractItemView {background:#101010;color:#f5f5f5;selection-background-color:#555}
 QSlider::handle:horizontal,QSlider::handle:vertical {background:#a7a7a7}
 QCheckBox::indicator {background:#080808;border:1px solid #707070}
 QCheckBox::indicator:checked {background:#909090;border:1px solid #b0b0b0}
 QTabBar::tab {color:#c6c6c6}
 QTabBar::tab:selected {color:#f5f5f5}
)");
        w.setStyleSheet(style);
    };
    auto outer = new QVBoxLayout(&w);
    outer->setContentsMargins(0, 2, 0, 0);
    auto tabs = new MatrixTabs;
    outer->addWidget(tabs);
    eq::restore(settings);
    auto *mixer = new MixerWidget(tabs, settings);
    applyTheme();
    tabs->addTab(mixer, "Mixer");
    tabs->addTab(new Nodes::Page(mixer), "Nodes");

    addFilterPages(tabs, mixer, settings);
    auto controls = new QWidget;
    auto row = new QHBoxLayout(controls);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(mixer->createCrossfader(settings));
    auto gear = new QPushButton("⚙");
    gear->setAccessibleName("Settings");
    gear->setToolTip("Settings");
    gear->setFixedSize(36, 36);
    gear->setStyleSheet("padding:0;font-size:18px");
    row->addWidget(gear);
    tabs->setCornerWidget(controls);
    QObject::connect(gear, &QPushButton::clicked, &w, [&] {
        mixer->preferences();
        applyTheme();
    });
    w.show();
    if (auto *handle = w.windowHandle()) {
        auto *session = mixer->session();
        auto trackScreen = [session, refreshChanged = QMetaObject::Connection{}](QScreen *screen) mutable {
            QObject::disconnect(refreshChanged);
            session->setDisplayRefreshRate(screen ? screen->refreshRate() : 0.);
            if (screen)
                refreshChanged = QObject::connect(screen, &QScreen::refreshRateChanged,
                                                  session, &AudioSession::setDisplayRefreshRate);
        };
        trackScreen(handle->screen());
        QObject::connect(handle, &QWindow::screenChanged, session, std::move(trackScreen));
    }
#ifdef MATRIX_HDR
    enableHdrLights(mixer);
#endif
    return app.exec();
}
