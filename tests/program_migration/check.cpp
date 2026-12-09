#include "ProgramMigration.h"
#include <cassert>
#include <cstdio>

using namespace fixture;
const Namespace old{{"json",{'[',']'}},{"xml",{'<',0,'>'}},{"meta",{'{','}',0}},
                    {"autorun",{0}},{"migrated",{1}},{"func_gen",{243}},{"other",{13}}};
auto &src = partitions[0];
auto &dst = partitions[1];
void reset() {
  calls = failAt = 0;
  sourcePresent = true;
  corrupt = false;
  src = old;
  dst.clear();
}
bool allVerified() {
  for (const auto &f : programMigration::fields)
    if (!dst.count(f.key) || dst.at(f.key) != old.at(f.key)) return false;
  return true;
}
void finished() {
  assert(allVerified() && src.size() == 1 && src.at("other") == old.at("other"));
  assert(dst.at("nvs_moved") == Bytes{programMigration::Complete});
}
int main() {
  reset();
  assert(programMigration::run());
  finished();
  int operations = calls;
  for (int i = 1; i <= operations; ++i) {
    reset();
    failAt = i;
    assert(!programMigration::run());
    assert(src == old || allVerified());
    failAt = 0;
    assert(programMigration::run()); // Simulated restart. Only flash state survives.
    finished();
  }
  reset();
  corrupt = true;
  assert(!programMigration::run() && src == old);
  corrupt = false;
  assert(programMigration::run());
  finished();

  reset();
  dst["json"] = {'n','e','w'}; // Already saved by older firmware in dedicated storage.
  assert(programMigration::run() && src == old && dst["json"].size() == 3);
  dst.erase("json"); // A subsequent intentional deletion must not resurrect the source.
  assert(programMigration::run() && !dst.count("json"));
  reset();
  src = {{"autorun",{1}}, {"json",{'a'}}};
  assert(programMigration::run() && dst.at("autorun") == Bytes{1} && !dst.count("xml"));
  reset();
  sourcePresent = false;
  assert(programMigration::run());
  reset();
  dst["nvs_moved"] = {programMigration::Copying};
  sourcePresent = false;
  assert(!programMigration::run());
  std::printf("PASS: migration, %d individual NVS failure/restart points, corrupt readback, legacy and empty stores\n", operations);
}
