#pragma once

enum AppState {
  STATE_CLOCK,
  STATE_TIMER_VIEW,
  STATE_TIMER_EDIT,
  STATE_TIMER_ALARM,
  STATE_STOPWATCH,
  STATE_REMINDER_HOME,
  STATE_REMINDER_LIST,
  STATE_REMINDER_EDIT,
  STATE_REMINDER_ALARM,
  STATE_SETTINGS_HOME,
  STATE_SETTINGS_MENU,
  STATE_SETTINGS_EDIT
};

struct UIContext {
  unsigned long lastRefreshMs = 0;
  unsigned long lastBlinkMs = 0;
  bool blinkState = true;
};

struct LightingContext {
  bool driverModeDirty = true;
};

struct TimerContext {
  bool reserved = false;
};

struct ReminderContext {
  bool reserved = false;
};

struct SettingsContext {
  bool reserved = false;
};

struct SystemContext {
  UIContext ui;
  LightingContext lighting;
  TimerContext timer;
  ReminderContext reminders;
  SettingsContext settings;
};