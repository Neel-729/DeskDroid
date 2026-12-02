#include "navigation_manager.h"

#include "idle_manager.h"
#include "../core/logging.h"

namespace {

constexpr uint8_t MAX_STACK_DEPTH = 8;
AppState stack[MAX_STACK_DEPTH] = {};
uint8_t currentStackDepth = 0;

AppState nextState = STATE_CLOCK;
bool transitionPending = false;
AppState reminderResumeState = STATE_CLOCK;
bool stateChanged = true;

const AppState MAIN_STATES[] = {
  STATE_CLOCK,
  STATE_TIMER_VIEW,
  STATE_STOPWATCH,
  STATE_REMINDER_HOME,
  STATE_SETTINGS_HOME
};

const uint8_t MAIN_STATE_COUNT = sizeof(MAIN_STATES) / sizeof(MAIN_STATES[0]);

int mainStateIndex(AppState state){
  for(uint8_t i=0;i<MAIN_STATE_COUNT;i++){
    if(MAIN_STATES[i] == state) return i;
  }
  return 0;
}

bool isMainState(AppState state) {
    for (uint8_t i = 0; i < MAIN_STATE_COUNT; i++) {
        if (MAIN_STATES[i] == state) return true;
    }
    return false;
}

}

namespace NavigationManager {

void begin() {
  stack[0] = STATE_CLOCK;
  currentStackDepth = 1;
  LOG_INFO(LogTag::APP, "[NAV] Stack initialized with HOME");
}

AppState current(){
  if (currentStackDepth == 0) {
    LOG_WARN(LogTag::APP, "[NAV] Stack empty!");
    return STATE_CLOCK;
  }
  return stack[currentStackDepth - 1];
}

AppState resumeAfterReminder(){
  return reminderResumeState;
}

void enter(AppState newState){
  if(current() != newState){
    nextState = newState;
    transitionPending = true;
  }
}

void setResumeAfterReminder(AppState state){
  reminderResumeState = state;
}

void rotateMainState(int step){
  int idx = mainStateIndex(current()) + step;
  if(idx < 0) idx = MAIN_STATE_COUNT - 1;
  if(idx >= MAIN_STATE_COUNT) idx = 0;
  nextState = MAIN_STATES[idx];
  transitionPending = true;
}

bool hasStateChanged(){
  return stateChanged;
}

void clearStateChanged(){
  stateChanged = false;
}

void markChanged(){
  stateChanged = true;
}

bool push(AppState state) {
  if (currentStackDepth >= MAX_STACK_DEPTH) {
    Serial.printf("[NAV ERROR] stack full depth=%d state=%d\n", currentStackDepth, (int)state);
    LOG_WARN(LogTag::APP, "[NAV] Stack full, cannot push state");
    return false;
  }
  
  Serial.printf("[NAV PUSH] state=%d depth_before=%d\n", (int)state, currentStackDepth);
  
  if (currentStackDepth > 0 && stack[currentStackDepth - 1] == state) {
    return true;
  }
  
  stack[currentStackDepth] = state;
  currentStackDepth++;
  LOG_INFO(LogTag::APP, "[NAV] Push state, depth now %d", currentStackDepth);
  return true;
}

bool pop() {
  if (currentStackDepth <= 1) {
    LOG_INFO(LogTag::APP, "[NAV] At HOME, cannot pop");
    return false;
  }
  
  Serial.printf("[NAV POP] depth_before=%d\n", currentStackDepth);
  
  currentStackDepth--;
  LOG_INFO(LogTag::APP, "[NAV] Pop state, depth now %d", currentStackDepth);
  return true;
}

AppState peek() {
  return current();
}

AppState previous() {
  if (currentStackDepth < 2) {
    return STATE_CLOCK;
  }
  return stack[currentStackDepth - 2];
}

bool isAtHome() {
  return peek() == STATE_CLOCK;
}

uint8_t stackDepth() {
  return currentStackDepth;
}

void reset() {
  stack[0] = STATE_CLOCK;
  currentStackDepth = 1;
  LOG_INFO(LogTag::APP, "[NAV] Stack reset to HOME");
}

void replace(AppState state) {
  if (currentStackDepth == 0) {
    push(state);
    return;
  }
  stack[currentStackDepth - 1] = state;
  LOG_INFO(LogTag::APP, "[NAV] Replaced top of stack, depth %d", currentStackDepth);
}

void commit(){
    if (!transitionPending) return;

    Serial.printf("[NAV COMMIT] current=%d next=%d previous=%d depth=%d\n",
        (int)current(),
        (int)nextState,
        (int)previous(),
        stackDepth());

    if (isMainState(nextState) && isMainState(current())) {
        replace(nextState);
    } else if (nextState == previous()) {
        pop();
    } else if (nextState == peek()) {
        pop();
    } else {
        push(nextState);
    }

    if (isAtHome()) {
        IdleManager::setActive(false);
    } else {
        IdleManager::setActive(true);
    }

    transitionPending = false;
    stateChanged = true;
}

void back(){
  if(!isAtHome()){
    nextState = peek(); 
    transitionPending = true;
  }
}

void goHome(){
  reset();
  IdleManager::setActive(false);
  stateChanged = true;
  LOG_INFO(LogTag::APP, "[NAV] Going home");
}

}