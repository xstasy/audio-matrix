#include "participant_page.h"
#include "participant_status.h"
#include "audio_session.h"
#include "deep_download.h"
#include "cue_dialog.h"
#include "equalizer.h"
#include "mixer_theme.h"

#include <QtWidgets>
#include <algorithm>
#include <cmath>
#include <functional>

namespace {
using namespace ParticipantProfile;

QLabel *label(const QString &text = {}) {
    auto *result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    return result;
}

QLabel *warningLabel() {
    auto *result = label();
    result->setStyleSheet("color:" + mixerTheme().accent.name());
    result->hide();
    return result;
}

void warn(QLabel *label, const QString &message) {
    label->setText(message);
    label->setVisible(!message.isEmpty());
}

QDoubleSpinBox *number(const QString &name, double low, double high, double value, int decimals, double step,
                       const QString &suffix = {}) {
    auto *box = new QDoubleSpinBox;
    box->setAccessibleName(name);
    box->setDecimals(decimals);
    box->setRange(low, high);
    box->setSingleStep(step);
    box->setKeyboardTracking(false);
    box->setSuffix(suffix);
    box->setValue(value);
    return box;
}

QScrollArea *scrollArea(QWidget *widget) {
    auto *area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setWidget(widget);
    return area;
}

// Both widgets edit the same value. The sender is blocked during programmatic
// updates so restoring a profile or reflecting an editor change never writes it.
struct Level : QWidget {
    QSlider *slider = new QSlider(Qt::Horizontal);
    QDoubleSpinBox *box;
    std::function<void(double)> changed;
    Level(const QString &name, double low, double high, double initial, const QString &unit = " dB") {
        auto *row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        slider->setAccessibleName(name);
        slider->setRange(qRound(low * 10), qRound(high * 10));
        slider->setValue(qRound(initial * 10));
        slider->setMinimumWidth(70);
        box = number(name, low, high, initial, 1, .5, unit);
        row->addWidget(slider, 1);
        row->addWidget(box);
        connect(slider, &QSlider::valueChanged, this, [this](int n) { box->setValue(n / 10.0); });
        connect(box, &QDoubleSpinBox::valueChanged, this, [this](double value) {
            const QSignalBlocker guard(slider);
            slider->setValue(qRound(value * 10));
            changed(value);
        });
    }
};

struct Caller : QWidget {
    const QString id;
    QString username;
    int cueModel = -3;
    QLabel *name = label();
    QLabel *status = label();
    QLabel *error = warningLabel();
    QPushButton *effects = new QPushButton("Effects");
    Level *volume = nullptr;
    QPushButton *mute = new QPushButton("Mute");
    QJsonObject profile;
    QTimer sync;
    bool dirty = false;
    explicit Caller(const QString &key) : id(key) {
        setObjectName("caller_" + id);
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(6, 6, 6, 10);
        auto *heading = new QHBoxLayout;
        name->setTextInteractionFlags(Qt::TextSelectableByMouse);
        name->setStyleSheet("font-weight:600");
        heading->addWidget(name, 1);
        effects->setObjectName("effects");
        effects->setCheckable(true);
        heading->addWidget(effects);
        root->addLayout(heading);
        root->addWidget(status);
        const auto saved = load(id);
        if (saved) {
            profile = *saved;
            auto *row = new QHBoxLayout;
            volume = new Level("Volume", -60, 12, profile["volume"].toDouble());
            volume->slider->setObjectName("participantVolume");
            volume->changed = [this](double level) { set("volume", level); };
            row->addWidget(volume, 1);
            mute->setObjectName("mute");
            mute->setCheckable(true);
            mute->setChecked(profile["muted"].toBool());
            mute->setText(mute->isChecked() ? "Muted" : "Mute");
            connect(mute, &QPushButton::toggled, this, [this](bool on) {
                mute->setText(on ? "Muted" : "Mute");
                set("muted", on);
                flush();
            });
            row->addWidget(mute);
            root->addLayout(row);
        } else {
            effects->setEnabled(false);
            delete mute;
            mute = nullptr;
            warn(error, "Can’t read the saved settings. Check " + path(id));
        }
        root->addWidget(error);
        sync.setSingleShot(true);
        connect(&sync, &QTimer::timeout, this, &Caller::flush);
        connect(qApp, &QCoreApplication::aboutToQuit, this, &Caller::flush);
    }
    ~Caller() override { flush(); }

