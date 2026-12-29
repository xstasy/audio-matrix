#include "routing_page.h"
#include "routing_model.h"
#include "channel_icons.h"
#include "mixer_widget.h"
#include "stream_effect.h"
#include <QtWidgets>
#include <sys/file.h>

namespace {
using namespace AppRouting;
using namespace MatrixLayout;
QString level(const QJsonObject &rule) {
    const auto v = QString::number(rule["value"].toDouble(), 'f', 1);
    if (rule["mode"] == "normalize")
        return v + " LUFS";
    if (rule["mode"] == "start")
        return v + " dB at start";
    return "Unchanged";
}

bool editRule(QWidget *parent, const Layout &config, QJsonObject &rule) {
    QDialog d(parent);
    d.setWindowTitle("Playback rule");
    auto form = new QFormLayout(&d);
    form->setContentsMargins(20, 20, 20, 20);
    auto hint = new QLabel("Match any combination of fields. All filled fields must match. "
                           "A browser can expose one shared stream for several tabs.");
    hint->setWordWrap(true);
    hint->setMinimumWidth(430);
    form->addRow(hint);
    auto field = [&](const QString &label, const QString &key, const QString &placeholder) {
        auto input = new QLineEdit(rule[key].toString());
        input->setObjectName(key);
        input->setMaxLength(200);
        input->setPlaceholderText(placeholder);
        form->addRow(label, input);
        return input;
    };
    auto app = field("Application", "app", "Exact name, e.g. Firefox");
    auto binary = field("Executable", "binary", "Exact filename, e.g. game.exe");
    auto title = field("Stream contains", "title", "A tab title or stream name");
    auto destination = new QComboBox;
    destination->setObjectName("destination");
    for (const auto &bus : config.buses)
        destination->addItem(ChannelIcons::busIcon(bus), bus.name, bus.id);
    destination->setCurrentIndex(config.index(rule["bus"].toString()));
    destination->setPlaceholderText("Choose a channel");
    form->addRow("Channel", destination);
    auto mode = new QComboBox;
    mode->addItem("Leave unchanged", "keep");
    mode->addItem("Set starting volume", "start");
    mode->addItem("Normalize continuously", "normalize");
    mode->setCurrentIndex(std::max(0, mode->findData(rule["mode"].toString())));
    form->addRow("Volume", mode);
    auto value = new QDoubleSpinBox;
    value->setDecimals(1);
    value->setSingleStep(1);
    form->addRow("Level", value);
    auto adjust = [=] {
        const bool normalize = mode->currentData() == "normalize";
        value->setEnabled(mode->currentIndex() != 0);
        value->setRange(normalize ? -40 : -60, normalize ? -5 : 12);
        value->setSuffix(normalize ? " LUFS" : " dB");
        value->setValue(normalize ? -18 : 0);
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, &d, adjust);
    adjust();
    if (rule.contains("value"))
        value->setValue(rule["value"].toDouble());
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
        if (destination->currentIndex() < 0 ||
            (app->text().trimmed().isEmpty() && binary->text().trimmed().isEmpty() &&
             title->text().trimmed().isEmpty())) {
            QMessageBox::information(&d, "Playback rule", "Choose a channel and enter at least one match.");
            return;
        }
        rule = {{"id", rule["id"].toString(QUuid::createUuid().toString(QUuid::Id128))},
                {"app", app->text().trimmed()},
                {"binary", binary->text().trimmed()},
                {"title", title->text().trimmed()},
                {"bus", destination->currentData().toString()},
                {"mode", mode->currentData().toString()},
                {"value", value->value()}};
        d.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    return d.exec() == QDialog::Accepted;
}

QTreeWidget *table(const QStringList &labels) {
    auto t = new QTreeWidget;
    t->setHeaderLabels(labels);
    t->setRootIsDecorated(false);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setAlternatingRowColors(true);
    t->header()->setSectionResizeMode(QHeaderView::Stretch);
    t->setUniformRowHeights(true);
    t->setStyleSheet(
        "QTreeView::item{padding:6px} QTreeView{alternate-background-color:rgba(128,128,128,18)}");
    return t;
}

struct Playback {
    Application app{};
    QString actual, manualBus, status, awaiting, denied, approved, moving;
    bool seen = false, manual = false, protectedRoute = false, adjusted = false;
    float trim = 0;
    QJsonObject applied;
    std::unique_ptr<StreamEffect> current, staged;
    QJsonObject stagedRule;
    QElapsedTimer waiting;
    QString route(const AudioSession *session) const {
        return current && actual == current->sink() ? current->target() : session->destination(app.sink);
    }
};
} // namespace

