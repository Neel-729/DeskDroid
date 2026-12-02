#include "command_queue.h"

#include "protocol.h"
#include "packet_dispatcher.h"

#include <string.h>

CommandQueue::CommandQueue(PacketDispatcher& dispatcher) : dispatcher_(dispatcher) {}

void CommandQueue::begin() {
  clear();
}

bool CommandQueue::enqueue(const char* packetPayload) {
  if (packetPayload == nullptr || full()) {
    return false;
  }

  strncpy(queue_[tail_].payload, packetPayload, Config::MaxPacketSize);
  queue_[tail_].payload[Config::MaxPacketSize] = '\0';
  tail_ = (tail_ + 1) % Config::CommandQueueSize;
  ++size_;
  return true;
}

void CommandQueue::update() {
  uint8_t processed = 0;

  while (size_ > 0 && processed < Config::MaxCommandsPerUpdate) {
    Packet packet;
    const ParseResult result = parsePacket(queue_[head_].payload, packet);
    if (result == ParseResult::Ok) {
      dispatcher_.dispatch(packet);
    } else {
      dispatcher_.sendError(ProtocolError::InvalidPacket);
      clear();
      return;
    }

    queue_[head_].payload[0] = '\0';
    head_ = (head_ + 1) % Config::CommandQueueSize;
    --size_;
    ++processed;
  }
}

void CommandQueue::clear() {
  for (uint8_t i = 0; i < Config::CommandQueueSize; ++i) {
    queue_[i].payload[0] = '\0';
  }
  head_ = 0;
  tail_ = 0;
  size_ = 0;
}

uint8_t CommandQueue::size() const {
  return size_;
}

bool CommandQueue::full() const {
  return size_ >= Config::CommandQueueSize;
}