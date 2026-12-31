"""Compile the production stop branch and requestProgramStop() against a mock document."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / 'src/CommandProcessor.h').read_text(encoding='utf8').replace('\r\n', '\n')
start = src.index('  bool requestProgramStop(')
request = src[start:start + re.search(r'^  }$', src[start:], re.M).end()]
start = src.index('  void resetActuators(')
reset = src[start:start + re.search(r'^  }$', src[start:], re.M).end()]
start = src.index('strcmp(cmd, "stop") == 0) {', src.index('void executeDirectCommand(')) + len('strcmp(cmd, "stop") == 0) {')
stage = src[src.index('    const bool stopOnly = !doc.containsKey("functions")'):]
stage = stage[:stage.index('    pendingDownstreamMode')]
branch = src[start:src.index('} else if (strcmp(cmd, "servo")', start)]

controller = re.sub(r'^#include.*$', '', (root / 'src/ServoController.h').read_text(encoding='utf8').replace('\r\n', '\n'), flags=re.M)

code = r'''
#include <atomic>
#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#define portMAX_DELAY 0
#define xSemaphoreTake(a, b) (void)0
#define xSemaphoreGive(a) (void)0
#define NUM_MOTORS 4
struct { void println(const char *) {} } Serial;
struct ESP32PWM { static void allocateTimer(int) {} };
namespace CompetitionGate { bool allowed() { return true; } bool managed() { return false; } }
struct Servo {
  static inline std::string log;   // Order of attach (a), write (degrees) and detach (d).
  bool on=false;
  void setPeriodHertz(int) {}
  bool attached() { return on; }
  void attach(int, int, int) { on=true; log+="a "; }
  void detach() { on=false; log+="d "; }
  void write(int v) { log+=std::to_string(v)+" "; }
};
''' + controller + r'''
struct Value { int v; int operator|(int d) const { return v < 0 ? d : v; } bool operator|(bool d) const { return v < 0 ? d : v != 0; } };
struct Doc {
  std::map<std::string, int> f;
  bool containsKey(const char *k) const { return f.count(k); }
  Value operator[](const char *k) const { auto i = f.find(k); return {i == f.end() ? -1 : i->second}; }
};
struct Program {   // Array sizes only; -1 means the key is absent.
  int setup, loop, functions;
  struct Array { int n; size_t size() const { return n; } };
  bool containsKey(const char *) const { return functions >= 0; }
  Array operator[](const char *k) const { return {!strcmp(k, "setup") ? setup : !strcmp(k, "loop") ? loop : 0}; }
};
struct Processor {
  bool progMutex=false, phaseCancelled=false, autoPending=false, phased=false, pendingPhased=false;
  bool pendingProgram=false, pendingReleaseServos=false, pendingDeclarationsValid=false, pendingDownstreamMode=false, downstreamMode=true;
  int axes[3]{}, pendingRunId=0, allStops=0, motorStops=0;
  std::atomic<bool> phoneDriveHalt{false};
  std::vector<int> setupCommands, loopCommands, pendingSetupCommands, pendingLoopCommands, pendingProcedures, pendingDeclarations;
  void stopAllRuntime() { ++allStops; }
  void stopMotorRuntime(int) { ++motorStops; }
  void sendOk() {}
  int servoDeg[3]{0,47,138};
  struct { int writes=0, releases=0; void disableOutputs() { ++releases; } void controlServo(int, int) { ++writes; } } servoCtrl;
  std::vector<int> procedures;
''' + request + '\n' + reset + '\n  void stop(const Doc &doc) {' + branch + '}\n  void stage(const Program &doc) {\n' + stage + r'''}
};
int main() {
  { ServoController s(1,2); s.initServo(); Servo::log.clear();
    s.controlServo(1,47); s.disableOutputs(); s.disableOutputs(); s.controlServo(1,60); s.controlServo(3,10);
    assert(Servo::log=="47 d d a 60 "); }   // Released once per servo; the next angle re-enables only that servo.
  { Processor p; p.loopCommands={1}; p.stop({}); assert(p.servoCtrl.releases==0 && p.allStops==1 && !p.pendingProgram); }
  { Processor p; p.loopCommands={1}; p.pendingLoopCommands={2}; p.stop({{{"program",1}}});
    assert(p.allStops==1 && p.pendingProgram && p.pendingLoopCommands.empty() && p.pendingDownstreamMode);
    assert(p.pendingReleaseServos); p.resetActuators(p.pendingReleaseServos);   // Emergency stop: servos go limp, never to 90.
    assert(p.servoCtrl.writes==0 && p.servoCtrl.releases==1 && p.servoDeg[1]==47 && p.servoDeg[2]==138 && p.loopCommands.empty()); }
  { Processor p; p.loopCommands={1}; p.requestProgramStop(); assert(p.pendingProgram && !p.pendingReleaseServos);
    p.resetActuators(p.pendingReleaseServos); assert(p.servoCtrl.writes==2 && p.servoDeg[1]==90); }   // Other stops: unchanged.
  { Processor p; p.stage({0,0,-1}); assert(p.pendingReleaseServos);     // Blockly STOP button.
    p.stage({0,0,0}); assert(!p.pendingReleaseServos);                   // Empty workspace run on purpose.
    p.pendingReleaseServos=true; p.stage({1,0,-1}); assert(!p.pendingReleaseServos); }
  { Processor p; p.stop({{{"program",1}}}); assert(p.allStops==1 && !p.pendingProgram && p.servoCtrl.releases==1 && p.servoCtrl.writes==0); } // Idle: released at once.
  { Processor p; p.loopCommands={1}; p.stop({{{"motor",3},{"program",1}}}); assert(p.motorStops==1 && !p.pendingProgram); }
}
'''
with tempfile.TemporaryDirectory(prefix='stop-program-') as tmp:
    cpp, exe = Path(tmp) / 'test.cpp', Path(tmp) / 'test'
    cpp.write_text(code, encoding='utf8')
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('Direct stop ends a running program only when asked: PASS')
