#include "application.h"

#include <esp_system.h>
#include <Arduino.h>
#include <WiFi.h>

#include "hardware_requests.h"
#include "idle_manager.h"
#include "../drivers/encoder_driver.h"
#include "navigation_manager.h"
#include "settings_flow.h"
#include "app_state.h"
#include "../core/events.h"
#include "../core/fault_tracker.h"
#include "../core/logging.h"
#include "../core/settings_store.h"
#include "../core/scheduler.h"
#include "../core/settings_store.h"
#include "../core/system_state.h"
#include "../core/time_service.h"
#include "../drivers/lcd_driver.h"
#include "../features/clock.h"
#include "../features/reminders.h"
#include "../features/stopwatch.h"
#include "../features/timer.h"
#include "../protocol/esp8266_link.h"
#include "../protocol/uart_monitor.h"
#include "../drivers/buzzer_driver.h"
#include "../features/lighting.h"

#include "../ui/screens.h"
#include "../include/version.h"


namespace {

constexpr const char* FIRMWARE_VERSION = FIRMWARE_VERSION_STRING;

SystemContext systemContext;

void runBuzzerTask(FrameContext &context);
void runEsp8266LinkTask(FrameContext &context);
void runHardwareRequestTask(FrameContext &context);
void runLightingTask(FrameContext &context);
void runTimerTask(FrameContext &context);
void runReminderCheckTask(FrameContext &context);
void runReminderAlarmTask(FrameContext &context);
void runNavMonitorTask(FrameContext &context);
void runInputTask(FrameContext &context);
void runEventTask(FrameContext &context);
void runUiTask(FrameContext &context);
void runDiagnosticsTask(FrameContext &context);

void flushUiFrame();
bool flushUiFrame(bool force);
UiScreens::TimerScreenData timerScreenData(unsigned long now);
UiScreens::StopwatchScreenData stopwatchScreenData();
UiScreens::RemindersScreenData remindersScreenData();
void logTaskRuntimeProfiles();
void logTaskRuntimeRanking(uint8_t metric);
void logOverrunAttributionSummary();

ScheduledTask scheduledTasks[] = {
  { "esp8266-link", 0, 0, 0, 1200, 0, 0, true, runEsp8266LinkTask },
  { "buzzer", 5, 0, 0, 250, 0, 0, true, runBuzzerTask },
  { "hardware", 0, 0, 0, 1500, 0, 0, true, runHardwareRequestTask },
  { "lighting", 1000, 0, 0, 1500, 0, 0, true, runLightingTask },
  { "timer", 50, 0, 0, 1000, 0, 0, true, runTimerTask },
  { "reminder-check", 1000, 0, 0, 2500, 0, 0, true, runReminderCheckTask },
  { "reminder-alarm", 50, 0, 0, 1000, 0, 0, true, runReminderAlarmTask },
  { "nav-monitor", 0, 0, 0, 50, 0, 0, true, runNavMonitorTask },
  { "input", 10, 0, 0, 1000, 0, 0, true, runInputTask },
  { "events", 0, 0, 0, 2500, 0, 0, true, runEventTask },
  { "ui", 50, 0, 0, 12000, 0, 0, true, runUiTask },
  { "diagnostics", 30000, 0, 0, 4000, 0, 0, true, runDiagnosticsTask }
};

Scheduler scheduler(scheduledTasks, sizeof(scheduledTasks) / sizeof(scheduledTasks[0]));

struct UiTaskTimingStats {
  uint32_t decisionUs = 0;
  uint32_t dataUs = 0;
  uint32_t menuDrawingUs = 0;
  uint32_t textRenderingUs = 0;
  uint32_t iconRenderingUs = 0;
  uint32_t animationRenderingUs = 0;
  uint32_t displayRenderingUs = 0;
  uint32_t spiTransferUs = 0;
  uint32_t frameUs = 0;
  uint32_t maxFrameUs = 0;
  uint32_t framesBuilt = 0;
  uint32_t framesFlushed = 0;
  uint32_t framesSkipped = 0;
  uint32_t unchangedFrames = 0;
  uint32_t fullScreenRedraws = 0;
  uint32_t unnecessaryRedraws = 0;
};

UiTaskTimingStats uiTiming;
char lastFlushedRows[2][17] = {
  "                ",
  "                "
};
bool lastUiFrameValid = false;

bool bootAnimation(unsigned long now){
  static uint8_t stage=0;
  static unsigned long lastStep=0;

  const char* frames[]={
    "Booting","Booting.","Booting..","Booting...","Booting....","Booting...","Booting....","Booting....."
  };

  if(stage==0){
    UiScreens::renderBootTitle(FIRMWARE_VERSION);
    BuzzerDriver::beep(50);
    HardwareRequests::executePending();
    lastStep=now;
    stage=1;
  }

  if(stage>=1 && stage<=8){
    if(now-lastStep>150){
      UiScreens::renderBootScreen(FIRMWARE_VERSION, frames[stage-1]);
      lastStep=now;
      if(stage==6) BuzzerDriver::beep(50);
      if(stage==8) BuzzerDriver::beep(50);
      HardwareRequests::executePending();
      stage++;
    }
  }

  if(stage>8){
    stage=0;
    return true;
  }
  return false;
}

void initHardware(){
  Serial.begin(115200);
  FaultTracker::begin();
  SettingsStore::begin();
  SettingsFlow::begin();
  SystemStateStore::begin(SettingsFlow::settings());
  
  // Initialize navigation stack
  NavigationManager::begin();
  
  // Initialize idle manager with timeout from settings
  IdleManager::begin();
  IdleManager::setIdleTimeout((IdleManager::IdleTimeout)SettingsFlow::settings().idleTimeoutSeconds);
  
  // Initialize persistent storage and restore relay states
  bool savedRelayStates[SystemState::RelayCount] = {};
  if(SettingsStore::loadRelayStates(savedRelayStates, SystemState::RelayCount)){
    LOG_INFO(LogTag::SYSTEM, "[PERSIST] Restoring relay states from NVS");
    SystemStateStore::restoreRelayStates(savedRelayStates, SystemState::RelayCount);
  } else {
    LOG_INFO(LogTag::SYSTEM, "[PERSIST] No saved relay state found, using defaults");
  }
  
  HardwareRequests::beginLocal(SettingsFlow::settings());

  if(!TimeService::begin()){
    UiScreens::renderRtcErrorScreen();
    flushUiFrame();
    while(true){
      delay(100);
    }
  }
  if(!TimeService::isRunning()){
    TimeService::adjust(DateTime(F(__DATE__), F(__TIME__)));
  }

  Esp8266Link::begin();
  EncoderDriver::begin();
  HardwareRequests::requestBacklight(SystemStateStore::current().lighting.backlightEnabled, CommandSource::SYSTEM);
  HardwareRequests::executePending();

  RemindersFeature::load();
  randomSeed(esp_random());

}

bool shouldBlinkCurrentScreen(){
  if(NavigationManager::current()==STATE_TIMER_EDIT) return true;
  if(NavigationManager::current()==STATE_TIMER_VIEW && TimerFeature::isRunning()) return true;
  if(NavigationManager::current()==STATE_REMINDER_EDIT) return true;
  if(NavigationManager::current()==STATE_SETTINGS_EDIT) return SettingsFlow::shouldBlink();
  return false;
}

bool blinkDue(unsigned long now){
  return shouldBlinkCurrentScreen() && now - systemContext.ui.lastBlinkMs > 500;
}

bool screenNeedsPeriodicRefresh(AppState state){
  switch(state){
    case STATE_CLOCK:
      return true;

    case STATE_TIMER_VIEW:
      return TimerFeature::isRunning();

    case STATE_TIMER_EDIT:
    case STATE_REMINDER_EDIT:
      return shouldBlinkCurrentScreen();

    case STATE_STOPWATCH:
      return StopwatchFeature::isRunning();

    case STATE_SETTINGS_EDIT:
      return SettingsFlow::shouldBlink();

    default:
      return false;
  }
}

bool shouldBuildUiFrame(unsigned long now, bool stateChanged){
  if(stateChanged) return true;
  if(blinkDue(now)) return true;
  if(!screenNeedsPeriodicRefresh(NavigationManager::current())) return false;
  return now - systemContext.ui.lastRefreshMs > 250;
}

bool updateBlinkState(unsigned long now){
  if(!shouldBlinkCurrentScreen()) return false;
  if(now-systemContext.ui.lastBlinkMs>500){
    systemContext.ui.blinkState=!systemContext.ui.blinkState;
    systemContext.ui.lastBlinkMs=now;
    return true;
  }
  return false;
}

void startReminderAlarm(uint8_t idx, unsigned long now){
  NavigationManager::setResumeAfterReminder(NavigationManager::current());
  Application::setLedMode(LED_REMINDER_ALARM);
  RemindersFeature::startAlarm(idx, now);
  NavigationManager::enter(STATE_REMINDER_ALARM);
}

void stopReminderAlarm(){
  AppState resumeState = NavigationManager::resumeAfterReminder();
  RemindersFeature::stopAlarm();
  Application::setLedMode(resumeState==STATE_TIMER_ALARM ? LED_TIMER_ALARM : LED_IDLE);
  NavigationManager::enter(resumeState);
}

void checkReminders(){
  RemindersFeature::check(NavigationManager::current()==STATE_REMINDER_ALARM);
}

void updateReminderAlarm(unsigned long now){
  if(NavigationManager::current()!=STATE_REMINDER_ALARM) return;
  if(RemindersFeature::updateAlarm(now)){
    BuzzerDriver::beep(80);
  }
}

void updateTimerAlarmBeep(unsigned long now){
  if(NavigationManager::current()!=STATE_TIMER_ALARM) return;
  if(TimerFeature::shouldAlarmBeep(now)){
    BuzzerDriver::beep(200);
  }
}

void resetTimerAlarm(bool restoreDuration){
  Application::setLedMode(LED_IDLE);
  TimerFeature::confirmReset();
  NavigationManager::enter(STATE_TIMER_VIEW);
}



void handleEvent(const AppEvent &event, unsigned long now){
  EventType ev = event.type;
  DeviceSettings &settings = SettingsFlow::settings();

  // STAGE 5: Log application receiving the event
  if(ev == EVENT_CLICK || ev == EVENT_DOUBLE_CLICK || ev == EVENT_LONG_PRESS){
    Serial.printf("[APP] event=%d\n", ev);
  }

  // Track user activity for idle manager
  if(ev == EVENT_CLICK || ev == EVENT_DOUBLE_CLICK || ev == EVENT_LONG_PRESS ||
     ev == EVENT_ROTATE_CW || ev == EVENT_ROTATE_CCW){
    IdleManager::notifyActivity(now);
  }

  switch(ev){
    case EVENT_TIMER_DONE:
      Application::setLedMode(LED_TIMER_ALARM);
      NavigationManager::enter(STATE_TIMER_ALARM);
      return;

    case EVENT_TIMER_ALARM_TIMEOUT:
      resetTimerAlarm(false);
      return;

    case EVENT_REMINDER_TRIGGER:
      startReminderAlarm(event.payload.reminder.index, now);
      return;

    case EVENT_REMINDER_TIMEOUT:
      stopReminderAlarm();
      return;

    default:
      break;
  }

  if(NavigationManager::current()==STATE_REMINDER_ALARM){
    if(ev==EVENT_CLICK || ev==EVENT_DOUBLE_CLICK || ev==EVENT_LONG_PRESS){
      stopReminderAlarm();
    }
    return;
  }

  // Handle long press to go home
  if(ev == EVENT_LONG_PRESS){
    LOG_INFO(LogTag::APP, "[NAV] Long press home triggered");
    NavigationManager::goHome();
    BuzzerDriver::beep(200);  // Distinct beep for long press home
    return;
  }

  if(ev==EVENT_ROTATE_CW || ev==EVENT_ROTATE_CCW){
    int step = event.payload.encoder.direction;
    if(step == 0) step = (ev==EVENT_ROTATE_CW)?1:-1;

    switch(NavigationManager::current()){
      case STATE_REMINDER_LIST:
        RemindersFeature::rotateSelected(step);
        NavigationManager::markChanged();
        BuzzerDriver::beep(20);
        break;

      case STATE_REMINDER_EDIT:
        RemindersFeature::adjustSelected(step);
        RemindersFeature::save();
        NavigationManager::markChanged();
        BuzzerDriver::beep(20);
        break;

      case STATE_TIMER_EDIT:
        Application::adjustTimerEdit(step);
        NavigationManager::markChanged();
        break;

      case STATE_SETTINGS_MENU:
        SettingsFlow::rotateMenu(step);
        break;

      case STATE_SETTINGS_EDIT:
        SettingsFlow::adjustValue(step);
        break;

      case STATE_CLOCK:
      case STATE_TIMER_VIEW:
        // === REMOVED QUICK PAUSED EDIT: Paused state now does normal screen navigation
        // Rotate between main screens regardless of timer state (IDLE/RUNNING/PAUSED)
        NavigationManager::rotateMainState(step);
        BuzzerDriver::beep(20);
        break;

      case STATE_STOPWATCH:
      case STATE_REMINDER_HOME:
      case STATE_SETTINGS_HOME:
        NavigationManager::rotateMainState(step);
        BuzzerDriver::beep(20);
        break;

      default:
        break;
    }
  }

  if(ev==EVENT_CLICK){
    switch(NavigationManager::current()){
      case STATE_CLOCK:
        ClockFeature::nextQuote(now);
        break;

      case STATE_TIMER_VIEW:
        {
          // === FIXED: Corrected IDLE state single click behavior
          // Single click handling per timer state:
          // - IDLE: enterRunning() (start timer)
          // - RUNNING: enterPaused()
          // - PAUSED: enterRunning() (resume)
          // - COMPLETE: enterEditing()
          if(TimerFeature::isRunning()){
            TimerFeature::enterPaused(now);
          } else if(TimerFeature::isPaused()){
            TimerFeature::enterRunning(now);
          } else if(TimerFeature::isComplete()){
            // COMPLETE: enter editing mode to set new time
            TimerFeature::enterEditing();
            NavigationManager::enter(STATE_TIMER_EDIT);
          } else {
            // IDLE: start the timer
            TimerFeature::enterRunning(now);
          }
        }
        break;

      case STATE_TIMER_EDIT:
        Application::advanceTimerEditField();
        NavigationManager::markChanged();
        break;

      case STATE_TIMER_ALARM:
        resetTimerAlarm(true);
        break;

      case STATE_STOPWATCH:
        {
          // Single press handling per stopwatch state (exact spec):
          // - IDLE: Start
          // - RUNNING: Pause
          // - PAUSED: Resume
          const auto& stopwatch = SystemStateStore::current().stopwatch;
          if (stopwatch.state == StopwatchStateValue::RUNNING) {
            StopwatchFeature::stop(now);
          } else if (stopwatch.state == StopwatchStateValue::PAUSED) {
            StopwatchFeature::resume(now);
          } else {
            StopwatchFeature::start(now);
          }
        }
        break;

      case STATE_REMINDER_HOME:
        NavigationManager::enter(STATE_REMINDER_LIST);
        break;

      case STATE_REMINDER_LIST:
        NavigationManager::enter(STATE_REMINDER_EDIT);
        break;

      case STATE_REMINDER_EDIT:
        RemindersFeature::advanceEditField();
        NavigationManager::markChanged();
        break;

      case STATE_SETTINGS_HOME:
        NavigationManager::enter(STATE_SETTINGS_MENU);
        break;

      case STATE_SETTINGS_MENU:
        SettingsFlow::beginEdit();
        break;

      case STATE_SETTINGS_EDIT:
        SettingsFlow::advanceField();
        break;

      default:
        break;
    }

    BuzzerDriver::beep(40);
  }

  if(ev==EVENT_DOUBLE_CLICK){
    switch(NavigationManager::current()){
      case STATE_REMINDER_EDIT:
        RemindersFeature::save();
        NavigationManager::enter(STATE_REMINDER_LIST);
        break;

      case STATE_REMINDER_LIST:
        NavigationManager::enter(STATE_REMINDER_HOME);
        BuzzerDriver::beep(80);
        break;

      case STATE_SETTINGS_EDIT:
        SettingsFlow::commitEdit(now);
        break;

      case STATE_SETTINGS_MENU:
        SettingsFlow::leaveMenu();
        break;

      case STATE_SETTINGS_HOME:
        SettingsFlow::exitToClock();
        break;

      case STATE_TIMER_VIEW:
        // === DOUBLE-CLICK FIXED: Implemented state-specific double-click behavior
        // Double click handling per timer state (exact spec):
        // - IDLE: Enter Edit mode
        // - RUNNING: Pause + Reset
        // - PAUSED: Reset
        // - COMPLETE: Reset + Return to home
        if(TimerFeature::isIdle()){
          // IDLE: Enter Edit mode (only state that enters edit on double click)
          TimerFeature::enterEditing();
          NavigationManager::enter(STATE_TIMER_EDIT);
        } else if(TimerFeature::isRunning()){
          // RUNNING: Pause + Reset
          TimerFeature::enterPaused(now);
          TimerFeature::confirmReset();
          NavigationManager::markChanged();
          BuzzerDriver::beep(40);
        } else if(TimerFeature::isPaused()){
          // PAUSED: Reset
          TimerFeature::confirmReset();
          NavigationManager::markChanged();
          BuzzerDriver::beep(40);
        } else if(TimerFeature::isComplete()){
          // COMPLETE: Reset + Return to home (clock screen)
          TimerFeature::confirmReset();
          NavigationManager::enter(STATE_CLOCK);
          NavigationManager::markChanged();
          BuzzerDriver::beep(40);
        }
        break;

      case STATE_TIMER_EDIT:
        // === DOUBLE-CLICK FIXED: EDITING: Save & Return to Paused/IDLE
        // Double click in editing: save and exit to timer view state
        TimerFeature::exitEditing();
        NavigationManager::enter(STATE_TIMER_VIEW);
        NavigationManager::markChanged();
        break;

      case STATE_STOPWATCH:
        {
          // Double click handling per stopwatch state (exact spec):
          // - IDLE: Do nothing
          // - RUNNING: Reset
          // - PAUSED: Reset
          const auto& stopwatch = SystemStateStore::current().stopwatch;
          if (stopwatch.state == StopwatchStateValue::RUNNING || stopwatch.state == StopwatchStateValue::PAUSED) {
            StopwatchFeature::reset();
            NavigationManager::markChanged();
            BuzzerDriver::beep(40);
          }
          // IDLE state: do nothing as required
        }
        break;

      default:
        break;
    }
  }

  if(ev==EVENT_LONG_PRESS){
    switch(NavigationManager::current()){
      case STATE_REMINDER_LIST:
        RemindersFeature::toggleSelectedActive();
        RemindersFeature::save();
        NavigationManager::markChanged();
        break;

      case STATE_TIMER_VIEW:
        // Long press in view state: reset timer if running or paused
        if(TimerFeature::isRunning() || TimerFeature::isPaused()){
          TimerFeature::confirmReset();
        }
        break;

      case STATE_TIMER_EDIT:
        // Long press in editing: cancel changes and exit to view state
        TimerFeature::exitEditing();
        NavigationManager::enter(STATE_TIMER_VIEW);
        break;

      case STATE_STOPWATCH:
        {
          // Long press handling per stopwatch state (exact spec):
          // - IDLE: Return to home screen
          // - RUNNING: Reset and return to home screen
          // - PAUSED: Reset and return to home screen
          const auto& stopwatch = SystemStateStore::current().stopwatch;
          if (stopwatch.state == StopwatchStateValue::RUNNING || stopwatch.state == StopwatchStateValue::PAUSED) {
            // If running or paused, first reset then go home
            StopwatchFeature::reset();
          }
          // Always return to home screen on long press, regardless of state
          NavigationManager::goHome();
          BuzzerDriver::beep(200); // Distinct beep for long press home
        }
        break;

      case STATE_TIMER_ALARM:
        resetTimerAlarm(true);
        break;

      case STATE_SETTINGS_EDIT:
        SettingsFlow::commitEdit(now);
        SettingsFlow::exitToClock();
        break;

      case STATE_SETTINGS_MENU:
      case STATE_SETTINGS_HOME:
        SettingsFlow::save();
        LightingFeature::refreshSchedule(settings);
        SettingsFlow::exitToClock();
        break;

      default:
        break;
    }
    BuzzerDriver::beep(120);
  }
}

bool processEvents(unsigned long now){
  bool processed = false;
  AppEvent event;
  while(dequeueEvent(event)){
    processed = true;
    Esp8266Link::handleStateChange(event);
    TimerFeature::handleEvent(event, now);
    LightingFeature::handleEvent(event);
    handleEvent(event, now);
  }
  return processed;
}

bool sameUiRows(const char* row0, const char* row1){
  return lastUiFrameValid &&
    strncmp(lastFlushedRows[0], row0, 16) == 0 &&
    strncmp(lastFlushedRows[1], row1, 16) == 0;
}

void rememberUiRows(const char* row0, const char* row1){
  strncpy(lastFlushedRows[0], row0, 16);
  strncpy(lastFlushedRows[1], row1, 16);
  lastFlushedRows[0][16] = '\0';
  lastFlushedRows[1][16] = '\0';
  lastUiFrameValid = true;
}

void flushUiFrame(){
  (void)flushUiFrame(false);
}

bool flushUiFrame(bool force){
  const char* row0 = UiScreens::row(0);
  const char* row1 = UiScreens::row(1);
  if(!force && sameUiRows(row0, row1)){
    uiTiming.unchangedFrames++;
    return false;
  }

  HardwareRequests::writeDisplayRows(row0, row1);
  rememberUiRows(row0, row1);
  uiTiming.framesFlushed++;
  return true;
}

UiScreens::TimerScreenData timerScreenData(unsigned long now){
  UiScreens::TimerScreenData data = {
    TimerFeature::isRunning(),
    TimerFeature::totalMillis(),
    TimerFeature::remainingMillis(now),
    TimerFeature::hours(),
    TimerFeature::minutes(),
    TimerFeature::seconds(),
    (uint8_t)TimerFeature::editField()
  };
  return data;
}

UiScreens::StopwatchScreenData stopwatchScreenData(){
  UiScreens::StopwatchScreenData data = {
    StopwatchFeature::elapsed()
  };
  return data;
}

UiScreens::RemindersScreenData remindersScreenData(){
  uint8_t nextHour = 0;
  uint8_t nextMinute = 0;
  bool hasNext = RemindersFeature::getNext(nextHour, nextMinute);

  UiScreens::RemindersScreenData data = {
    RemindersFeature::MAX_REMINDERS,
    RemindersFeature::selectedIndex(),
    RemindersFeature::selectedActive(),
    RemindersFeature::selectedHour(),
    RemindersFeature::selectedMinute(),
    (uint8_t)RemindersFeature::editField(),
    hasNext,
    nextHour,
    nextMinute,
    RemindersFeature::activeAlarmIndex(),
    RemindersFeature::activeAlarmHour(),
    RemindersFeature::activeAlarmMinute()
  };
  return data;
}

void runBuzzerTask(FrameContext &context){
  (void)context;
  HardwareRequests::serviceBuzzer();
}

void runEsp8266LinkTask(FrameContext &context){
  (void)context.nowMs;
  Esp8266Link::update();
}

void runHardwareRequestTask(FrameContext &context){
  (void)context;
  HardwareRequests::executePending();
}

void runLightingTask(FrameContext &context){
  (void)context;
  DeviceSettings &settings = SettingsFlow::settings();
  LightingFeature::refreshSchedule(settings);
}

void runTimerTask(FrameContext &context){
  unsigned long now = context.nowMs;
  TimerFeature::update(now);
  TimerFeature::updateAlarm(now);
  updateTimerAlarmBeep(now);
}

void runReminderCheckTask(FrameContext &context){
  (void)context;
  checkReminders();
}

void runReminderAlarmTask(FrameContext &context){
  updateReminderAlarm(context.nowMs);
}

void runNavMonitorTask(FrameContext &context){
  // Navigation monitoring removed - button handling now centralized in EncoderDriver
}

void runInputTask(FrameContext &context){
  (void)context;
  // Process existing encoder input
  EventType inputEvent=EncoderDriver::readEvent();
  if(inputEvent!=EVENT_NONE){
    // STAGE 2: Log events received from encoder driver (only when INPUT_DEBUG is enabled)
    #ifndef INPUT_DEBUG
    #define INPUT_DEBUG 0
    #endif
    #if INPUT_DEBUG
    Serial.printf("[INPUT] event=%d\n", inputEvent);
    #endif
    int8_t direction = 0;
    if(inputEvent==EVENT_ROTATE_CW) direction = 1;
    else if(inputEvent==EVENT_ROTATE_CCW) direction = -1;
    enqueueEncoderEvent(inputEvent, direction);
  }
}

void runEventTask(FrameContext &context){
  if(processEvents(context.nowMs)){
    runLightingTask(context);
  }
  
  // Check for idle timeout and auto-return to dashboard
  if(IdleManager::update(context.nowMs)){
    // Idle timeout reached - return to home
    if(!NavigationManager::isAtHome()){
      Serial.println("[HOME RESET] Auto-return to dashboard triggered");
      LOG_INFO(LogTag::APP, "[IDLE] Auto-return to dashboard triggered");
      NavigationManager::goHome();
      BuzzerDriver::beep(150);  // Short beep for auto-return
    }
  }
}

void runUiTask(FrameContext &context){
  NavigationManager::commit();
  const uint32_t frameStartUs = micros();
  const unsigned long now = context.nowMs;
  DeviceSettings &settings = SettingsFlow::settings();

  uiTiming.decisionUs = 0;
  uiTiming.dataUs = 0;
  uiTiming.menuDrawingUs = 0;
  uiTiming.textRenderingUs = 0;
  uiTiming.iconRenderingUs = 0;
  uiTiming.animationRenderingUs = 0;
  uiTiming.displayRenderingUs = 0;
  uiTiming.spiTransferUs = 0;
  uiTiming.frameUs = 0;

  const uint32_t decisionStartUs = micros();
  const bool stateChanged = NavigationManager::hasStateChanged();
  const bool buildFrame = shouldBuildUiFrame(now, stateChanged);
  uiTiming.decisionUs = micros() - decisionStartUs;

  if(!buildFrame){
    uiTiming.framesSkipped++;
    uiTiming.frameUs = micros() - frameStartUs;
    return;
  }

  if(stateChanged){
    NavigationManager::clearStateChanged();
  }

  const uint32_t blinkStartUs = micros();
  (void)updateBlinkState(now);
  uiTiming.animationRenderingUs += micros() - blinkStartUs;

  const AppState currentState = NavigationManager::current();
  uiTiming.framesBuilt++;

  switch(currentState){
    case STATE_CLOCK: {
      const uint32_t animationStartUs = micros();
      ClockFeature::update(now,settings.quotes,settings.format24);
      uiTiming.animationRenderingUs += micros() - animationStartUs;

      const uint32_t renderStartUs = micros();
      UiScreens::renderClockScreen(ClockFeature::timeRow(),ClockFeature::quoteRow());
      uiTiming.textRenderingUs += micros() - renderStartUs;
      break;
    }

    case STATE_TIMER_VIEW:
    case STATE_TIMER_EDIT:
    case STATE_TIMER_ALARM: {
      const uint32_t dataStartUs = micros();
      UiScreens::TimerScreenData data = timerScreenData(now);
      uiTiming.dataUs += micros() - dataStartUs;

      const uint32_t renderStartUs = micros();
      UiScreens::renderTimerScreen(currentState,data,systemContext.ui.blinkState);
      uiTiming.textRenderingUs += micros() - renderStartUs;
      break;
    }

    case STATE_STOPWATCH: {
      const uint32_t animationStartUs = micros();
      StopwatchFeature::update(now);
      uiTiming.animationRenderingUs += micros() - animationStartUs;

      const uint32_t dataStartUs = micros();
      UiScreens::StopwatchScreenData data = stopwatchScreenData();
      uiTiming.dataUs += micros() - dataStartUs;

      const uint32_t renderStartUs = micros();
      UiScreens::renderStopwatchScreen(data);
      uiTiming.textRenderingUs += micros() - renderStartUs;
      break;
    }

    case STATE_REMINDER_HOME:
    case STATE_REMINDER_LIST:
    case STATE_REMINDER_EDIT: {
      const uint32_t dataStartUs = micros();
      UiScreens::RemindersScreenData data = remindersScreenData();
      uiTiming.dataUs += micros() - dataStartUs;

      const uint32_t renderStartUs = micros();
      UiScreens::renderRemindersScreen(currentState,data,settings.format24,systemContext.ui.blinkState);
      uiTiming.menuDrawingUs += micros() - renderStartUs;
      break;
    }

    case STATE_SETTINGS_HOME:
    case STATE_SETTINGS_MENU:
    case STATE_SETTINGS_EDIT: {
      const uint32_t dataStartUs = micros();
      SettingsFlow::Snapshot snapshot = SettingsFlow::snapshot(FIRMWARE_VERSION,systemContext.ui.blinkState);
      uiTiming.dataUs += micros() - dataStartUs;

      const uint32_t renderStartUs = micros();
      UiScreens::renderSettingsScreen(currentState,settings,snapshot);
      uiTiming.menuDrawingUs += micros() - renderStartUs;
      break;
    }

    case STATE_REMINDER_ALARM: {
      const uint32_t dataStartUs = micros();
      UiScreens::RemindersScreenData data = remindersScreenData();
      uiTiming.dataUs += micros() - dataStartUs;

      const uint32_t renderStartUs = micros();
      UiScreens::renderReminderAlarmScreen(data);
      uiTiming.textRenderingUs += micros() - renderStartUs;
      break;
    }
  }

  const uint32_t displayStartUs = micros();
  const bool flushed = flushUiFrame(false);
  uiTiming.displayRenderingUs = micros() - displayStartUs;
  if(!flushed){
    uiTiming.unnecessaryRedraws++;
  }
  systemContext.ui.lastRefreshMs=now;
  uiTiming.frameUs = micros() - frameStartUs;
  if(uiTiming.frameUs > uiTiming.maxFrameUs){
    uiTiming.maxFrameUs = uiTiming.frameUs;
  }
}

void runDiagnosticsTask(FrameContext &context){
  static uint8_t logStage = 0; // Track which log line to print next (0 = idle, 1-6 = print specific logs)
  static uint32_t lastLedPerfMs = 0;
  static uint32_t lastLedPerfTx = 0;
  static uint32_t lastLedPerfAck = 0;
  static uint32_t lastLedPerfRetry = 0;
  static uint32_t lastLedPerfUartTxBytes = 0;
  
  // If we're in the middle of printing logs, only print one line per task invocation
  if(logStage > 0) {
    // Capture all diagnostics data first (only once per full log cycle)
    const SchedulerStats &schedulerStats = scheduler.stats();
    const HardwareRequestStats &hardwareStats = HardwareRequests::stats();
    const EventQueueStats &eventStats = eventQueueStats();
    const FaultSnapshot &faults = FaultTracker::snapshot();
    const FaultRecord &lastFault = faults.lastFault;
    const Esp8266LinkDiagnostics &link = Esp8266Link::diagnostics();
    const UartMonitorStats &uart = UartTrafficMonitor::stats();
    const uint32_t ledPerfElapsedMs = lastLedPerfMs == 0 ? 0 : context.nowMs - lastLedPerfMs;
    const uint32_t ledTxDelta = link.ledTx - lastLedPerfTx;
    const uint32_t ledAckDelta = link.ledAck - lastLedPerfAck;
    const uint32_t ledRetryDelta = link.ledRetry - lastLedPerfRetry;
    const uint32_t uartTxByteDelta = uart.txBytes - lastLedPerfUartTxBytes;
    const uint32_t ledTxPerMinute =
      ledPerfElapsedMs == 0 ? 0 : (uint32_t)(((uint64_t)ledTxDelta * 60000ULL) / ledPerfElapsedMs);
    const uint32_t uartTxBytesPerMinute =
      ledPerfElapsedMs == 0 ? 0 : (uint32_t)(((uint64_t)uartTxByteDelta * 60000ULL) / ledPerfElapsedMs);
    const LcdDriver::TimingStats &lcdTiming = LcdDriver::timingStats();
    
    // Print one log line per task invocation to stay under 4ms budget
    switch(logStage) {
      case 1:
        LOG_INFO(
          LogTag::APP,
          "sched loops=%lu tasks=%lu events q=%lu d=%lu drop=%u max=%u seq=%u hw q=%lu x=%lu drop=%u max=%u seq=%u age=%lums",
          (unsigned long)schedulerStats.loopCount,
          (unsigned long)schedulerStats.taskRunCount,
          (unsigned long)eventStats.queued,
          (unsigned long)eventStats.dequeued,
          eventStats.dropped,
          eventStats.maxDepth,
          eventStats.lastSequenceId,
          (unsigned long)hardwareStats.queued,
          (unsigned long)hardwareStats.executed,
          hardwareStats.dropped,
          hardwareStats.maxDepth,
          hardwareStats.lastSequenceId,
          (unsigned long)hardwareStats.maxCommandAgeMs
        );
        logStage = 2;
        return;
      case 2:
        LOG_INFO(
          LogTag::APP,
          "OVERRUN count=%lu task=%s runtime=%luus budget=%luus excess=%luus at=%lums maxLoopActual=%luus",
          (unsigned long)schedulerStats.overrunCount,
          schedulerStats.lastOverrunTaskName != nullptr ? schedulerStats.lastOverrunTaskName : "none",
          (unsigned long)schedulerStats.lastOverrunRuntimeUs,
          (unsigned long)schedulerStats.lastOverrunBudgetUs,
          (unsigned long)schedulerStats.lastOverrunExcessUs,
          (unsigned long)schedulerStats.lastOverrunTimestampMs,
          (unsigned long)schedulerStats.maxLoopRuntimeUs
        );
        logStage = 3;
        return;
      case 3:
        LOG_INFO(
          LogTag::APP,
          "LCD_TIMING clear=%luus row1=%luus row2=%luus frame=%luus setCursor=%luus print=%luus write=%luus maxFrame=%luus ops clear=%lu frame=%lu cursor=%u print=%u write=%u chars=%u rows=%u skipped=%u runs=%u/%u",
          (unsigned long)lcdTiming.clearUs,
          (unsigned long)lcdTiming.row1Us,
          (unsigned long)lcdTiming.row2Us,
          (unsigned long)lcdTiming.frameUs,
          (unsigned long)lcdTiming.setCursorUs,
          (unsigned long)lcdTiming.printUs,
          (unsigned long)lcdTiming.writeUs,
          (unsigned long)lcdTiming.maxFrameUs,
          (unsigned long)lcdTiming.clearCount,
          (unsigned long)lcdTiming.frameUpdateCount,
          (unsigned)lcdTiming.lastFrameSetCursorOps,
          (unsigned)lcdTiming.lastFramePrintOps,
          (unsigned)lcdTiming.lastFrameWriteOps,
          (unsigned)lcdTiming.lastFrameChangedChars,
          (unsigned)lcdTiming.lastFrameRowsChanged,
          (unsigned)lcdTiming.lastFrameRowsSkipped,
          (unsigned)lcdTiming.lastRow1Runs,
          (unsigned)lcdTiming.lastRow2Runs
        );
        logStage = 4;
        return;
      case 4:
        LOG_INFO(
          LogTag::APP,
          "UI_TIMING frame=%luus max=%luus decision=%luus data=%luus menu=%luus text=%luus icon=%luus animation=%luus display=%luus spi=%luus built=%lu flushed=%lu skipped=%lu unchanged=%lu full=%lu unnecessary=%lu",
          (unsigned long)uiTiming.frameUs,
          (unsigned long)uiTiming.maxFrameUs,
          (unsigned long)uiTiming.decisionUs,
          (unsigned long)uiTiming.dataUs,
          (unsigned long)uiTiming.menuDrawingUs,
          (unsigned long)uiTiming.textRenderingUs,
          (unsigned long)uiTiming.iconRenderingUs,
          (unsigned long)uiTiming.animationRenderingUs,
          (unsigned long)uiTiming.displayRenderingUs,
          (unsigned long)uiTiming.spiTransferUs,
          (unsigned long)uiTiming.framesBuilt,
          (unsigned long)uiTiming.framesFlushed,
          (unsigned long)uiTiming.framesSkipped,
          (unsigned long)uiTiming.unchangedFrames,
          (unsigned long)uiTiming.fullScreenRedraws,
          (unsigned long)uiTiming.unnecessaryRedraws
        );
        logStage = 5;
        return;
      case 5:
        LOG_INFO(
          LogTag::APP,
          "LED_STATE desired=%s/%u/%u/%u active=%s/%u/%u/%u sent=%s/%u/%u/%u pending=%s/%u/%u/%u status=%s retry=%u ackAge=%lums err=%s counts tx=%lu ack=%lu retry=%lu dupIgnored=%lu",
          link.desiredLedMode,
          link.desiredLedPower ? 1 : 0,
          link.desiredLedBrightness,
          link.desiredLedSpeed,
          link.activeLedMode,
          link.activeLedPower ? 1 : 0,
          link.activeLedBrightness,
          link.activeLedSpeed,
          link.lastSentLedMode,
          link.lastSentLedPower ? 1 : 0,
          link.lastSentLedBrightness,
          link.lastSentLedSpeed,
          link.pendingLedMode,
          link.pendingLedPower ? 1 : 0,
          link.pendingLedBrightness,
          link.pendingLedSpeed,
          Esp8266Link::ledStatusName(link.ledStatus),
          link.ledRetryCount,
          link.lastLedAckMs == 0 ? 0UL : (unsigned long)(context.nowMs - link.lastLedAckMs),
          link.lastLedErrReason,
          (unsigned long)link.ledTx,
          (unsigned long)link.ledAck,
          (unsigned long)link.ledRetry,
          (unsigned long)link.ledDuplicateIgnored
        );
        logStage = 6;
        return;
      case 6:
        LOG_INFO(
          LogTag::APP,
          "LED_PERF interval=%lums txDelta=%lu ackDelta=%lu retryDelta=%lu txRate=%lu/min uartTxBytesDelta=%lu uartTxBytesRate=%lu/min",
          (unsigned long)ledPerfElapsedMs,
          (unsigned long)ledTxDelta,
          (unsigned long)ledAckDelta,
          (unsigned long)ledRetryDelta,
          (unsigned long)ledTxPerMinute,
          (unsigned long)uartTxByteDelta,
          (unsigned long)uartTxBytesPerMinute
        );
        logStage = 7;
        return;
      case 7:
        // Call runtime profile logs which contain additional LOG_INFO calls
        logTaskRuntimeProfiles();
        logOverrunAttributionSummary();
        logStage = 8;
        return;
      case 8:
        LOG_INFO(
          LogTag::APP,
          "fault state=%s retry=%u recover=%u reset=%u syncReason=%s last=%s/%s repeat=%u reason=%s counters link=%lu proto=%lu sched=%lu hw=%lu drv=%lu uart tx=%lu/%luB rx=%lu/%luB crc=%lu to=%lu resync=%lu malformed=%lu",
          Esp8266Link::stateName(link.state),
          link.retryCount,
          link.recoveryAttemptCount,
          link.transportResetCount,
          link.lastSyncReason,
          FaultTracker::sourceName(lastFault.source),
          FaultTracker::codeName(lastFault.code),
          lastFault.repeatCount,
          link.lastRecoveryReason,
          (unsigned long)faults.counters.link,
          (unsigned long)faults.counters.protocol,
          (unsigned long)faults.counters.schedulerOverrun,
          (unsigned long)faults.counters.hardwareRequest,
          (unsigned long)faults.counters.driver,
          (unsigned long)uart.txPackets,
          (unsigned long)uart.txBytes,
          (unsigned long)uart.rxPackets,
          (unsigned long)uart.rxBytes,
          (unsigned long)uart.crcErrors,
          (unsigned long)uart.timeoutErrors,
          (unsigned long)uart.resyncCount,
          (unsigned long)uart.malformedPackets
        );
        // Reset for next full cycle
        logStage = 0;
        lastLedPerfMs = context.nowMs;
        lastLedPerfTx = link.ledTx;
        lastLedPerfAck = link.ledAck;
        lastLedPerfRetry = link.ledRetry;
        lastLedPerfUartTxBytes = uart.txBytes;
        return;
    }
  }
  
  // Full log cycle complete, start next cycle
  if(logStage == 0) {
    // Initialize state for new log cycle - capture all data once, then print one line per invocation
    lastLedPerfMs = context.nowMs;
    lastLedPerfTx = Esp8266Link::diagnostics().ledTx;
    lastLedPerfAck = Esp8266Link::diagnostics().ledAck;
    lastLedPerfRetry = Esp8266Link::diagnostics().ledRetry;
    lastLedPerfUartTxBytes = UartTrafficMonitor::stats().txBytes;
    // Start printing logs with first stage in next invocation
    logStage = 1;
    return;
  }
}

void logTaskRuntimeProfiles(){
  logTaskRuntimeRanking(0);
  logTaskRuntimeRanking(1);
  logTaskRuntimeRanking(2);
}

uint64_t taskMetricValue(const ScheduledTask &task, uint8_t metric){
  switch(metric){
    case 0:
      return task.maxRuntimeUs;
    case 1:
      return task.runCount == 0 ? 0 : task.totalRuntimeUs / task.runCount;
    case 2:
      return task.totalRuntimeUs;
  }
  return 0;
}

const char* taskMetricName(uint8_t metric){
  switch(metric){
    case 0:
      return "max";
    case 1:
      return "avg";
    case 2:
      return "total";
  }
  return "unknown";
}

void logTaskRuntimeRanking(uint8_t metric){
  constexpr uint8_t TopTaskLimit = 10;
  constexpr uint8_t MaxProfileTasks = 16;
  bool selected[MaxProfileTasks] = {};
  const uint8_t count = scheduler.taskCount();
  const uint8_t limit = count < TopTaskLimit ? count : TopTaskLimit;

  for(uint8_t rank = 0; rank < limit; ++rank){
    uint8_t bestIndex = 0;
    uint64_t bestValue = 0;
    bool found = false;

    for(uint8_t i = 0; i < count && i < MaxProfileTasks; ++i){
      if(selected[i]) continue;
      const ScheduledTask &task = scheduler.taskAt(i);
      const uint64_t value = taskMetricValue(task, metric);
      if(!found || value > bestValue){
        bestValue = value;
        bestIndex = i;
        found = true;
      }
    }

    if(!found) break;
    selected[bestIndex] = true;

    const ScheduledTask &task = scheduler.taskAt(bestIndex);
    const unsigned long avgRuntimeUs =
      task.runCount == 0 ? 0 : (unsigned long)(task.totalRuntimeUs / task.runCount);
    LOG_INFO(
      LogTag::APP,
      "[TASK_%s] rank=%u task=%s avg=%luus max=%luus last=%luus total=%lluus runs=%lu overruns=%lu budget=%luus overrunTotal=%lluus overrunExcess=%lluus",
      taskMetricName(metric),
      (unsigned)(rank + 1),
      task.name,
      (unsigned long)avgRuntimeUs,
      (unsigned long)task.maxRuntimeUs,
      (unsigned long)task.lastRuntimeUs,
      (unsigned long long)task.totalRuntimeUs,
      (unsigned long)task.runCount,
      (unsigned long)task.overrunCount,
      (unsigned long)task.budgetUs,
      (unsigned long long)task.totalOverrunRuntimeUs,
      (unsigned long long)task.totalOverrunExcessUs
    );
  }
}

void logOverrunAttributionSummary(){
  const SchedulerStats &schedulerStats = scheduler.stats();
  if(schedulerStats.overrunCount == 0){
    LOG_INFO(LogTag::APP, "OVERRUN_ROOT_CAUSE none count=0");
    return;
  }

  const ScheduledTask *leader = nullptr;
  for(uint8_t i = 0; i < scheduler.taskCount(); ++i){
    const ScheduledTask &task = scheduler.taskAt(i);
    if(leader == nullptr || task.overrunCount > leader->overrunCount){
      leader = &task;
    }
  }

  if(leader == nullptr){
    LOG_INFO(LogTag::APP, "OVERRUN_ROOT_CAUSE unknown count=%lu", (unsigned long)schedulerStats.overrunCount);
    return;
  }

  const uint32_t countSharePct =
    (uint32_t)(((uint64_t)leader->overrunCount * 100ULL) / schedulerStats.overrunCount);
  LOG_INFO(
    LogTag::APP,
    "OVERRUN_ROOT_CAUSE task=%s count=%lu share=%lu%% budget=%luus max=%luus avg=%luus overrunTotal=%lluus overrunExcess=%lluus",
    leader->name,
    (unsigned long)leader->overrunCount,
    (unsigned long)countSharePct,
    (unsigned long)leader->budgetUs,
    (unsigned long)leader->maxRuntimeUs,
    (unsigned long)(leader->runCount == 0 ? 0 : leader->totalRuntimeUs / leader->runCount),
    (unsigned long long)leader->totalOverrunRuntimeUs,
    (unsigned long long)leader->totalOverrunExcessUs
  );
}

}

