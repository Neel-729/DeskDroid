#pragma once

#include <Arduino.h>
#include "app_state.h"

namespace NavigationManager {

void begin();
AppState current();
AppState resumeAfterReminder();
void commit();
void enter(AppState nextState);
void setResumeAfterReminder(AppState state);
void rotateMainState(int step);
bool hasStateChanged();
void clearStateChanged();
void markChanged();
void back();
void goHome();
bool isAtHome();
uint8_t stackDepth();

}  // namespace NavigationManager