    void refresh(const QJsonObject &info) {
        cueModel = info["cueModel"].toInt(-3);
        username = info["username"].toString().simplified().left(80);
        if (username.isEmpty())
            username = id;
        name->setText(username);
        name->setToolTip("Fluxer user ID " + id);
        effects->setAccessibleName("Effects for " + username);
        if (mute) {
            mute->setAccessibleName("Mute " + username);
            volume->slider->setAccessibleName("Volume for " + username);
        }
        const auto state = info["status"].toString();
        const auto message = info["warning"].toString();
        const auto ready = state == "ready" && message.isEmpty();
        status->setStyleSheet(ready ? "color:#aaadbb" : "color:" + mixerTheme().accent.name());
        status->setText(ready && cueModel == -3 && profile.value("vocalCues")["enabled"].toBool()
                            ? cues::modelStatus(-3)
                            : ready ? "Chat" : !message.isEmpty() ? message : "Waiting for Chat");
    }
    void set(const QString &key, const QJsonValue &value) {
        if (profile[key] == value)
            return;
        profile[key] = value;
        dirty = true;
        // A drag continuously updates the live path, even before release.
        if (!sync.isActive())
            sync.start(35);
    }
    void flush() {
        if (!dirty)
            return;
        sync.stop();
        dirty = !save(id, profile);
        warn(error, dirty ? "Couldn’t save changes. Previous settings still apply." : QString());
    }
};

QWidget *voice(Caller *caller) {
    auto *page = new QWidget;
    auto *root = new QVBoxLayout(page);
    auto *group = new QGroupBox("Noise suppression");
    auto *form = new QFormLayout(group);
    auto *mode = new QComboBox;
    mode->setObjectName("denoise");
    mode->addItem("Off", "off");
    mode->addItem("RNNoise", "rnnoise");
    mode->addItem("DeepFilterNet", "deep");
    mode->addItem("Vocal Cues", "cues");
    auto read = [caller] { return cues::decode(caller->profile["vocalCues"].toObject()); };
    mode->setCurrentIndex(mode->findData(read().enabled ? "cues" : caller->profile["denoise"].toString()));
    auto *row = new QHBoxLayout;
    auto *button = new QPushButton("Settings");
    row->addWidget(mode, 1);
    row->addWidget(button);
    form->addRow("Engine", row);
    auto *download = new DeepFilterDownload(page);
    auto *info = warningLabel();
    form->addRow(info);
    auto check = [=] {
        QString message;
        button->setVisible(read().enabled);
        if ((mode->currentData() == "deep" || (read().enabled && read().background == cues::Filter::Deep)) &&
            !download->installed()) {
            if (!download->error().isEmpty())
                message = download->error() + " Select DeepFilterNet again to retry.";
            else if (download->active())
                message = "Downloading DeepFilterNet…";
            else
                message = download->supported() ? "Select DeepFilterNet to download it."
                                                : "A local DeepFilterNet plugin is required.";
        }
        warn(info, message);
    };
    download->changed = check;
    auto save = [=](const cues::Settings &config) {
        caller->set("vocalCues", cues::encode(config));
        check();
    };
    cues::bindDialog(button, caller->username, false, download, read, save, [caller] { return caller->cueModel; });
    QObject::connect(mode, &QComboBox::activated, page, [=] {
        auto config = read();
        const bool enabled = mode->currentData() == "cues";
        if (!enabled) {
            if (auto dialog = button->findChild<QDialog *>("vocalCues")) dialog->close();
            caller->set("denoise", mode->currentData().toString());
        }
        if (enabled != config.enabled) {
            config.enabled = enabled;
            save(config);
        }
        if (mode->currentData() == "deep" || (enabled && config.background == cues::Filter::Deep))
            download->start();
        check();
    });
    check();
    root->addWidget(group);
    auto section = [&](const QString &title, const QString &key) {
        auto *box = new QGroupBox(title);
        box->setObjectName(key);
        box->setCheckable(true);
        box->setChecked(caller->profile[key].toBool());
        QObject::connect(box, &QGroupBox::toggled, page, [=](bool enabled) { caller->set(key, enabled); });
        root->addWidget(box);
        return new QFormLayout(box);
    };
    auto level = [=](QFormLayout *form, QString key, QString title, int lo, int hi, QString unit = " dB") {
        auto *control = new Level(title, lo, hi, caller->profile[key].toDouble(), unit);
        control->setObjectName(key);
        control->changed = [=](double value) { caller->set(key, value); };
        form->addRow(title, control);
    };
    level(section("Noise gate", "gate"), "gateDb", "Threshold", -75, -10);
    auto *compression = section("Compressor", "compressor");
    level(compression, "threshold", "Threshold", -50, 0);
    level(compression, "ratio", "Ratio", 1, 12, " : 1");
    level(section("Normalization", "normalize"), "target", "Target", -40, -5, " LUFS");
    level(section("Limiter", "limiter"), "ceiling", "Ceiling", -15, 0);
    root->addStretch(1);
    return scrollArea(page);
}

// These are the same bands consumed by ParticipantDsp. The preset name is
// only a reference for Revert and Modified, never the source of a live curve.
eq::LocalVoiceEq callerEq(Caller *caller) {
    const auto &profile = caller->profile;
    eq::Curve curve{};
    curve.db = profile["preamp"].toDouble();
    curve.count = 0;
    for (const QJsonValue band : profile["bands"].toArray()) {
        curve.b[curve.count++] = {float(band["hz"].toDouble()), float(band["gain"].toDouble()),
                                  float(band["q"].toDouble()), float(band["type"].toDouble())};
    }
    // The old controls initialized untouched voices with ten zero-gain peaks.
    // Start those voices with the Mic editor's Flat handles without rewriting
    // a saved custom curve just because it was opened.
    if (!profile.contains("eqPreset") && !curve.db && profile["bands"] == defaults()["bands"])
        curve = eq::flat();
    curve.bypass = !profile["eq"].toBool();
    const auto preset = profile["eqPreset"].toString(eq::sameEq(curve, eq::flat()) ? "Flat" : "");
    return {curve, preset, [caller](const eq::Curve &c, const QString &name) {
        QJsonArray bands;
        for (int i = 0; i < c.count; ++i) {
            const auto &b = c.b[i];
            bands.append(QJsonObject{{"hz", b.hz}, {"gain", b.gain}, {"q", b.q}, {"type", int(b.type)}});
        }
        caller->set("bands", bands);
        caller->set("preamp", c.db);
        caller->set("eq", !c.bypass);
        caller->set("eqPreset", name);
    }};
}

class CallerEqualizer final : public QWidget {
    QPointer<AudioSession> session;
    const QString id;
    eq::Editor *editor;
  public:
    CallerEqualizer(Caller *caller, FilterSettings &settings, AudioSession *audio)
        : session(audio), id(caller->id) {
        auto *root = new QVBoxLayout(this);
        auto *bar = new QHBoxLayout;
        root->addLayout(bar);
        editor = new eq::Editor(settings, bar, callerEq(caller));
        root->addWidget(editor, 1);
        if (session) {
            connect(session, &AudioSession::participantSamples, this,
                    [this](const QString &user, const float *samples, int frames) {
                        if (user == id && isVisible())
                            editor->collect(samples, frames);
                    }, Qt::DirectConnection);
            connect(session, &AudioSession::metersUpdated, editor, &eq::Editor::updateMeters);
        }
    }