struct RoutingPage::State {
    RoutingPage *page;
    MixerWidget *mixer;
    AudioSession *session;
    Layout config;
    QMap<QString, std::shared_ptr<Playback>> streams;
    QTreeWidget *rules, *live;
    QPushButton *allow, *deny, *resume, *create, *edit, *up, *down, *remove;
    QDoubleSpinBox *trim;
    QLabel *message, *policyStatus;
    QProcess policyProbe;
    QTimer retryProbe;
    int pending = 0;
    bool stopping = false;
    explicit State(RoutingPage *page, MixerWidget *mixer)
        : page(page), mixer(mixer), session(mixer->session()), config(load()) {
        auto root = new QVBoxLayout(page);
        root->setContentsMargins(18, 14, 18, 16);
        root->addWidget(
            new QLabel("Playback rules   ·   The most specific match wins. Move a rule up to break a tie."));
        policyStatus = new QLabel;
        policyStatus->setWordWrap(true);
        policyStatus->setStyleSheet("color:#ffca65");
        policyStatus->hide();
        root->addWidget(policyStatus);
        retryProbe.setSingleShot(true);
        QObject::connect(&retryProbe, &QTimer::timeout, page, [this] {
            if (policyProbe.state() != QProcess::NotRunning) {
                policyProbe.kill();
                return;
            }
            retryProbe.start(3000);
            policyProbe.start("pw-metadata", {"-n", "default", "0", "audio.matrix.policy.version"});
        });
        auto report = [this](bool active) {
            policyStatus->setText(
                "Audio Matrix could not verify the current WirePlumber policy. "
                "Audio may play on the default output before a rule applies. "
                "Check Fluxer and Discord routing before sharing. Avoid selecting private volume filters in other apps.");
            policyStatus->setVisible(!active);
            retryProbe.start(active ? 30000 : 10000);
        };
        QObject::connect(&policyProbe, &QProcess::finished, page, [this, report](int status) {
            const auto output = policyProbe.readAllStandardOutput();
            report(status == 0 && output.contains("key:'audio.matrix.policy.version' value:'3'"));
        });
        QObject::connect(&policyProbe, &QProcess::errorOccurred, page,
                         [report](QProcess::ProcessError error) {
                             if (error == QProcess::FailedToStart)
                                 report(false);
                         });
        retryProbe.start(0);
        rules = table({"Application", "Executable", "Stream contains", "Channel", "Volume"});
        rules->setObjectName("playbackRules");
        root->addWidget(rules, 1);
        auto row = new QHBoxLayout;
        auto button = [&](const QString &text, auto callback) {
            auto b = new QPushButton(text);
            row->addWidget(b);
            QObject::connect(b, &QPushButton::clicked, page, callback);
            return b;
        };
        button("Add rule…", [this] { change(-1); });
        edit = button("Edit…", [this] { change(ruleIndex()); });
        up = button("Move up", [this] { reorder(-1); });
        down = button("Move down", [this] { reorder(1); });
        remove = button("Remove", [this] {
            auto array = config.rules;
            const auto i = ruleIndex();
            if (i < 0)
                return;
            array.removeAt(i);
            save(array, std::min(i, int(array.size()) - 1));
        });
        row->addStretch();
        root->addLayout(row);
        message = new QLabel;
        message->setWordWrap(true);
        message->setTextFormat(Qt::PlainText);
        root->addWidget(message);
        live = table({"Playing now", "Executable", "Channel", "Winning rule", "Status"});
        live->setObjectName("activePlayback");
        root->addWidget(live, 1);
        row = new QHBoxLayout;
        create = button("Rule from stream…", [this] {
            auto p = selected();
            if (!p)
                return;
            QJsonObject rule{
                {"app", p->app.name}, {"binary", p->app.binary}, {"bus", p->route(session).mid(4)}};
            if (namedStream(p->app.title))
                rule["title"] = p->app.title;
            change(-1, rule);
        });
        resume = button("Resume automatic", [this] {
            if (auto p = selected()) {
                p->manual = false;
                p->manualBus.clear();
                p->denied.clear();
                reconcile();
            }
        });
        row->addStretch();
        row->addWidget(new QLabel("Stream trim"));
        trim = new QDoubleSpinBox;
        trim->setDecimals(1);
        trim->setRange(-60, 12);
        trim->setSuffix(" dB");
        trim->setKeyboardTracking(false);
        row->addWidget(trim);
        QObject::connect(trim, &QDoubleSpinBox::valueChanged, page, [this](double value) {
            if (auto p = selected(); p && p->current) {
                p->trim = value;
                p->adjusted = true;
                p->current->adjust(value, p->app.muted);
            }
        });
        allow = button("Allow on A2", [this] { decision(true); });
        deny = button("Keep private", [this] { decision(false); });
        root->addLayout(row);
        QObject::connect(live, &QTreeWidget::currentItemChanged, page, [this] { selection(); });
        QObject::connect(rules, &QTreeWidget::currentItemChanged, page, [this] { selection(); });
        QObject::connect(rules, &QTreeWidget::itemDoubleClicked, edit, &QPushButton::click);
        QObject::connect(session, &AudioSession::applicationsChanged, page, [this] { reconcile(); });
        QObject::connect(mixer, &MixerWidget::manualRoute, page, [this](uint32_t app, int index) {
            for (auto &p : streams) {
                if (p->app.index != app)
                    continue;
                p->manualBus = config.buses[index - 1].id;
                p->manual = true;
                p->approved.clear();
                p->denied.clear();
            }
            reconcile();
        });
        rebuild(0);
    }
    ~State() {
        policyProbe.disconnect(page);
        if (policyProbe.state() != QProcess::NotRunning) {
            policyProbe.kill();
            policyProbe.waitForFinished(500);
        }
    }

