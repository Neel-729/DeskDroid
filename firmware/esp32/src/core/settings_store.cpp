#include "settings_store.h"

#include "../app/application_commands.h"
#include <Preferences.h>

namespace {
Preferences prefs;
}

namespace SettingsStore {

void begin(){
  prefs.begin("DeskDroid", false);
}

void loadDeviceSettings(DeviceSettings &settings){
  settings.buzzer = prefs.getBool("buzzer", true);
  settings.quotes = prefs.getBool("quotes", true);
  settings.format24 = prefs.getBool("24h", true);
  settings.brightness = prefs.getUChar("bright", 1);
  settings.autoLights = prefs.getBool("autol", true);
  settings.lightsOnHour = prefs.getUChar("lonh", 5);
  settings.lightsOnMinute = prefs.getUChar("lonm", 30);
  settings.lightsOffHour = prefs.getUChar("loffh", 22);
  settings.lightsOffMinute = prefs.getUChar("loffm", 30);
  settings.ledBrightness = prefs.getUChar("ledb", 6);
  settings.idlePreset = prefs.getUChar("ledmode", 1);
}

void saveDeviceSettings(const DeviceSettings &settings){
  prefs.putBool("buzzer",settings.buzzer);
  prefs.putBool("quotes",settings.quotes);
  prefs.putBool("24h",settings.format24);
  prefs.putUChar("bright",settings.brightness);
  prefs.putUChar("ledb", settings.ledBrightness);
  prefs.putUChar("ledmode", settings.idlePreset);
  prefs.putBool("autol", settings.autoLights);
  prefs.putUChar("lonh", settings.lightsOnHour);
  prefs.putUChar("lonm", settings.lightsOnMinute);
  prefs.putUChar("loffh", settings.lightsOffHour);
  prefs.putUChar("loffm", settings.lightsOffMinute);
}

void load(DeviceSettings &settings) {
  loadDeviceSettings(settings);
  AppCommands::applySettings(settings, false);
}

void save(const DeviceSettings &settings) {
  AppCommands::saveSettings(settings);
}

void loadReminders(ReminderRecord reminders[], uint8_t count){
  for(uint8_t i=0;i<count;i++){
    char key[6];
    snprintf(key,sizeof(key),"r%dh",i);
    reminders[i].hour = prefs.getUChar(key, 8);
    snprintf(key,sizeof(key),"r%dm",i);
    reminders[i].minute = prefs.getUChar(key, 0);
    snprintf(key,sizeof(key),"r%da",i);
    reminders[i].active = prefs.getBool(key, false);
  }
}

void saveReminders(const ReminderRecord reminders[], uint8_t count){
  for(uint8_t i=0;i<count;i++){
    char key[6];
    snprintf(key,sizeof(key),"r%dh",i);
    prefs.putUChar(key, reminders[i].hour);
    snprintf(key,sizeof(key),"r%dm",i);
    prefs.putUChar(key, reminders[i].minute);
    snprintf(key,sizeof(key),"r%da",i);
    prefs.putBool(key, reminders[i].active);
  }
}

bool loadRelayStates(bool* states, uint8_t count) {
  if (!states || count == 0 || count > 8) {
    return false;
  }

  // Check if the relay key exists
  if (!prefs.isKey("relays")) {
    return false;
  }

  try {
    // Read the packed relay state (stored as a single byte)
    uint8_t packed = prefs.getUChar("relays", 0);
    
    for (uint8_t i = 0; i < count; i++) {
      states[i] = (packed >> i) & 0x01;
    }
    
    return true;
  } catch (...) {
    return false;
  }
}

bool saveRelayStates(const bool* states, uint8_t count) {
  if (!states || count == 0 || count > 8) {
    return false;
  }

  try {
    // Pack relay states into a single byte
    uint8_t packed = 0;
    for (uint8_t i = 0; i < count; i++) {
      if (states[i]) {
        packed |= (1 << i);
      }
    }

    // Write to persistent storage
    prefs.putUChar("relays", packed);

    return true;
  } catch (...) {
    return false;
  }
}

}