    ~CallerEqualizer() override {
        if (session)
            session->setParticipantMonitor({});
    }

  protected:
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        if (session)
            session->setParticipantMonitor(id);
    }
    void hideEvent(QHideEvent *event) override {
        if (session)
            session->setParticipantMonitor({});
        QWidget::hideEvent(event);
    }
};

// Turn a port description into an integrated control. The returned setter
// reflects changes from the plugin's own editor without echoing them back.
using SetPort = std::function<void(double)>;
SetPort portControl(QFormLayout *form, QJsonObject port, double value, SetPort changed) {
    const QString symbol = port["symbol"].toString();
    const QString name = port["name"].toString(symbol);
    auto *title = label(name);
    title->setMinimumWidth(140);
    title->setMaximumWidth(220);
    const auto options = port["choices"].toArray();
    if (!options.isEmpty()) {
        auto *box = new QComboBox;
        box->setObjectName(symbol);
        box->setAccessibleName(name);
        for (auto option : options) {
            auto choice = option.toObject();
            box->addItem(choice["name"].toString(), choice["value"].toDouble());
        }
        auto reflect = [box](double n) {
            const QSignalBlocker guard(box);
            box->setCurrentIndex(box->findData(n));
        };
        reflect(value);
        QObject::connect(box, &QComboBox::activated, box, [=] { changed(box->currentData().toDouble()); });
        form->addRow(title, box);
        return reflect;
    }
    if (port["toggle"].toBool()) {
        auto *button = new QCheckBox;
        button->setObjectName(symbol);
        button->setAccessibleName(name);
        button->setChecked(value >= .5);
        QObject::connect(button, &QCheckBox::clicked, button, [=](bool on) { changed(on ? 1 : 0); });
        form->addRow(title, button);
        return [button](double n) { button->setChecked(n >= .5); };
    }
    const auto lo = port["min"].toDouble(), hi = port["max"].toDouble(1);
    const bool integral = port["integer"].toBool();
    const bool logarithmic = port["log"].toBool() && lo > 0 && hi > lo;
    constexpr int steps = 1000;
    auto *slider = new QSlider(Qt::Horizontal);
    slider->setRange(0, steps);
    slider->setAccessibleName(name);
    auto *box = number(name, lo, hi, value, integral ? 0 : 6, integral ? 1 : (hi - lo) / steps);
    box->setObjectName(symbol);
    auto *row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(box);
    form->addRow(title, row);
    auto reflect = [=](double n) {
        const QSignalBlocker guard1(box), guard2(slider);
        box->setValue(n);
        const auto clamped = box->value();
        double fraction = 0;
        if (hi > lo)
            fraction = logarithmic ? std::log(std::max(lo, clamped) / lo) / std::log(hi / lo)
                                   : (clamped - lo) / (hi - lo);
        slider->setValue(qRound(steps * fraction));
    };
    reflect(value);
    QObject::connect(slider, &QSlider::valueChanged, box, [=](int i) {
        const double t = i / double(steps);
        box->setValue(logarithmic ? lo * std::pow(hi / lo, t) : lo + t * (hi - lo));
    });
    QObject::connect(box, &QDoubleSpinBox::valueChanged, box, [=](double n) {
        reflect(n);
        changed(n);
    });
    return reflect;
}

