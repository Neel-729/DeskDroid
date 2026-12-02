#pragma once

#include <Arduino.h>

#include "config.h"

class Stream;
class CommandQueue;

enum class ProtocolError : uint8_t {
  InvalidPacket,
  PacketTooLong,
  QueueFull,
  UnknownCommand,
  InvalidArgument,
  InvalidSync,
  SyncTimeout,
  RuntimeStalled,
};

struct Packet {
  static constexpr uint8_t MaxTokens = Config::MaxPacketTokens;

  char* tokens[MaxTokens] = {};
  uint8_t tokenCount = 0;

  const char* command() const {
    return tokenCount > 0 ? tokens[0] : "";
  }
};

enum class ParseResult : uint8_t {
  Ok,
  InvalidPacket,
};

ParseResult parsePacket(char* packetBuffer, Packet& packet);

namespace ProtocolResponse {

void sendAck(Stream& stream, const char* command);
void sendError(Stream& stream, ProtocolError error);
const __FlashStringHelper* errorText(ProtocolError error);

}  // namespace ProtocolResponse

class Protocol {
 public:
  Protocol(Stream& stream, CommandQueue& commandQueue);

  void begin();
  void update();
  void reset();

 private:
  void resetPacket();
  void consume(char c);
  void processPacket();
  bool isAllowedPacketChar(char c) const;

  Stream& stream_;
  CommandQueue& commandQueue_;

  char packet_[Config::MaxPacketSize + 1] = {};
  size_t packetLength_ = 0;
  bool assembling_ = false;
};