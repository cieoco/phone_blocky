"""Run the firmware's accessory handoff and SysId dispatch with mock motor outputs."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
processor = (root / "src/CommandProcessor.h").read_text(encoding="utf8")
bridge = (root / "src/I2CSlaveBridge.h").read_text(encoding="utf8")


def method(source, signature):
    start = source.index("  " + signature)
    end = re.search(r"^  }$", source[start:], re.M)
    return source[start:start + end.end()]


service = processor[processor.index("    const auto request = pendingSysId.exchange"):processor.index("#endif", processor.index("    const auto request = pendingSysId.exchange"))]
code = r'''
#include "AccessoryOwner.h"
#include "LocalPanelInputs.h"
#include <algorithm>
#include <cassert>
#define I2C_SLAVE_MODE 1
#define constrain std::clamp
unsigned clockMs = 100;
unsigned millis() { return clockMs; }
struct { void printf(const char*,const char*) {} } Serial;
struct Processor {
  LocalPanelInputs panelInputs;
  BlocklyFunctions *externalFunctions_ = nullptr;
  int x1Value,y1Value,x2Value,y2Value,Button1_value,Button2_value,Action3_value,Action4_value,M3_value,M4_value,M3A_value,M4A_value;
  int encoder=1,motor=0,servo=90,stops=0;
  unsigned program=1;
  unsigned accessoryProgramState() const {return program;}
  bool phase=false,sysIdActive=false;
  struct SysIdRequest { int16_t duty; uint8_t motor; bool stop; };
  std::atomic<SysIdRequest> pendingSysId{SysIdRequest{}};
  void stopAllRuntime(){ ++stops; motor=0; }
  void startSysId(int,int duty){ sysIdActive=true; motor=duty; }
  void stopSysId(){ sysIdActive=false; motor=0; }
  bool hostPhaseOwnsOutputs(){return phase;}
  bool acceptPhaseValue(int idx,int value,unsigned){if(idx!=15)return false; phase=value!=0;return true;}
  void i2cSetPwm(int,int v){motor=v;} void i2cSetServo(int,int v){servo=v;}
  void i2cSetMode(int,int){} void i2cSetSpeed(int,float){} void i2cMoveToDeg(int,float){}
  void i2cStopAll(){} void i2cZero(int){} void i2cStopMotor(int){}
  void tick(){
''' + service + '  }\n' + method(processor, "bool requestSysId(") + '\n' + method(processor, "void accessoryOwnerChanged(") + r'''
};
enum {CMD_FUNC_SET,CMD_BENCH_PWM,CMD_BENCH_SERVO,CMD_SET_MODE,CMD_SET_SPEED,
 CMD_SET_POSITION,CMD_MOTOR_HOME,CMD_STOP_ALL,CMD_MOTOR_STOP};
struct Bridge {
  struct PendingCmd {uint8_t cmd,motor,mode;float value;unsigned received=100;uint16_t sequence=0;uint8_t functionId=0,functionType=BlocklyFunctions::kTypeAnalog;};
  Processor proc_;
  BlocklyFunctions funcs_;
  int ignoredWhileLocal_=0;
  std::atomic<uint32_t> lastReceipt_{0};
''' + '\n'.join(method(bridge, d) for d in ("void receipt(", "void serviceAccessoryOwner()", "static bool accessoryCommand(", "void apply(")) + r'''
};
int main(){
  Bridge b; auto &p=b.proc_; auto &owner=accessoryOwner();
  for (unsigned i=0; i<BlocklyFunctions::kMaxFunctions; ++i)
    assert(b.funcs_.declare(i, BlocklyFunctions::kTypeAnalog));
  p.externalFunctions_ = &b.funcs_;
  assert(!p.panelInputs.write(b.funcs_, 4, 1, "slider", 64, 100));
  const auto localEpoch = p.panelInputs.epoch;
  assert(p.requestSysId(3,60,true)); p.tick(); assert(p.sysIdActive && p.motor==60);
  owner.noteHostTraffic(100); owner.hostRequest(true); b.serviceAccessoryOwner();
  assert(p.panelInputs.epoch != localEpoch && !b.funcs_.hasValue(4));
  assert(owner.hostOwns() && !p.sysIdActive && p.motor==0 && !p.requestSysId(3,90,true));
  b.apply({CMD_FUNC_SET,0,1,55}); b.apply({CMD_FUNC_SET,4,0,89});
  b.apply({CMD_FUNC_SET,1,0,31,100,12});
  assert(b.funcs_.valueAt(1)==31 && b.lastReceipt_==((12u<<16)|1));
  b.apply({CMD_FUNC_SET,1,0,60,100,17,9,BlocklyFunctions::kTypeAnalog});
  assert(b.funcs_.valueAt(1)==31 && b.lastReceipt_==((17u<<16)|3));
  b.apply({CMD_FUNC_SET,1,0,60,100,18,0,0});
  assert(b.funcs_.valueAt(1)==31 && b.lastReceipt_==((18u<<16)|3));
  p.program=0;
  b.apply({CMD_FUNC_SET,1,0,60,100,13});
  assert(b.funcs_.valueAt(1)==31 && b.lastReceipt_==((13u<<16)|3));
  p.program=1;
  owner.hostRequest(false); b.serviceAccessoryOwner();
  b.apply({CMD_FUNC_SET,1,0,60,100,14});
  assert(b.funcs_.valueAt(1)==31 && b.lastReceipt_==((14u<<16)|2));
  assert(!owner.hostOwns() && b.funcs_.valueAt(0)==0 && b.funcs_.valueAt(4)==89);
  b.funcs_.setValue(0,43); b.apply({CMD_FUNC_SET,0,1,0}); assert(!b.funcs_.valueAt(0));
  b.apply({CMD_FUNC_SET,4,0,0}); assert(b.funcs_.valueAt(4)==89);
  p.motor=70; b.apply({CMD_BENCH_PWM,2,0,0}); assert(!p.motor);
  assert(p.requestSysId(4,100,true)); b.apply({CMD_FUNC_SET,15,0,1});
  assert(owner.hostOwns()); p.tick(); assert(!p.sysIdActive);
  p.motor=37; b.serviceAccessoryOwner(); assert(p.motor==37);
  b.apply({CMD_FUNC_SET,15,0,0}); assert(!owner.hostOwns() && p.motor==0);
  // Example 59 loses its enable on host silence, including when holding at 0 degrees.
  owner.hostRequest(true); b.serviceAccessoryOwner();
  b.apply({CMD_FUNC_SET,2,0,0}); b.apply({CMD_FUNC_SET,3,0,-90});
  b.apply({CMD_FUNC_SET,6,1,5900});
  assert(b.funcs_.valueAt(6)==5900);
  p.motor=25; clockMs=6000; b.serviceAccessoryOwner();
  assert(!owner.hostOwns() && p.motor==0 && b.funcs_.valueAt(6)==0);
  assert(b.funcs_.valueAt(2)==0 && b.funcs_.valueAt(3)==-90);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    (Path(tmp) / "Arduino.h").write_text("#pragma once\n#include <cstdint>\n")
    src = Path(tmp) / "handoff.cpp"
    exe = Path(tmp) / "handoff"
    src.write_text(code, encoding="utf8")
    subprocess.run(["g++", "-std=c++17", "-fsanitize=undefined", "-I"+tmp, "-I"+str(root/"src"), str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("PASS: real accessory dispatch, active and queued SysId, servo hold and first autonomous output")