    int ruleIndex() const { return rules->indexOfTopLevelItem(rules->currentItem()); }
    std::shared_ptr<Playback> selected() const {
        auto item = live->currentItem();
        return item ? streams.value(item->data(0, Qt::UserRole).toString()) : nullptr;
    }
    void selection() {
        const auto i = ruleIndex();
        edit->setEnabled(i >= 0);
        up->setEnabled(i > 0);
        down->setEnabled(i >= 0 && i + 1 < config.rules.size());
        remove->setEnabled(i >= 0);
        auto p = selected();
        create->setEnabled(bool(p));
        resume->setEnabled(p && !p->protectedRoute && (p->manual || !p->denied.isEmpty()));
        const bool asking = p && !p->awaiting.isEmpty();
        allow->setVisible(asking);
        deny->setVisible(asking);
        QSignalBlocker block(trim);
        trim->setEnabled(p && p->current && !p->protectedRoute);
        if (!trim->hasFocus())
            trim->setValue(p ? p->trim : 0);
    }
    void decision(bool agree) {
        const auto p = selected();
        if (!p || p->awaiting.isEmpty())
            return;
        if (agree)
            p->approved = p->awaiting;
        else {
            p->denied = p->awaiting;
            if (p->manual)
                p->manualBus.clear();
        }
        reconcile();
    }
    void change(int i, QJsonObject rule = {}) {
        if (i >= 0)
            rule = config.rules.at(i).toObject();
        if (!editRule(page, config, rule))
            return;
        auto array = config.rules;
        if (i >= 0)
            array[i] = rule;
        else {
            i = array.size();
            array.append(rule);
        }
        save(array, i);
    }
    void reorder(int delta) {
        const int i = ruleIndex(), j = i + delta;
        auto array = config.rules;
        if (i < 0 || j < 0 || j >= array.size())
            return;
        const auto value = array.takeAt(i);
        array.insert(j, value);
        save(array, j);
    }
    void save(const QJsonArray &array, int selected) {
        QFile lock(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) +
                   "/audio-matrix-layout.lock");
        if (!lock.open(QIODevice::ReadWrite) || ::flock(lock.handle(), LOCK_EX | LOCK_NB) != 0) {
            QMessageBox::warning(page, "Routing", "Another edit is in progress. Try again when it finishes.");
            return;
        }
        auto fresh = load();
        if (toJson(fresh) != toJson(config)) {
            QMessageBox::warning(page, "Routing",
                                 "The layout changed. Review the refreshed rules and try again.");
            page->refreshLayout();
            return;
        }
        fresh.rules = array;
        if (!MatrixLayout::save(fresh)) {
            QMessageBox::warning(page, "Routing",
                                 "Could not save playback rules. The existing rules are unchanged.");
            return;
        }
        config = fresh;
        rebuild(selected);
        reconcile();
    }
    void rebuild(int index) {
        rules->clear();
        for (const auto &v : config.rules) {
            auto r = v.toObject();
            const auto bus = config.buses.value(config.index(r["bus"].toString()));
            auto item = new QTreeWidgetItem(rules, {r["app"].toString(), r["binary"].toString(),
                                                    r["title"].toString(), bus.name, level(r)});
            item->setIcon(3, ChannelIcons::busIcon(bus));
            for (int i = 0; i < 5; ++i)
                item->setToolTip(i, item->text(i));
        }
        rules->setCurrentItem(rules->topLevelItem(index));
        selection();
    }
    void drop(std::unique_ptr<StreamEffect> &filter) {
        if (filter)
            session->setEffectTarget(filter->sink(), {});
        filter.reset();
    }

    // Stage first. A move is confirmed only when the server reports the new
    // sink for this same stream serial. Keep the old filter alive until then.
    void route(Playback &p, int winning, const QSet<QString> &shared) {
        auto actual = session->sinkName(p.app.sink);
        // These streams already have an explicit, private pre-Chat route.
        // Applying title rules or moving them here could bypass a saved mute.
        if (actual.startsWith("matrix_participant_") || p.app.node.startsWith("matrix_participant_")) {
            p.status = "Participant processing";
            p.awaiting.clear();
            return;
        }
        p.awaiting.clear();
        if (actual.isEmpty()) {
            p.status = "Waiting for endpoint";
            return;
        }
        if (p.current)
            p.current->adjust(p.trim, p.app.muted);
        if (!p.moving.isEmpty()) {
            if (p.moving == actual) {
                drop(p.current);
                p.current = std::move(p.staged);
                p.applied = p.stagedRule;
                p.approved.clear();
                if (p.current) {
                    p.trim = p.stagedRule["trim"].toDouble();
                    p.current->adjust(p.trim, p.app.muted);
                }
                p.moving.clear();
                p.actual = actual;
            } else if (p.waiting.elapsed() < 1800) {
                p.status = "Verifying move…";
                return;
            } else {
                drop(p.staged);
                p.moving.clear();
                p.manual = true;
                p.manualBus.clear();
                p.status = "Move failed · previous route kept";
                return;
            }
        }
        if (!p.actual.isEmpty() && p.actual != actual) {
            // Another mixer or the Nodes editor moved the stream.
            p.manual = true;
            p.manualBus.clear();
            p.approved.clear();
            drop(p.current);
            drop(p.staged);
        }
        p.actual = actual;
        if (p.protectedRoute || (p.manual && p.manualBus.isEmpty())) {
            drop(p.staged);
            p.approved.clear();
            p.status = p.protectedRoute ? "Manual connection or direct playback" : "Manual route";
            return;
        }

        auto rule = winning < 0 ? QJsonObject{} : config.rules.at(winning).toObject();
        auto origin = p.route(session);
        auto from = origin.startsWith("bus_") ? origin.mid(4) : QString{};
        if (origin == "bus_stream")
            from = "stream";
        QString bus = p.manual ? p.manualBus : playbackBus(rule, p.app);
        if (bus.isEmpty() && p.current)
            bus = from;
        if (bus.isEmpty()) {
            p.approved.clear();
            drop(p.staged);
            p.status = "Default";
            return;
        }
        const int dest = config.index(bus);
        if (dest < 0 || !session->hasSink(config.buses[dest].endpoint())) {
            p.status = "Channel unavailable";
            return;
        }
        const auto endpoint = config.buses[dest].endpoint();
        const auto consent = origin + "|" + bus + "|" + rule["id"].toString();
        if (p.approved != consent)
            p.approved.clear();
        if (needsConsent(config, shared, from, bus) && p.approved != consent) {
            drop(p.staged);
            if (p.denied == consent)
                p.status = "Kept private";
            else {
                p.awaiting = consent;
                p.status = "Share " + config.buses[dest].name + " on A2?";
            }
            return;
        }
        p.denied.clear();
        const bool normalize = rule["mode"] == "normalize";
        const bool wantsGain = normalize || rule["mode"] == "start";
        const bool gain = wantsGain && p.app.serial.toULongLong();
        const double value =
            std::clamp(rule["value"].toDouble(), normalize ? -40. : -60., normalize ? -5. : 12.);
        const double initial = p.adjusted ? p.trim : normalize ? 0. : value;
        QJsonObject desired{{"bus", bus}, {"mode", rule["mode"]}, {"value", value}};
        if (gain && p.current && p.current->alive() && p.current->target() == endpoint &&
            p.applied["mode"] == desired["mode"] && p.applied["value"] == desired["value"]) {
            drop(p.staged);
            p.status = normalize ? QString::number(p.current->correction(), 'f', 1) + " dB" +
                                       (p.current->limited() ? " · Limited" : " · Normalizing")
                                 : QString::number(p.trim, 'f', 1) + " dB";
            return;
        }
        if (!gain && endpoint == actual) {
            drop(p.staged);
            p.status = wantsGain  ? "Volume unavailable · no PipeWire serial"
                       : p.manual ? "Manual route"
                                  : "Routed";
            p.approved.clear();
            return;
        }
        QString target = endpoint;
        if (gain) {
            desired["trim"] = initial;
            if (!p.staged || p.stagedRule != desired) {
                drop(p.staged);
                auto next = std::make_unique<StreamEffect>();
                if (!next->open(endpoint, p.app.name, normalize, value, initial,
                                p.app.serial.toULongLong())) {
                    p.status = "Gain unavailable · check voice.so";
                    p.manual = true;
                    p.manualBus.clear();
                    return;
                }
                p.staged = std::move(next);
                p.stagedRule = desired;
                session->setEffectTarget(p.staged->sink(), endpoint);
                p.waiting.restart();
            }
            p.staged->adjust(initial, p.app.muted);
            target = p.staged->sink();
            if (!session->hasSink(target) || !p.staged->ready()) {
                p.status = "Preparing volume…";
                if (!p.staged->alive() || p.waiting.elapsed() > 3000) {
                    drop(p.staged);
                    p.manual = true;
                    p.manualBus.clear();
                    p.status = "Volume path unavailable";
                }
                return;
            }
        } else {
            drop(p.staged);
            p.stagedRule = desired;
        }
        if (session->moveApplication(p.app.index, target)) {
            p.waiting.restart();
            p.moving = target;
            p.status = "Moving…";
        } else
            p.status = "Move unavailable";
    }
    void reconcile() {
        if (stopping)
            return;
        for (auto &p : streams)
            p->seen = false;
        QSet<QString> shared{"stream"};
        for (int i = 0; i < config.buses.size(); ++i)
            if (mixer->sendEnabled(i, 2))
                shared.insert(config.buses[i].id);
        QFile direct(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) +
                     "/audio-matrix-direct.json");
        QString reserved;
        if (direct.open(QIODevice::ReadOnly))
            reserved = QJsonDocument::fromJson(direct.readAll()).object()["app"].toString();
        QFile connections(QFileInfo(path()).dir().filePath("Nodes.json"));
        QJsonArray manual;
        if (connections.open(QIODevice::ReadOnly))
            manual = QJsonDocument::fromJson(connections.readAll()).array();
        int asking = 0;
        for (const auto &app : session->applications()) {
            auto &ptr = streams[app.serial];
            if (!ptr)
                ptr = std::make_shared<Playback>();
            auto &p = *ptr;
            p.seen = true;
            p.app = app;
            p.protectedRoute = (!reserved.isEmpty() && app.node == reserved) || savedOverride(manual, app);
            const auto i = winner(config.rules, app);
            route(p, i, shared);
            if (!p.awaiting.isEmpty())
                ++asking;
        }
        for (auto it = streams.begin(); it != streams.end();) {
            if (it.value()->seen) {
                ++it;
                continue;
            }
            drop(it.value()->staged);
            drop(it.value()->current);
            it = streams.erase(it);
        }
        if (pending != asking) {
            pending = asking;
            emit page->pendingChanged(pending);
        }
        message->setText(pending ? "Select a pending stream to allow A2 sharing or keep it private. Its "
                                   "current route stays active until you decide."
                                 : "Live streams   ·   Select a stream to create a rule. Shared browser "
                                   "streams use the browser rule.");
        QSet<QString> remaining(streams.keyBegin(), streams.keyEnd());
        for (int i = live->topLevelItemCount() - 1; i >= 0; --i) {
            auto *item = live->topLevelItem(i);
            const auto id = item->data(0, Qt::UserRole).toString();
            if (!remaining.remove(id))
                delete live->takeTopLevelItem(i);
            else
                render(item, *streams[id]);
        }
        for (const auto &id : remaining) {
            auto item = new QTreeWidgetItem(live);
            item->setData(0, Qt::UserRole, id);
            render(item, *streams[id]);
        }
        if (!live->currentItem())
            live->setCurrentItem(live->topLevelItem(0));
        selection();
    }
    void render(QTreeWidgetItem *item, const Playback &p) {
        const auto i = winner(config.rules, p.app);
        auto id = p.route(session);
        auto bus = config.buses.value(config.index(id.mid(4)));
        const QStringList fields{p.app.caption(), p.app.binary, bus.name.isEmpty() ? id : bus.name,
                                 i < 0 ? "—" : describe(config.rules.at(i).toObject()), p.status};
        for (int n = 0; n < fields.size(); ++n) {
            item->setText(n, fields[n]);
            item->setToolTip(n, fields[n]);
        }
        item->setForeground(4, p.awaiting.isEmpty() ? QBrush() : QBrush(mixerTheme().accent));
    }
};

