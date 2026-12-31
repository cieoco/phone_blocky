"""Compile the production stop branch and requestProgramStop() against a mock document."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / 'src/CommandProcessor.h').read_text(encoding='utf8').replace('\r\n', '\n')
start = src.index('  void requestProgramStop(')
request = src[start:start + re.search(r'^  }$', src[start:], re.M).end()]
start = src.index('  void resetActuators(')
reset = src[start:start + re.search(r'^  }$', src[start:], re.M).end()]
start = src.index('strcmp(cmd, "stop") == 0) {', src.index('void executeDirectCommand(')) + len('strcmp(cmd, "stop") == 0) {')
branch = src[start:src.index('} else if (strcmp(cmd, "servo")', start)]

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
struct Value { int v; int operator|(int d) const { return v < 0 ? d : v; } bool operator|(bool d) const { return v < 0 ? d : v != 0; } };
struct Doc {
  std::map<std::string, int> f;
  bool containsKey(const char *k) const { return f.count(k); }
  Value operator[](const char *k) const { auto i = f.find(k); return {i == f.end() ? -1 : i->second}; }
};
struct Processor {
  bool progMutex=false, phaseCancelled=false, autoPending=false, phased=false, pendingPhased=false;
  bool pendingProgram=false, pendingKeepServos=false, pendingDeclarationsValid=false, pendingDownstreamMode=false, downstreamMode=true;
  int axes[3]{}, pendingRunId=0, allStops=0, motorStops=0;
  std::atomic<bool> phoneDriveHalt{false};
  std::vector<int> setupCommands, loopCommands, pendingSetupCommands, pendingLoopCommands, pendingProcedures, pendingDeclarations;
  void stopAllRuntime() { ++allStops; }
  void stopMotorRuntime(int) { ++motorStops; }
  void sendOk() {}
  int servoDeg[3]{0,47,138};
  struct { int writes=0; void controlServo(int, int) { ++writes; } } servoCtrl;
  std::vector<int> procedures;
  struct { void println(const char *) {} } Serial;
''' + request + '\n' + reset + '\n  void stop(const Doc &doc) {' + branch + r'''}
};
int main() {
  { Processor p; p.loopCommands={1}; p.stop({}); assert(p.allStops==1 && !p.pendingProgram); }
  { Processor p; p.loopCommands={1}; p.pendingLoopCommands={2}; p.stop({{{"program",1}}});
    assert(p.allStops==1 && p.pendingProgram && p.pendingLoopCommands.empty() && p.pendingDownstreamMode);
    assert(p.pendingKeepServos); p.resetActuators(p.pendingKeepServos);   // Emergency stop: gripper keeps its angle.
    assert(p.servoCtrl.writes==0 && p.servoDeg[1]==47 && p.servoDeg[2]==138 && p.loopCommands.empty()); }
  { Processor p; p.loopCommands={1}; p.requestProgramStop(); assert(p.pendingProgram && !p.pendingKeepServos);
    p.resetActuators(p.pendingKeepServos); assert(p.servoCtrl.writes==2 && p.servoDeg[1]==90); }   // Other stops: unchanged.
  { Processor p; p.stop({{{"program",1}}}); assert(p.allStops==1 && !p.pendingProgram); } // Idle: servos stay put.
  { Processor p; p.loopCommands={1}; p.stop({{{"motor",3},{"program",1}}}); assert(p.motorStops==1 && !p.pendingProgram); }
}
'''
with tempfile.TemporaryDirectory(prefix='stop-program-') as tmp:
    cpp, exe = Path(tmp) / 'test.cpp', Path(tmp) / 'test'
    cpp.write_text(code, encoding='utf8')
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('Direct stop ends a running program only when asked: PASS')