// Shared across callers. Discovery is asynchronous and only requested when
// the Plugins tab first opens. No plugin code is loaded into the mixer.
struct Catalog : QObject {
    const QString helper;
    QProcess scan;
    QMap<QString, QJsonObject> byId;
    QString error;
    bool started = false;

    Catalog(QObject *parent, const QString &executable)
        : QObject(parent),
          helper(executable.isEmpty() ? QCoreApplication::applicationDirPath() + "/audio-matrix-effects"
                                      : executable) {
        connect(&scan, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            auto doc = QJsonDocument::fromJson(scan.readAllStandardOutput());
            if (code || status != QProcess::NormalExit || !doc.isArray()) {
                error = "Plugin scan failed. Select Scan to retry.";
                return;
            }
            byId.clear();
            for (const auto &entry : doc.array()) {
                auto plugin = entry.toObject();
                byId.insert(plugin["id"].toString(), plugin);
            }
            if (byId.isEmpty())
                error = "No compatible LV2 or LADSPA effects found.";
        });
        connect(&scan, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
                error = "The Audio Matrix effects helper is unavailable.";
        });
    }

    void refresh() {
        if (scan.state() != QProcess::NotRunning)
            return;
        started = true;
        error.clear();
        scan.start(helper, {"--scan"});
    }
};

struct Plugins final : QWidget {
    Caller *caller;
    Catalog *catalog;
    QComboBox *picker = new QComboBox;
    QPushButton *scan = new QPushButton("Scan");
    QPushButton *add = new QPushButton("Add");
    QListWidget *chain = new QListWidget;
    QPushButton *remove = new QPushButton("Remove");
    QPushButton *up = new QPushButton("Move up");
    QPushButton *down = new QPushButton("Move down");
    QPushButton *launch = new QPushButton("Open editor");
    QLabel *message = warningLabel();
    QLabel *scanStatus = warningLabel();
    QLineEdit *search = new QLineEdit;
    QSpinBox *page = new QSpinBox;
    QScrollArea *ports = new QScrollArea;
    QHash<QString, SetPort> controls;
    QProcess *editor = nullptr;
    QString editing;
    static constexpr int PerPage = 40;

