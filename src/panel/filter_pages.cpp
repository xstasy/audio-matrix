#include "filter_pages.h"
#include "equalizer.h"
#include "filter_settings.h"
#include "mixer_widget.h"
#include "channel_icons.h"
#include "voice_controls.h"

#include <QtWidgets>

namespace {
// Keep long device names and the preset controls from forcing a wide main window.
class EqToolbar : public QBoxLayout {
  public:
    QHBoxLayout *outputs = new QHBoxLayout;
    QHBoxLayout *presets = new QHBoxLayout;

    EqToolbar() : QBoxLayout(LeftToRight) {
        addLayout(outputs);
        addLayout(presets, 1);
    }
    QSize minimumSize() const override {
        auto size = QBoxLayout::minimumSize();
        size.setWidth(qMax(outputs->minimumSize().width(), presets->minimumSize().width()));
        return size;
    }
    void setGeometry(const QRect &rect) override {
        const int needed = outputs->minimumSize().width() + spacing() + presets->minimumSize().width();
        setDirection(rect.width() < needed ? TopToBottom : LeftToRight);
        QBoxLayout::setGeometry(rect);
    }
};
} // namespace

void addFilterPages(QTabWidget *tabs, MixerWidget *mixer, FilterSettings &settings) {
    QList<QPair<QString, eq::Editor *>> channels;
    const auto &layoutConfig = mixer->layoutConfig();
    for (const auto &bus : layoutConfig.buses) {
        const int base = bus.slot * 3;
        const auto &ch = bus.name;
        auto page = new QWidget;
        page->setProperty("channelId", bus.id);
        const int idx = tabs->addTab(page, ChannelIcons::busIcon(bus), QString(ch).replace("&", "&&"));
        tabs->setTabToolTip(idx, ch);
        auto layout = new QVBoxLayout(page);
        auto bar = new EqToolbar;
        layout->addLayout(bar);
        auto buttons = new QButtonGroup(page);
        for (int slot = 0; slot < 3; slot++) {
            if (!layoutConfig.enabled(slot)) continue;
            auto b = new QPushButton;
            b->setProperty("output", slot);
            b->setCheckable(true);
            buttons->addButton(b, slot);
            bar->outputs->addWidget(b);
            b->setChecked(slot == 0);
            mixer->addOutputEqGroup(b);
        }
        auto chat = bus.id == "chat" ? VoiceControls::chatOutputs(settings) : nullptr;
        if (chat)
            QObject::connect(buttons, &QButtonGroup::idClicked, chat, &QStackedWidget::setCurrentIndex);
        auto editor = new eq::Editor(settings, base, bar->presets,
                                     [mixer](int slot) { return slot == 2 || mixer->isSpeaker(slot); }, chat);
        channels.append({ch, editor});
        QObject::connect(mixer, &MixerWidget::outputsChanging, editor, &eq::Editor::stopPreview);
        QObject::connect(mixer->session(), &AudioSession::metersUpdated, editor, &eq::Editor::updateMeters);
        layout->addWidget(editor);
        QObject::connect(buttons, &QButtonGroup::idClicked, editor,
                         [editor, base](int i) { editor->select(base + i); });
    }
    for (const auto &channel : std::as_const(channels))
        channel.second->enableCopy(channels);
    auto mic = microphonePage(settings, mixer->session());
    mic->setProperty("channelId", "mic");
    const int micIndex = tabs->addTab(mic, ChannelIcons::stripIcon(0), "Mic");
    tabs->setTabToolTip(micIndex, "Microphone");
    tabs->tabBar()->setAccessibleTabName(micIndex, "Microphone");
}
