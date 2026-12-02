#pragma once

#include <Arduino.h>

#include "../core/system_state.h"
#include "config.h"

namespace PacketCodec {

struct Packet {
  char* tokens[Config::Esp8266MaxPacketTokens] = {};
  uint8_t tokenCount = 0;

  const char* command() const;
};

enum class ParseResult : uint8_t {
  Ok,
  InvalidPacket,
};

size_t ping(char* buffer, size_t bufferSize, uint16_t sequenceId = 0);
size_t setRelay(char* buffer, size_t bufferSize, uint8_t relayNumber, bool enabled);
size_t setColor(char* buffer, size_t bufferSize, const RGBColor &color);
size_t setBrightness(char* buffer, size_t bufferSize, uint8_t brightness);
size_t setEffect(char* buffer, size_t bufferSize, EffectType effect);
size_t setLedState(char* buffer, size_t bufferSize, const LightingState &state, uint8_t speed, uint16_t sequenceId = 0);
size_t fullSync(char* buffer, size_t bufferSize, const SystemState &state, uint16_t sequenceId = 0);
const char* effectName(EffectType effect);

ParseResult parse(char* packetBuffer, Packet &packet);
bool isAckPacket(const char* packet);
bool equals(const char* lhs, const char* rhs);

}  // namespace PacketCodec