    explicit Plugins(Caller *owner, Catalog *plugins) : caller(owner), catalog(plugins) {
        auto *root = new QVBoxLayout(this);
        auto *bar = new QHBoxLayout;
        root->addLayout(bar);
        picker->setObjectName("pluginPicker");
        picker->setAccessibleName("Installed effects");
        picker->setEditable(true);
        picker->setInsertPolicy(QComboBox::NoInsert);
        picker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        picker->setMinimumContentsLength(16);
        picker->completer()->setFilterMode(Qt::MatchContains);
        picker->lineEdit()->setPlaceholderText("Find an LV2 or LADSPA effect");
        bar->addWidget(picker, 1);
        bar->addWidget(add);
        bar->addWidget(scan);
        root->addWidget(scanStatus);
        chain->setObjectName("pluginChain");
        chain->setAccessibleName("Effects in processing order");
        chain->setDragDropMode(QAbstractItemView::InternalMove);
        chain->setDefaultDropAction(Qt::MoveAction);
        chain->setSelectionMode(QAbstractItemView::SingleSelection);
        chain->setAlternatingRowColors(true);
        chain->setMinimumHeight(84);
        chain->setMaximumHeight(118);
        root->addWidget(label("Drag effects to change their order. Uncheck an effect to bypass it."));
        root->addWidget(chain);
        auto *commands = new QHBoxLayout;
        root->addLayout(commands);
        commands->addWidget(up);
        commands->addWidget(down);
        commands->addWidget(remove);
        commands->addStretch();
        commands->addWidget(launch);
        root->addWidget(message);
        auto *filter = new QHBoxLayout;
        root->addLayout(filter);
        search->setPlaceholderText("Find a parameter");
        search->setClearButtonEnabled(true);
        page->setPrefix("Page ");
        page->setMinimum(1);
        filter->addWidget(search, 1);
        filter->addWidget(page);
        ports->setWidgetResizable(true);
        ports->setFrameShape(QFrame::NoFrame);
        root->addWidget(ports, 1);

        connect(&catalog->scan, &QProcess::stateChanged, this, [this](auto state) {
            if (state != QProcess::NotRunning)
                scanControls();
        });
        connect(&catalog->scan, &QProcess::errorOccurred, this, [this](auto) { scanControls(); });
        connect(&catalog->scan, &QProcess::finished, this, [this] { scanControls(); });
        connect(scan, &QPushButton::clicked, catalog, &Catalog::refresh);
        connect(picker, &QComboBox::currentTextChanged, this, [this] { updateAdd(); });
        connect(add, &QPushButton::clicked, this, [this] {
            auto desc = catalog->byId.value(picker->currentData().toString());
            if (desc.isEmpty())
                return;
            auto list = entries();
            list.append(QJsonObject{{"id", desc["id"]},
                                    {"name", desc["name"]},
                                    {"uid", QUuid::createUuid().toString(QUuid::Id128)},
                                    {"enabled", true},
                                    {"params", QJsonObject{}}});
            caller->set("plugins", list);
            rebuild(list.size() - 1);
        });
        connect(remove, &QPushButton::clicked, this, [this] {
            int i = chain->currentRow();
            auto list = entries();
            if (i < 0 || i >= list.size())
                return;
            list.removeAt(i);
            caller->set("plugins", list);
            rebuild(i);
        });
        connect(up, &QPushButton::clicked, this, [this] { moveEntry(-1); });
        connect(down, &QPushButton::clicked, this, [this] { moveEntry(1); });
        connect(chain->model(), &QAbstractItemModel::rowsMoved, this, [this] {
            QJsonArray ordered;
            auto list = entries();
            for (int n = 0; n < chain->count(); ++n)
                for (auto item : list)
                    if (item.toObject()["uid"].toString() == chain->item(n)->data(Qt::UserRole).toString())
                        ordered.append(item);
            if (ordered.size() == list.size())
                caller->set("plugins", ordered);
            selection();
        });
        connect(chain, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
            setPropertyAt(chain->row(item), "enabled", item->checkState() == Qt::Checked);
        });
        connect(chain, &QListWidget::currentRowChanged, this, [this] { selection(); });
        connect(launch, &QPushButton::clicked, this, [this] { openEditor(); });
        connect(search, &QLineEdit::textChanged, this, [this] {
            const QSignalBlocker guard(page);
            page->setValue(1);
            render();
        });
        connect(page, &QSpinBox::valueChanged, this, [this] { render(); });
        scanControls();
    }
    ~Plugins() override { closeEditor(); }

    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        if (!catalog->started)
            catalog->refresh();
    }

    QJsonArray entries() const { return caller->profile["plugins"].toArray(); }
    QJsonObject active() const { return entries().at(chain->currentRow()).toObject(); }
    QJsonObject description() const { return catalog->byId.value(active()["id"].toString()); }

    void setPropertyAt(int i, const QString &key, const QJsonValue &value) {
        auto list = entries();
        if (i < 0 || i >= list.size())
            return;
        auto item = list[i].toObject();
        item[key] = value;
        list[i] = item;
        caller->set("plugins", list);
    }
    void moveEntry(int delta) {
        const int i = chain->currentRow();
        chain->model()->moveRow({}, i, {}, delta < 0 ? i - 1 : i + 2);
    }
    void updateAdd() {
        add->setEnabled(picker->currentIndex() >= 0 &&
                        picker->currentText() == picker->itemText(picker->currentIndex()) &&
                        chain->count() < MaxPlugins);
    }
    void scanControls() {
        const bool busy = catalog->scan.state() != QProcess::NotRunning;
        scan->setEnabled(!busy);
        warn(scanStatus, busy ? QStringLiteral("Scanning installed plugins…") : catalog->error);
        if (busy)
            return;
        picker->clear();
        for (const auto &d : std::as_const(catalog->byId))
            picker->addItem(d["name"].toString() + " · " + d["format"].toString(), d["id"].toString());
        picker->model()->sort(0);
        picker->setCurrentIndex(-1);
        rebuild(chain->currentRow());
    }
    void rebuild(int selected) {
        {
            const QSignalBlocker guard(chain);
            chain->clear();
            for (auto value : entries()) {
                const auto item = value.toObject();
                auto desc = catalog->byId.value(item["id"].toString());
                auto title = item["name"].toString(item["id"].toString());
                if (desc.isEmpty() && catalog->started)
                    title += " · unavailable";
                auto *line = new QListWidgetItem(title, chain);
                line->setData(Qt::UserRole, item["uid"].toString());
                line->setCheckState(item["enabled"].toBool() ? Qt::Checked : Qt::Unchecked);
                line->setFlags(line->flags() & ~Qt::ItemIsDropEnabled);
            }
            chain->setCurrentRow(std::min(std::max(0, selected), chain->count() - 1));
        }
        selection();
        updateAdd();
    }
    void selection() {
        auto row = chain->currentRow();
        if (editor && editing != active()["uid"].toString())
            closeEditor();
        warn(message, {});
        remove->setEnabled(row >= 0);
        up->setEnabled(row > 0);
        down->setEnabled(row >= 0 && row + 1 < chain->count());
        launch->setEnabled(description()["editor"].toBool() && !editor);
        search->setEnabled(!description().isEmpty());
        const QSignalBlocker guard(search), pageGuard(page);
        search->clear();
        page->setValue(1);
        render();
    }
    void render() {
        controls.clear();
        auto *widget = new QWidget;
        auto *form = new QFormLayout(widget);
        auto effect = active();
        auto desc = description();
        const auto params = effect["params"].toObject();
        QJsonArray matches;
        for (auto entry : desc["params"].toArray()) {
            auto port = entry.toObject();
            if (port["name"].toString().contains(search->text(), Qt::CaseInsensitive))
                matches.append(port);
        }
        {
            const QSignalBlocker guard(page);
            const int pages = (matches.size() + PerPage - 1) / PerPage;
            page->setRange(1, std::max(1, pages));
            page->setSuffix(QString(" of %1").arg(pages));
            page->setVisible(pages > 1);
        }
        if (matches.isEmpty()) {
            auto *hint = label(effect.isEmpty() ? "Choose an installed effect above to start a chain."
                               : desc.isEmpty() ? "Effect unavailable. Its settings are saved."
                                                : "No matching parameters.");
            form->addRow(hint);
        }
        const int start = (page->value() - 1) * PerPage;
        for (int n = start; n < matches.size() && n < start + PerPage; ++n) {
            const auto port = matches[n].toObject();
            const auto key = port["symbol"].toString();
            const auto current = params[key].toDouble(port["default"].toDouble());
            controls.insert(key, portControl(form, port, current, [this, key](double x) {
                                auto values = active()["params"].toObject();
                                values[key] = x;
                                setPropertyAt(chain->currentRow(), "params", values);
                                if (editor)
                                    send(values);
                            }));
        }
        ports->setWidget(widget);
    }
    void send(const QJsonObject &changes) {
        editor->write(QJsonDocument(changes).toJson(QJsonDocument::Compact) + '\n');
    }
    void closeEditor() {
        if (!editor)
            return;
        auto *old = editor;
        editor = nullptr;
        old->disconnect(this);
        old->closeWriteChannel();
        old->setParent(qApp);
        connect(old, &QProcess::finished, old, &QObject::deleteLater);
        QTimer::singleShot(1000, old, &QProcess::kill);
    }
    void openEditor() {
        if (editor || !description()["editor"].toBool())
            return;
        launch->setEnabled(false);
        warn(message, {});
        const auto effect = active();
        editing = effect["uid"].toString();
        editor = new QProcess(this);
        auto done = [this](bool ok) {
            if (!editor)
                return;
            editor->deleteLater();
            editor = nullptr;
            launch->setEnabled(true);
            if (!ok)
                warn(message, "Editor unavailable. Use the controls below.");
        };
        connect(editor, &QProcess::finished, this, [=](int exit, QProcess::ExitStatus status) {
            done(!exit && status == QProcess::NormalExit);
        });
        connect(editor, &QProcess::errorOccurred, this, [=](auto e) {
            if (e == QProcess::FailedToStart)
                done(false);
        });
        connect(editor, &QProcess::readyReadStandardOutput, this, [this] {
            while (editor && editor->canReadLine()) {
                auto changes = QJsonDocument::fromJson(editor->readLine()).object();
                if (changes.isEmpty() || editing != active()["uid"].toString())
                    continue;
                auto values = active()["params"].toObject();
                for (auto p : description()["params"].toArray()) {
                    const auto port = p.toObject();
                    const auto key = port["symbol"].toString();
                    if (!changes[key].isDouble())
                        continue;
                    double x =
                        std::clamp(changes[key].toDouble(), port["min"].toDouble(), port["max"].toDouble(1));
                    if (port["integer"].toBool() || port["toggle"].toBool())
                        x = std::round(x);
                    values[key] = x;
                    if (controls.contains(key))
                        controls[key](x);
                }
                setPropertyAt(chain->currentRow(), "params", values);
            }
        });
        editor->start(catalog->helper, {"--editor", effect["id"].toString(), editing});
        if (editor)
            send(effect["params"].toObject());
    }
};

