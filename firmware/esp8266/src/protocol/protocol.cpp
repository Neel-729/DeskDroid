#include "protocol.h"

#include "command_queue.h"

#include <string.h>

namespace {
constexpr char PacketStart = '<';
constexpr char PacketEnd = '>';
constexpr char Separator = '|';
}  // namespace

namespace ProtocolResponse {

void sendAck(Stream& stream, const char* command) {
  stream.print(F("<ACK|"));
  stream.print(command);
  stream.println(F(">"));
}

void sendError(Stream& stream, ProtocolError error) {
  stream.print(F("<ERR|"));
  stream.print(errorText(error));
  stream.println(F(">"));
}

const __FlashStringHelper* errorText(ProtocolError error) {
  switch (error) {
    case ProtocolError::InvalidPacket:
      return F("INVALID_PACKET");
    case ProtocolError::PacketTooLong:
      return F("PACKET_TOO_LONG");
    case ProtocolError::QueueFull:
      return F("QUEUE_FULL");
    case ProtocolError::UnknownCommand:
      return F("UNKNOWN_COMMAND");
    case ProtocolError::InvalidArgument:
      return F("INVALID_ARGUMENT");
    case ProtocolError::InvalidSync:
      return F("INVALID_SYNC");
    case ProtocolError::SyncTimeout:
      return F("SYNC_TIMEOUT");
    case ProtocolError::RuntimeStalled:
      return F("RUNTIME_STALLED");
  }

  return F("UNKNOWN_ERROR");
}

}  // namespace ProtocolResponse

ParseResult parsePacket(char* packetBuffer, Packet& packet) {
  packet = {};

  if (packetBuffer == nullptr || packetBuffer[0] == '\0') {
    return ParseResult::InvalidPacket;
  }

  char* cursor = packetBuffer;
  while (cursor != nullptr) {
    if (packet.tokenCount >= Packet::MaxTokens) {
      return ParseResult::InvalidPacket;
    }

    packet.tokens[packet.tokenCount++] = cursor;

    char* separator = strchr(cursor, Separator);
    if (separator == nullptr) {
      break;
    }

    *separator = '\0';
    cursor = separator + 1;
  }

  for (uint8_t i = 0; i < packet.tokenCount; ++i) {
    if (packet.tokens[i] == nullptr || packet.tokens[i][0] == '\0') {
      return ParseResult::InvalidPacket;
    }
  }

  return ParseResult::Ok;
}

Protocol::Protocol(Stream& stream, CommandQueue& commandQueue)
    : stream_(stream), commandQueue_(commandQueue) {}

void Protocol::begin() {
  resetPacket();
}

void Protocol::update() {
  uint8_t processed = 0;
  while (stream_.available() > 0 && processed < Config::MaxSerialBytesPerUpdate) {
    consume(static_cast<char>(stream_.read()));
    ++processed;
  }
}

void Protocol::reset() {
  resetPacket();
}

void Protocol::resetPacket() {
  packetLength_ = 0;
  packet_[0] = '\0';
  assembling_ = false;
}

void Protocol::consume(char c) {
  if (c == PacketStart) {
    packetLength_ = 0;
    packet_[0] = '\0';
    assembling_ = true;
    return;
  }

  if (!assembling_) {
    return;
  }

  if (c == PacketEnd) {
    packet_[packetLength_] = '\0';
    assembling_ = false;
    processPacket();
    return;
  }

  if (c == '\r' || c == '\n') {
    return;
  }

  if (packetLength_ >= Config::MaxPacketSize) {
    resetPacket();
    commandQueue_.clear();
    ProtocolResponse::sendError(stream_, ProtocolError::PacketTooLong);
    return;
  }

  if (!isAllowedPacketChar(c)) {
    resetPacket();
    commandQueue_.clear();
    ProtocolResponse::sendError(stream_, ProtocolError::InvalidPacket);
    return;
  }

  packet_[packetLength_++] = c;
  packet_[packetLength_] = '\0';
}

void Protocol::processPacket() {
  char validationBuffer[Config::MaxPacketSize + 1] = {};
  strncpy(validationBuffer, packet_, Config::MaxPacketSize);
  validationBuffer[Config::MaxPacketSize] = '\0';

  Packet packet;
  const ParseResult result = parsePacket(validationBuffer, packet);
  if (result != ParseResult::Ok) {
    resetPacket();
    commandQueue_.clear();
    ProtocolResponse::sendError(stream_, ProtocolError::InvalidPacket);
    return;
  }

  if (!commandQueue_.enqueue(packet_)) {
    ProtocolResponse::sendError(stream_, ProtocolError::QueueFull);
    return;
  }
}

bool Protocol::isAllowedPacketChar(char c) const {
  return c >= 32 && c <= 126;
}