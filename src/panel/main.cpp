#include "equalizer.h"
#include "filter_pages.h"
#include "filter_settings.h"
#include "mixer_widget.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QtWidgets>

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
        p.fillRect(rect(), QColor("#36373e"));
        if (bar && bar->currentIndex() >= 0) {
            auto r = bar->tabRect(bar->currentIndex());
            p.fillRect(bar->x() + r.left(), 0, r.width(), height(), QColor("#9087ff"));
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
    QString base = QStringLiteral(R"(
 QWidget{background:#15161a;color:#f1f1f6;font:10pt "Noto Sans"}
 QGroupBox{border:none;border-top:1px solid #393940;border-radius:0px;margin-top:13px;padding:12px}
 QGroupBox::title{subcontrol-origin:margin;left:12px;color:#b6b5ff}
 QTabWidget::pane{border:none}
 QTabBar::tab{color:#b1b1c0;padding:12px 18px;border-bottom:3px solid transparent}
 QTabBar::tab:selected{color:white;border-bottom:3px solid #9087ff}
 QTabBar::tab:hover{color:white}
 QPushButton,QComboBox{background:#2c2d34;padding:8px 16px;border-radius:6px;margin:2px}
 QPushButton:hover{background:#534ccb}
 QSlider::groove:horizontal{height:5px;background:#393a43;border-radius:2px}
 QSlider::sub-page:horizontal{background:#817afa;border-radius:2px}
 QSlider::handle:horizontal{background:white;width:14px;margin:-5px 0;border-radius:7px}
 QSlider::groove:vertical{width:5px;background:#41424b;border-radius:2px}
 QSlider::add-page:vertical{background:#817afa;border-radius:2px}
 QSlider::handle:vertical{background:white;height:14px;margin:0 -5px;border-radius:7px}
 QCheckBox::indicator{width:18px;height:18px;border-radius:5px;background:#454650}
 QCheckBox::indicator:checked{background:#756af5;border:2px solid #bebaff;width:14px;height:14px}
 )");
    auto applyTheme = [&] {
        int i = QSettings("LocalAudio", "Display").value("theme").toInt();
        QString css = base;
        css += "QPushButton:checked{background:#504888;border:1px solid #9087ff} "
               "QLineEdit,QDoubleSpinBox{background:#202128;border:1px solid "
               "#44454e;padding:5px;border-radius:4px} QComboBox,QPushButton{padding:6px 10px}";
        if (i)
            css.replace("#15161a", i == 1 ? "#171b2d" : "#282828")
                .replace("#2c2d34", i == 1 ? "#293554" : "#504438")
                .replace("#817afa", i == 1 ? "#7aa2f7" : "#fabd2f")
                .replace("#504888", i == 1 ? "#405a90" : "#855721")
                .replace("#202128", i == 1 ? "#1d243b" : "#3c3836")
                .replace("#534ccb", i == 1 ? "#455589" : "#935728");
        w.setStyleSheet(css);
    };
    applyTheme();
    auto outer = new QVBoxLayout(&w);
    outer->setContentsMargins(22, 2, 22, 4);
    auto tabs = new MatrixTabs;
    outer->addWidget(tabs);
    eq::restore(settings);
    auto logo = new QLabel("  Audio Matrix    │  ");
    logo->setStyleSheet("font-size:17px;font-weight:700");
    tabs->setCornerWidget(logo, Qt::TopLeftCorner);
    auto *mixer = new MixerWidget(tabs, settings);
    tabs->addTab(mixer, "Mixer");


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
    return app.exec();
}