struct Participants final : ParticipantPage {
    FilterSettings presets;
    QPointer<AudioSession> audio;
    Catalog *catalog;
    QMap<QString, Caller *> callers;
    QButtonGroup *buttons = new QButtonGroup(this);
    QScrollArea *callersArea;
    QVBoxLayout *rows;
    QVBoxLayout *details;
    QSplitter *splitter = new QSplitter;
    QLabel *heading = label();
    QLabel *title = label();
    QLabel *empty = label("Join a voice call in Fluxer (Audio Matrix). In voice settings, set "
                          "Participant audio to Detect Audio Matrix to adjust individual callers here.");
    QTabWidget *tabs = nullptr;
    Caller *selected = nullptr;
    QTimer refresh;

    Participants(const QString &helper, AudioSession *session)
        : audio(session), catalog(new Catalog(this, helper)) {
        auto *root = new QVBoxLayout(this);
        setStyleSheet(
            QStringLiteral("QGroupBox::indicator { width:14px; height:14px; border:1px solid #888995; "
                           "border-radius:3px; }"
                           "QGroupBox::indicator:checked { background:%1; border-color:%2; }"
                           "QPushButton#mute:checked { color:%3; border-color:%3; background:transparent; }"
                           "QListWidget::item { padding:4px; }")
                .arg(mixerTheme().window.slider.name(), mixerTheme().window.slider.lighter().name(),
                     mixerTheme().muted.name()));
        root->setContentsMargins(18, 14, 18, 16);
        heading->setStyleSheet("font-size:14pt;font-weight:600");
        root->addWidget(heading);
        root->addWidget(
            label("Adjust each caller before Chat. Volume, mute and effects follow their Fluxer ID."));
        root->addSpacing(6);
        auto *list = new QWidget;
        rows = new QVBoxLayout(list);
        rows->setContentsMargins(0, 0, 0, 0);
        rows->addStretch();
        callersArea = scrollArea(list);
        callersArea->setMinimumWidth(294);
        splitter->addWidget(callersArea);
        auto *panel = new QWidget;
        details = new QVBoxLayout(panel);
        details->setContentsMargins(14, 0, 0, 0);
        title->setStyleSheet("font-weight:600");
        details->addWidget(title);
        splitter->addWidget(panel);
        splitter->setSizes({380, 750});
        splitter->setChildrenCollapsible(false);
        root->addWidget(splitter, 1);
        empty->setAlignment(Qt::AlignCenter);
        root->addWidget(empty, 1);
        refresh.setInterval(500);
        connect(&refresh, &QTimer::timeout, this, &Participants::reconcile);
    }

