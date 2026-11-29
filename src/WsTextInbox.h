#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// AsyncTCP may deliver one frame in several callbacks. Continuation frames
// restart their byte offset at zero. Keep at most two incomplete messages.
class WsTextInbox {
public:
  enum Result { More, Complete, Invalid, TooLarge, Busy };
  static constexpr size_t Limit = 32768;

  ~WsTextInbox() { for (auto &s : slots) free(s.bytes); }
  bool active(uint32_t id) const {
    for (const auto &s : slots) if (s.used && s.id == id) return true;
    return false;
  }
  void discard(uint32_t id) {
    for (auto &s : slots) if (s.used && s.id == id) {
      free(s.bytes);
      s = Slot{};
    }
  }

  Result append(uint32_t id, unsigned opcode, uint64_t offset, uint64_t frameSize,
                bool final, const uint8_t *data, size_t len, const char *&out) {
    Slot *slot = nullptr;
    for (auto &s : slots) if (s.used && s.id == id) slot = &s;
    if (opcode > 1 || offset > frameSize || len > frameSize - offset) return Invalid;
    if (len && memchr(data, 0, len)) return Invalid;
    if (frameSize > Limit) return TooLarge;
    if (!slot) {
      if (opcode != 1 || offset != 0) return Invalid;
      for (auto &s : slots) if (!s.used) { slot = &s; break; }
      if (!slot) return Busy;
      slot->used = true;
      slot->id = id;
    } else if (slot->continuation && opcode != 0) return Invalid;

    if (offset != slot->offset) return Invalid;
    if (offset == 0) {
      if (frameSize > Limit - slot->size) return TooLarge;
      char *buffer = static_cast<char *>(realloc(slot->bytes, slot->size + frameSize + 1));
      if (!buffer) return Busy;
      slot->bytes = buffer;
      slot->frameSize = frameSize;
    } else if (slot->frameSize != frameSize) return Invalid;
    if (len) memcpy(slot->bytes + slot->size, data, len);
    slot->size += len;
    slot->offset += len;
    if (slot->offset != frameSize) return More;
    slot->offset = 0;
    slot->continuation = true;
    if (!final) return More;
    slot->bytes[slot->size] = '\0';
    out = slot->bytes;
    return Complete;
  }

private:
  struct Slot {
    bool used = false, continuation = false;
    uint32_t id = 0;
    size_t size = 0, offset = 0, frameSize = 0;
    char *bytes = nullptr;
  };
  Slot slots[2]{};
};