namespace {

bool validClockFields(uint16_t year, uint8_t month, uint8_t day, uint8_t hour, uint8_t minute, uint8_t second){
  return year >= 2000 &&
    year <= 2099 &&
    month >= 1 &&
    month <= 12 &&
    day >= 1 &&
    day <= 31 &&
    hour <= 23 &&
    minute <= 59 &&
    second <= 59;
}

}

namespace Application {

bool setBrightness(uint8_t value){
  SystemStateStore::setBrightness(value);
  enqueueEvent(EVENT_BRIGHTNESS_CHANGED, EventSource::APP);
  return true;
}

bool setBrightnessLevel(uint8_t level){
  if(level > 10) return false;
  SystemStateStore::setBrightnessLevel(level);
  enqueueEvent(EVENT_BRIGHTNESS_CHANGED, EventSource::APP);
  return true;
}

bool setAnimationMode(AnimationMode mode){
  SystemStateStore::setAnimationMode(mode);
  enqueueEvent(EVENT_MODE_CHANGED, EventSource::APP);
  return true;
}

bool setColor(RGBColor color){
  SystemStateStore::setColor(color);
  return true;
}

bool setLedMode(LedState mode){
  SystemStateStore::setLedMode(mode);
  enqueueEvent(EVENT_MODE_CHANGED, EventSource::APP);
  return true;
}

bool setIdlePreset(LedIdlePreset preset){
  if(preset > IDLE_AMBIENT) return false;
  SystemStateStore::setIdlePreset(preset);
  return true;
}

bool setLightingEnabled(bool enabled){
  SystemStateStore::setLightingEnabled(enabled);
  return true;
}

bool setRelay(uint8_t relayNumber, bool enabled){
  bool relayStatesBefore[SystemState::RelayCount];
  SystemStateStore::getRelayStates(relayStatesBefore, SystemState::RelayCount);
  
  if(!SystemStateStore::setRelay(relayNumber, enabled)){
    return false;
  }
  
  bool relayStatesAfter[SystemState::RelayCount];
  SystemStateStore::getRelayStates(relayStatesAfter, SystemState::RelayCount);
  
  bool changed = false;
  for(uint8_t i = 0; i < SystemState::RelayCount; i++){
    if(relayStatesBefore[i] != relayStatesAfter[i]){
      changed = true;
      break;
    }
  }
  
  if(changed){
    LOG_INFO(LogTag::SYSTEM, "[PERSIST] Relay %d changed to %s", relayNumber, enabled ? "ON" : "OFF");
    SettingsStore::saveRelayStates(relayStatesAfter, SystemState::RelayCount);
  }
  
  return true;
}

bool startTimer(uint32_t nowMs){
  SystemStateStore::enterTimerRunning(nowMs);
  enqueueTimerEvent(EVENT_TIMER_STARTED);
  return true;
}

bool pauseTimer(uint32_t nowMs){
  SystemStateStore::enterTimerPaused(nowMs);
  enqueueTimerEvent(EVENT_TIMER_STOPPED);
  return true;
}

bool stopTimer(){
  SystemStateStore::confirmTimerReset();
  enqueueTimerEvent(EVENT_TIMER_STOPPED);
  return true;
}

bool resetTimer(){
  SystemStateStore::confirmTimerReset();
  return true;
}

bool setTimerDuration(uint32_t durationMs){
  if(durationMs == 0 || durationMs > 99UL * 3600UL * 1000UL + 59UL * 60UL * 1000UL + 59UL * 1000UL){
    return false;
  }
  SystemStateStore::setTimerDuration(durationMs);
  return true;
}

bool adjustTimerEdit(int step){
  const TimerState &timer = SystemStateStore::current().timer;
  uint8_t h = timer.hours;
  uint8_t m = timer.minutes;
  uint8_t s = timer.seconds;

  if(timer.editField == EDIT_HOURS){
    int next = static_cast<int>(h) + step;
    if(next < 0) next = 0;
    if(next > 99) next = 99;
    h = static_cast<uint8_t>(next);
  } else if(timer.editField == EDIT_MINUTES){
    int next = static_cast<int>(m) + step;
    if(next < 0) next = 0;
    if(next > 59) next = 59;
    m = static_cast<uint8_t>(next);
  } else {
    int next = static_cast<int>(s) + step;
    if(next < 0) next = 0;
    if(next > 59) next = 59;
    s = static_cast<uint8_t>(next);
  }

  SystemStateStore::setTimerClockFields(h, m, s);
  return true;
}

bool advanceTimerEditField(){
  const TimerEditField field = SystemStateStore::current().timer.editField;
  if(field == EDIT_HOURS) SystemStateStore::setTimerEditField(EDIT_MINUTES);
  else if(field == EDIT_MINUTES) SystemStateStore::setTimerEditField(EDIT_SECONDS);
  else SystemStateStore::setTimerEditField(EDIT_HOURS);
  return true;
}

bool setReminder(uint8_t index, uint8_t hour, uint8_t minute, bool active){
  if(!RemindersFeature::setReminder(index, hour, minute, active)) return false;
  RemindersFeature::save();
  return true;
}

bool syncClock(uint16_t year, uint8_t month, uint8_t day, uint8_t hour, uint8_t minute, uint8_t second){
  if(!validClockFields(year, month, day, hour, minute, second)) return false;
  TimeService::adjust(DateTime(year, month, day, hour, minute, second));
  return true;
}

bool setVolume(uint8_t volume){
  SystemStateStore::setAudioVolume(volume);
  return true;
}

bool setMuted(bool muted){
  SystemStateStore::setAudioMuted(muted);
  return true;
}

bool connectWifi(const char* ssid, const char* password){
  if(ssid == nullptr || ssid[0] == '\0' || password == nullptr) return false;
  WiFi.begin(ssid, password);
  return true;
}

bool applySettings(const DeviceSettings &settings, bool dirty){
  SystemStateStore::applySettings(settings, dirty);
  SystemStateStore::setBuzzerEnabled(settings.buzzer);
  SystemStateStore::setBrightnessLevel(settings.ledBrightness);
  SystemStateStore::setIdlePreset(static_cast<LedIdlePreset>(settings.idlePreset));
  enqueueEvent(EVENT_SETTINGS_LOADED, EventSource::APP);
  return true;
}

bool saveSettings(const DeviceSettings &settings){
  SettingsStore::saveDeviceSettings(settings);
  SystemStateStore::applySettings(settings, false);
  SystemStateStore::markSettingsDirty(false);
  return true;
}

void setup(){
  initHardware();
  TimerFeature::begin();

  while(!bootAnimation(millis())){
    flushUiFrame();
    HardwareRequests::executePending();
    HardwareRequests::serviceBuzzer();
  }
  flushUiFrame();

  const unsigned long now = millis();
  ClockFeature::begin(now);
  HardwareRequests::clearDisplay();
  UiScreens::clearFrame();
  lastUiFrameValid = false;
  scheduler.reset(now);
  LOG_INFO(LogTag::APP, "DeskDroid %s ready with %u scheduled tasks", FIRMWARE_VERSION, scheduler.taskCount());
}

void loop(){
  scheduler.run(millis());
  delay(1);
}

}