    ~Participants() override { delete tabs; }

    // Nodes and the Voices tab share a single writer. Keep a pending EQ or
    // plugin edit when muting, and never recreate an unreadable profile.
    bool setCallerMuted(const QString &id, bool muted) override {
        auto *caller = callers.value(id);
        if (caller && !caller->mute)
            return false;
        auto next = load(id);
        if (!next)
            return false;
        if (caller && caller->dirty)
            next = caller->profile;
        next->insert("muted", muted);
        if (!save(id, *next))
            return false;
        if (caller) {
            caller->sync.stop();
            caller->dirty = false;
            caller->profile = *next;
            const QSignalBlocker block(caller->mute);
            caller->mute->setChecked(muted);
            caller->mute->setText(muted ? "Muted" : "Mute");
            warn(caller->error, {});
        }
        return true;
    }

    bool openCaller(const QString &id, CallerSection section) override {
        // Nodes can be the first page visited. Refresh while hidden and
        // refuse a stale badge instead of opening another person's controls.
        reconcile();
        auto *caller = callers.value(id);
        if (!caller || !caller->effects->isEnabled())
            return false;
        select(caller);
        tabs->setCurrentIndex(int(section));
        // Defer scrolling until the main navigation has shown this page.
        // Changing callers destroys the old tabs and cancels this callback.
        QTimer::singleShot(0, tabs, [this, section] {
            if (!isVisible() || !selected || !tabs || tabs->currentIndex() != int(section))
                return;
            callersArea->ensureWidgetVisible(selected);
            auto *pane = tabs->currentWidget();
            if (!pane)
                return;
            if (section == CallerSection::Equalizer) {
                if (auto *preset = pane->findChild<QComboBox *>("eqPreset"))
                    preset->setFocus();
            } else if (section == CallerSection::Plugins) {
                auto *chain = pane->findChild<QListWidget *>("pluginChain");
                if (!chain)
                    return;
                for (int i = 0; i < chain->count(); ++i)
                    if (chain->item(i)->checkState() == Qt::Checked) {
                        chain->setCurrentRow(i);
                        break;
                    }
                chain->setFocus();
            } else {
                auto *area = qobject_cast<QScrollArea *>(pane);
                if (!area)
                    return;
                QWidget *control = area->findChild<QComboBox *>("denoise");
                if (selected->profile["denoise"] == "off" && !selected->profile.value("vocalCues")["enabled"].toBool())
                    for (const auto *key : {"gate", "compressor", "normalize", "limiter"})
                        if (selected->profile[key].toBool()) {
                            control = area->findChild<QGroupBox *>(key);
                            break;
                        }
                if (control) {
                    area->ensureWidgetVisible(control);
                    control->setFocus();
                }
            }
        });
        return true;
    }