RoutingPage::RoutingPage(MixerWidget *mixer) : state(std::make_unique<State>(this, mixer)) {}
RoutingPage::~RoutingPage() = default;
void RoutingPage::refreshLayout(const QString &removed, const QString &replacement) {
    state->config = MatrixLayout::load();
    if (!removed.isEmpty() && state->config.index(replacement) >= 0) {
        for (const auto &p : state->streams) {
            if (p->manualBus == removed)
                p->manualBus = replacement;
            if (p->actual == "bus_" + removed) {
                // The helper completed the transfer. Ignore pre-commit Pulse
                // snapshots until the new destination has been observed.
                p->moving = "bus_" + replacement;
                p->waiting.restart();
            }
            for (auto *filter : {p->current.get(), p->staged.get()}) {
                if (filter && filter->target() == "bus_" + removed) {
                    filter->transferredTo("bus_" + replacement);
                    state->session->setEffectTarget(filter->sink(), filter->target());
                }
            }
        }
    }
    state->rebuild(0);
    state->reconcile();
}
void RoutingPage::releaseStreams() {
    state->stopping = true;
    for (const auto &p : state->streams) {
        for (const auto &fx : {p->current.get(), p->staged.get()})
            if (fx && (p->actual == fx->sink() || p->moving == fx->sink()))
                state->session->moveApplication(p->app.index, fx->target());
    }
    state->session->finishMoves();
}
