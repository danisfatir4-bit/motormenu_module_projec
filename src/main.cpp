// Titik masuk Zygisk. Hanya proses dengan nice_name == GAME_PACKAGE yang memuat mod.
#include <jni.h>
#include <cstring>

#include "zygisk.hpp"
#include "GameConfig.h"
#include "mod.h"

class MotorModule : public zygisk::ModuleBase {
 public:
  void onLoad(zygisk::Api* api, JNIEnv* env) override {
    api_ = api;
    env_ = env;
  }

  void preAppSpecialize(zygisk::AppSpecializeArgs* args) override {
    const char* nice = args->nice_name ? env_->GetStringUTFChars(args->nice_name, nullptr) : nullptr;
    target_ = nice && std::strcmp(nice, GAME_PACKAGE) == 0;
    if (nice) env_->ReleaseStringUTFChars(args->nice_name, nice);
    if (!target_) api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);   // bukan game kita: lepas library
  }

  void postAppSpecialize(const zygisk::AppSpecializeArgs*) override {
    if (target_) mod::Start();   // library tetap termuat: hook dan thread masih hidup
  }

 private:
  zygisk::Api* api_ = nullptr;
  JNIEnv* env_ = nullptr;
  bool target_ = false;
};

REGISTER_ZYGISK_MODULE(MotorModule)
