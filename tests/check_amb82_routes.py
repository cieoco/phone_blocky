"""Exercise the firmware's actual source selection, UART startup and mode dispatch."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / 'src/CommandProcessor.h').read_text(encoding='utf8')
routing = src[src.index('  void receiveVision('):src.index('  CommandProcessor(MotorController')]
dispatch = src.split('case CMD_AMB82_SET_MODE:', 1)[1].split('        break;', 1)[0]
switch = src[src.index('  void switchVisionMode('):src.index('  // 硬體檢測頁的「AMB82 相機」')]
code = r'''
#include <cassert>
#include <cstring>
#include <string>
#include <cstdint>
static uint32_t now = 42;
static uint32_t millis() {return now;}
static bool selected=false, taskOk=true;
static void vTaskDelay(int) {}
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define SERIAL_8N1 0
#define portENTER_CRITICAL(x)
#define portEXIT_CRITICAL(x)
using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
struct Port {
  bool driver=true;
  int buffer=512, starts=0;
  std::string sent;
  void printf(const char*,int) {}
  int available(){return 0;}
  int read(){return -1;}
  int setRxBufferSize(int){return buffer;}
  void begin(int,int,int rx,int tx){assert(rx==32 && tx==26); ++starts;}
  operator bool(){return driver;}
  void end(){driver=false;}
  void write(const uint8_t* s,size_t len){sent.append((const char*)s,len);}
} Serial2, Serial;
int xTaskCreatePinnedToCore(void(*)(void*),const char*,int,void*,int,void*,int){return taskOk;}
using esp_err_t=int; using nvs_handle_t=int;
enum {ESP_OK=0,NVS_READONLY,NVS_READWRITE,AMB82_UART_RX_PIN=32,AMB82_UART_TX_PIN=26};
int nvs_open(const char*,int,int* h){*h=1;return 0;}
int nvs_get_u8(int,const char*,uint8_t* v){*v=selected;return 0;}
int nvs_set_u8(int,const char*,uint8_t v){selected=v;return 0;}
int nvs_commit(int){return 0;}
void nvs_close(int){}
#include "Amb82Direct.h"
#include "VisionObservation.h"
struct Board {
  VisionObservation vision;
  uint8_t requestedVisionMode=0;
  uint32_t modeRequestedAt=0;
''' + routing + switch + '''
  void request(int mode) {
    struct {int value;} cmd{mode};
''' + dispatch + r'''
  }
};
int main(){
  using namespace amb82direct;
  Board boards[4];
  uint8_t host[]={0x6a,1,0,0,0,42}, camera[]={0x6a,1,0,0,0,88};
  assert(!begin(nullptr) && !enabled() && !Serial2.starts);
  for(auto &b:boards){
    b.receiveVision(host,6);
    b.receiveDirectVision(camera,6);
    assert(b.readVision(2,-1)==42);
  }
  boards[2].request(2);
  for(int i=0;i<4;i++)assert(boards[i].visionModeRequest()==(I2C_SLAVE_MODE && i==2 ? 2 : 0));
  assert(Serial2.sent.empty());
  now+=15000;
  assert(!boards[2].visionModeRequest());
  assert(save(true) && !enabled());
  Serial2.buffer=0;
  assert(!begin(nullptr) && enabled() && !ready() && !strcmp(health(0,0),"uart_error"));
  Serial2.buffer=512; Serial2.driver=false;
  assert(!begin(nullptr) && !ready() && !strcmp(health(0,0),"uart_error"));
  Serial2.driver=true; taskOk=false;
  assert(!begin(nullptr) && !ready() && !strcmp(health(0,0),"task_error"));
  boards[0].request(1);
  assert(Serial2.sent.empty() && !boards[0].visionModeRequest());
  taskOk=true; Serial2.driver=true;
  assert(begin(nullptr) && ready() && !strcmp(health(0,0),"waiting"));
  boards[0].receiveDirectVision(camera,6);
  boards[0].receiveVision(host,6);
  assert(boards[0].readVision(2,-1)==88);
  boards[0].request(2);
  assert(Serial2.sent=="@MODE:APRILTAG\n" && !boards[0].visionModeRequest());
  assert(!strcmp(health(1,349),"live"));
  now+=350;
  assert(!strcmp(health(1,350),"stale") && boards[0].readVision(2,-1)==-1);
  boards[0].receiveDirectVision(camera,6);
  assert(!strcmp(health(2,0),"live") && boards[0].readVision(2,-1)==88);
  // Drive values reach the camera unchanged and once; damaged or late ones are dropped.
  uint8_t drive[]={0x6e,7,3,40,0xfd,0x81,0};
  for(int i=1;i<6;++i){drive[6]^=drive[i];for(int b=0;b<8;++b)drive[6]=uint8_t((drive[6]<<1)^((drive[6]&0x80)?7:0));}
  Serial2.sent.clear();
  {uint8_t detail[6]; driverelay::packDetail(-3,-4,100,-5,7,detail); queueDrive(drive,7,detail);} sendDrive(); assert(Serial2.sent.size()==30 && Serial2.sent.substr(0,12)=="@WFDFC64FB07" && Serial2.sent.substr(15,2)=="@D"); Serial2.sent.clear(); stats().driveFrames=0;
  queueDrive(drive,7); sendDrive(); sendDrive();
  assert(Serial2.sent.size()==15 && !Serial2.sent.compare(0,12,"@D070328FD81") && Serial2.sent.back()=='\n');
  Serial2.sent.clear();
  drive[3]^=1; queueDrive(drive,7); drive[3]^=1; queueDrive(drive,6); sendDrive();
  queueDrive(drive,7); now+=50; sendDrive(); now-=50;
  assert(Serial2.sent.empty() && stats().driveFrames==1);
  // A camera that still reports recognition results gets no drive values.
  stats().frames=1; stats().lastFrameMs=now;
  now+=1999; queueDrive(drive,7); sendDrive(); assert(Serial2.sent.empty());
  now+=1; queueDrive(drive,7); sendDrive(); assert(Serial2.sent.size()==15);
  stats().frames=0; now-=2000;
  // AprilTag keeps its own longer limit, for the block values and the health text alike.
  uint8_t tag[16]={0x6b,1,0,7};
  boards[0].receiveDirectVision(tag,16);
  now+=699;
  assert(!strcmp(health(3,699,true),"live") && boards[0].readVision(3,-1)==1 && boards[0].readVision(6,-1)==7);
  now+=1;
  assert(!strcmp(health(3,700,true),"stale") && boards[0].readVision(3,-1)==0 && boards[0].readVision(6,-1)==-1);
}
'''
# Optional sibling checkout: exercise the host's actual reader mask and UART
# arbitration with competing requests. Standalone Blockly CI still runs both builds.
host = root.parent / 'i2cESP32'
if (host/'src/BoardNetworks.cpp').exists():
    cpp = (host/'src/BoardNetworks.cpp').read_text(encoding='utf8')
    header = (host/'include/BoardNetworks.h').read_text(encoding='utf8')
    fixture = r'''
#if I2C_SLAVE_MODE
namespace mockHost {
''' + header[header.index('constexpr unsigned chassis'):header.index('void loadVisionRoutes')] + r'''
VisionRoutes routes;
VisionRoutes visionRoutes(){return routes;}
uint8_t registryMask=0;
bool slots[count]={};
bool fresh(bool slot,uint32_t){return slot;}
constexpr int UART_NUM_1=1;
bool uart_is_driver_installed(int){return true;}
std::string uart;
int uart_tx_chars(int,const char* s,int n){uart.append(s,n); return n;}
struct Transport {
  Board *boards;
  int calls=0;
  bool request(int addr,const uint8_t *q,int n,int dest,uint8_t *s,int len,int){
    assert(n==3 && q[0]==0x69 && q[2]==0xa0 && len==6 && addr==dest);
    ++calls;
    s[0]=0x82 | (boards[addr-firstAddress].visionModeRequest()<<2);
    return true;
  }
};
''' + cpp[cpp.index('void pollCameraController'):cpp.index('void probe(')] + cpp[cpp.index('uint8_t onlineReaders'):cpp.index('View view(')] + r'''
void test(){
  Board b[4];
  Transport bus;
  bus.boards=b;
  registryMask=15;
  assert(onlineReaders(1000)==1);
  routes.readers=15; routes.controller=0x38;
  assert(onlineReaders(1000)==15);
  registryMask=11;
  assert(onlineReaders(1000)==11);
  registryMask=15; routes.readers=13;
  assert(onlineReaders(1000)==13);
  for(int i=0;i<4;++i) b[i].request(i==2 ? 3 : 1);
  for(int i=0;i<4;++i) pollCameraController(bus,0x36+i,1000);
  assert(bus.calls==1 && uart=="@MODE:OBJECTS\n");
  assert(Serial2.sent.empty());
}
}
#endif
'''
    code = code.replace('int main(){',fixture + '''
int main(){
#if I2C_SLAVE_MODE
  mockHost::test();
#endif
''')
else:
    print('SKIP optional i2cESP32 sibling test (checkout absent)')
with tempfile.TemporaryDirectory() as tmp:
    for name in ['Arduino.h','nvs.h','config.h']:
        (Path(tmp)/name).touch()
    cpp = Path(tmp)/'routing.cpp'
    cpp.write_text(code, encoding='utf8')
    for slave in [0,1]:
        exe = Path(tmp)/'routing'
        subprocess.run(['g++','-std=c++11','-Wall','-Wextra','-Werror',f'-DI2C_SLAVE_MODE={slave}',
                        '-I'+tmp,'-I'+str(root/'src'),str(cpp),'-o',str(exe)],check=True)
        subprocess.run([exe],check=True)
print('AMB82 routing, four readers, startup failures and recovery PASS')
