// dil::push -- what a platform supplies. Not for apps.
//
//   Android   dil_push_android.cpp   DilFcm.java + Firebase Messaging, with PUSH
//   other     dil_push_none.cpp      nothing
#pragma once

#include "dil/push/dil_push.h"

namespace dil {
namespace push {
namespace backend {

bool available();
// The first hook set: start handing tokens and messages over (what was kept
// while the app was closed included), and ask for the token.
void start();
void subscribe(const std::string& topic);
void unsubscribe(const std::string& topic);
void delete_token();

} // namespace backend
} // namespace push
} // namespace dil
