"""Inject NVS failures into the firmware clear routine and its HTTP handler."""
import os
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
store = (src/"ProgramStore.h").read_text(encoding="utf-8")
web = (src/"WebServerHandler.cpp").read_text(encoding="utf-8")
clear = store[store.index("  static bool clear()"):].split("\n  }", 1)[0] + "\n  }"
keys = store[store.index('  static constexpr const char *NAMESPACE'):].split("\n\n", 1)[0]
handler = web[web.index("void WebServerHandler::handleProgramDelete"):].split("\n}", 1)[0] + "\n}"
fake = r'''
#include <cassert>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
using nvs_handle_t = int;
using esp_err_t = int;
enum { ESP_OK, ESP_ERR_NVS_NOT_FOUND, IO_ERROR, ESP_PARTITION_TYPE_DATA,
       ESP_PARTITION_SUBTYPE_DATA_NVS, NVS_READWRITE, NVS_READONLY };
int failAt, calls;
bool dedicated = true, ready = true, ignoreErase = false;
std::map<std::string,int> values;
bool fail() { return ++calls == failAt; }
bool esp_partition_find_first(int,int,const char*) {return dedicated;}
int nvs_open_from_partition(const char *part,const char *,int,int *handle) {
  assert(part == std::string(dedicated ? "prog" : "nvs")); *handle=1; return fail() ? IO_ERROR : ESP_OK;
}
int nvs_set_u8(int,const char *k,int v) { if(fail())return IO_ERROR; values[k]=v; return ESP_OK; }
int nvs_commit(int) { return fail() ? IO_ERROR : ESP_OK; }
void nvs_close(int) {}
int nvs_erase_key(int,const char *k) {
  if(fail()) return IO_ERROR;
  if(ignoreErase) return ESP_OK;
  return values.erase(k) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
int nvs_get_blob(int,const char *k,void*,size_t*) {
  if(fail()) return IO_ERROR;
  return values.count(k) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
int nvs_get_str(int h,const char *k,char*,size_t *len) {return nvs_get_blob(h,k,nullptr,len);}
int nvs_get_u8(int,const char *k,uint8_t *v) {
  if(fail() || !values.count(k)) return IO_ERROR;
  *v=values[k]; return ESP_OK;
}
struct ProgramStore {
  static std::recursive_mutex &storeMutex(){static std::recursive_mutex m;return m;}
  static bool partitionReady() {return dedicated && ready;}
'''
http = r'''
};
struct AsyncWebServerRequest {
  int code; std::string body;
  void send(int c,const char*,const char *b) {code=c; body=b;}
};
struct Student { struct MutationGuard { bool allowed() {return true;} }; };
struct WebServerHandler { static void handleProgramDelete(AsyncWebServerRequest *); };
struct { void println(const char *) {} } Serial;
'''
test = r'''
int main(){
  AsyncWebServerRequest req;
  for (bool hasDedicated : {true,false}) {
    dedicated = hasDedicated;
    for (int failure=1; failure<=(dedicated ? 14 : 12); ++failure) {
      values={{"json",1},{"xml",1},{"meta",1},{"func_gen",12},{"autorun",1}};
      calls=0; failAt=failure;
      WebServerHandler::handleProgramDelete(&req);
      assert(req.code==500 && req.body.find("program_clear_failed")!=std::string::npos);
      failAt=0;
      for (int retry=0; retry<2; ++retry) {
        WebServerHandler::handleProgramDelete(&req);
        assert(req.code==200 && !values.count("json") && !values.count("xml") && !values.count("meta"));
        assert(values.at("func_gen")==12 && values.at("autorun")==1 && values.at("migrated")==1);
        if (dedicated) assert(values.at("nvs_moved")==1);
      }
    }
  }
  values["json"]=1; ignoreErase=true;
  WebServerHandler::handleProgramDelete(&req);
  assert(req.code==500);
  dedicated=true; ready=false; calls=0;
  WebServerHandler::handleProgramDelete(&req);
  assert(req.code==500 && calls==0);
  puts("PASS: NVS open, migration markers, erase/commit failures, repeat deletion and HTTP responses");
}
'''
with tempfile.TemporaryDirectory() as temp:
    cpp = Path(temp)/"clear.cpp"
    cpp.write_text(fake+keys+"\n"+clear+http+handler+test, encoding="utf-8")
    exe = Path(temp)/"clear"
    subprocess.run([os.getenv("CXX","g++"),"-std=c++17",str(cpp),"-o",str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
