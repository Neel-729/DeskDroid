#include "lighting.h"
#include "../core/time_service.h"
#include "../core/system_state.h"

namespace {

uint16_t minutesSinceMidnight(uint8_t hour, uint8_t minute){
  return (uint16_t)hour * 60 + minute;
}

bool isWithinLightSchedule(const DeviceSettings &settings, const DateTime &now){
  uint16_t current = minutesSinceMidnight(now.hour(), now.minute());
  uint16_t start = minutesSinceMidnight(settings.lightsOnHour, settings.lightsOnMinute);
  uint16_t end = minutesSinceMidnight(settings.lightsOffHour, settings.lightsOffMinute);

  if(start == end) return true;
  if(start < end) return current >= start && current < end;
  return current >= start || current < end;
}

} // anonymous namespace

void refreshLighting(const DeviceSettings &settings){
  const bool scheduleAllowsOutput = !settings.autoLights || isWithinLightSchedule(settings, TimeService::now());
  SystemStateStore::setLightingScheduleAllowed(scheduleAllowsOutput);
  SystemStateStore::setBacklightEnabled(settings.brightness && scheduleAllowsOutput);
}