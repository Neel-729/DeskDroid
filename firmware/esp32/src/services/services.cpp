#include "services.h"

#include "connectivity_service.h"
#include "protocol_service.h"

namespace Services {

void begin(const DeviceSettings &settings){
  ProtocolService::begin();
}

void update(uint32_t nowMs){
  (void)nowMs;
  ConnectivityService::update();
  ProtocolService::update();
}

void handleEvent(const AppEvent &event, uint32_t nowMs){
  ProtocolService::handleEvent(event);
}

}  // namespace Services