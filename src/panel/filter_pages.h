#pragma once

class AudioSession;
class FilterSettings;
class QWidget;
class MixerWidget;
class QTabWidget;

void addFilterPages(QTabWidget *tabs, MixerWidget *mixer, FilterSettings &settings);
QWidget *microphonePage(FilterSettings &settings, AudioSession *audio);
