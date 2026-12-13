#pragma once
#include "BlocklyFunctions.h"

// All methods run on the program executor, including resets during handover.
class LocalPanelInputs {
  struct Hold { uint32_t client = 0, renewed = 0; };
  Hold held_[BlocklyFunctions::kMaxFunctions]{};
  uint16_t touched_ = 0;
public:
  uint32_t epoch = 1;

  void reset(BlocklyFunctions *fn) {
    ++epoch;
    for (unsigned i = 0; i < BlocklyFunctions::kMaxFunctions; ++i) {
      if (fn && (touched_ & (1u << i))) fn->clearInput(i);
      held_[i] = {};
    }
    touched_ = 0;
  }

  void expire(BlocklyFunctions &fn, uint32_t now) {
    for (unsigned i = 0; i < fn.count(); ++i) {
      if (held_[i].client && now - held_[i].renewed >= 900) {
        fn.setValue(i, 0);
        held_[i] = {};
      }
    }
  }

  const char *write(BlocklyFunctions &fn, unsigned i, uint32_t client, const char *op,
                    int value, uint32_t now) {
    if (!fn.declared(i) || !fn.hostWritable(i)) return "readonly";
    auto &hold = held_[i];
    if (hold.client && hold.client != client) return "busy";
    if (!strcmp(op, "slider") && fn.isAnalog(i)) {
      fn.setValue(i, value);
    } else if (fn.isAnalog(i)) return "type";
    else if (!strcmp(op, "hold")) {
      hold.client = client;
      hold.renewed = now;
      fn.setValue(i, 1);
    } else if (!strcmp(op, "renew")) {
      if (hold.client != client) return "released";
      hold.renewed = now;
    } else if (!strcmp(op, "release")) {
      if (hold.client != client) return "released";
      hold = {};
      fn.setValue(i, 0);
    } else if (!strcmp(op, "toggle") && !hold.client) {
      fn.setValue(i, !fn.valueAt(i));
    } else return "type";
    touched_ |= 1u << i;
    return nullptr;
  }
};