    void select(Caller *next) {
        if (next == selected)
            return;
        int index = tabs ? tabs->currentIndex() : 0;
        delete tabs;
        tabs = nullptr;
        selected = next;
        if (!selected) {
            title->clear();
            return;
        }
        selected->effects->setChecked(true);
        title->setText("Effects for " + selected->username);
        tabs = new QTabWidget;
        tabs->setObjectName("callerSettings");
        tabs->addTab(voice(selected), "Voice");
        tabs->addTab(new CallerEqualizer(selected, presets, audio), "Equalizer");
        tabs->addTab(new Plugins(selected, catalog), "Plugins");
        tabs->setCurrentIndex(index);
        details->addWidget(tabs, 1);
    }

    void reconcile() {
        // A caller can leave during the preset name dialog's nested event loop.
        if (auto *dialog = QApplication::activeModalWidget(); dialog && isAncestorOf(dialog))
            return;
        const auto dir = ParticipantStatus::directory();
        QSet<QString> found;
        for (const auto &info : dir.entryInfoList({"*.json"}, QDir::Files | QDir::NoSymLinks)) {
            const auto peer = ParticipantStatus::read(info);
            const auto id = peer["id"].toString();
            if (id.isEmpty())
                continue;
            found.insert(id);
            auto &caller = callers[id];
            if (!caller) {
                caller = new Caller(id);
                rows->insertWidget(rows->count() - 1, caller);
                buttons->addButton(caller->effects);
                connect(caller->effects, &QPushButton::clicked, this, [this, caller] { select(caller); });
            }
            caller->refresh(peer);
        }
        for (auto it = callers.begin(); it != callers.end();) {
            if (found.contains(it.key())) {
                ++it;
                continue;
            }
            if (selected == it.value())
                select(nullptr);
            delete it.value();
            it = callers.erase(it);
        }
        if (!selected)
            for (Caller *row : std::as_const(callers))
                if (row->effects->isEnabled()) {
                    select(row);
                    break;
                }
        if (selected)
            title->setText("Effects for " + selected->username);
        heading->setText(callers.isEmpty() ? "Fluxer voices"
                                           : QString("Fluxer voices  ·  %1").arg(callers.size()));
        empty->setVisible(callers.isEmpty());
        splitter->setVisible(!callers.isEmpty());
    }

    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        reconcile();
        refresh.start();
    }
    void hideEvent(QHideEvent *event) override {
        if (auto dialog = findChild<QDialog *>("vocalCues")) dialog->close();
        refresh.stop();
        // Nodes can be shown before the last slider edit's debounce expires.
        for (auto *caller : std::as_const(callers))
            caller->flush();
        QWidget::hideEvent(event);
    }
};
} // namespace

ParticipantPage *participantPage(const QString &effectsHelper, AudioSession *audio) {
    return new Participants(effectsHelper, audio);
}
