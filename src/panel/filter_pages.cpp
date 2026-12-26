#include "filter_pages.h"
#include "equalizer.h"
#include "filter_settings.h"
#include "mixer_widget.h"

#include <QtWidgets>

void addFilterPages(QTabWidget *tabs, MixerWidget *mixer, FilterSettings &settings) {
    QList<QPair<QString, eq::Editor *>> channels;
    int base = 0;
    for (QString ch : QStringList{"Game", "Chat", "Media", "Aux"}) {
        auto page = new QWidget;
        tabs->addTab(page, ch);
        auto layout = new QVBoxLayout(page);
        auto bar = new QHBoxLayout;
        layout->addLayout(bar);
        auto buttons = new QButtonGroup(page);
        for (int slot = 0; slot < 3; slot++) {
            auto b = new QPushButton("A2   Stream");
            b->setCheckable(true);
            buttons->addButton(b, slot);
            bar->addWidget(b);
            b->setChecked(slot == 0);
            if (slot < 2)
                mixer->addOutputEqGroup(b);
        }
        auto editor = new eq::Editor(settings, base, bar,
                                     [mixer](int slot) { return slot == 2 || mixer->isSpeaker(slot); });
        channels.append({ch, editor});
        QObject::connect(mixer, &MixerWidget::outputsChanging, editor, &eq::Editor::stopPreview);
        QObject::connect(mixer->session(), &AudioSession::metersUpdated, editor, &eq::Editor::updateMeters);
        layout->addWidget(editor);
        QObject::connect(buttons, &QButtonGroup::idClicked, editor,
                         [editor, base](int i) { editor->select(base + i); });
        base += 3;
    }
    for (const auto &channel : std::as_const(channels))
        channel.second->enableCopy(channels);
    tabs->addTab(microphonePage(settings, mixer->session()), "Microphone");
}
