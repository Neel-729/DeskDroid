#include "buzzer_driver.h"

#include "../core/system_state.h"
#include "../app/hardware_requests.h"

namespace {
constexpr uint8_t BUZZER_PIN = 23;
unsigned long beepUntil = 0;
}

namespace BuzzerDriver {

void begin(){
  pinMode(BUZZER_PIN,OUTPUT);
}

void trigger(int duration){
  digitalWrite(BUZZER_PIN,HIGH);
  beepUntil=millis()+duration;
}

void beep(uint16_t durationMs){
  const AudioState &audio = SystemStateStore::current().audio;
  if(audio.muted || !audio.buzzerEnabled || audio.volume == 0) return;
  HardwareRequests::requestBeep(durationMs, CommandSource::APP);
}

void update(){
  if(digitalRead(BUZZER_PIN)==HIGH && millis()>beepUntil){
    digitalWrite(BUZZER_PIN,LOW);
  }
}

}