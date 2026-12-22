// dil::push -- push messages through Firebase Cloud Messaging.
//
//     dil::push::set_token_hook([](const std::string& t) { send_to_my_server(t); });
//     dil::push::set_message_hook([](const dil::push::Message& m) { ... });
//     dil::push::subscribe("news");
//
// The app asks for it with dil_app(... PUSH PUSH_CONFIG google-services.json):
// the build fetches a pinned, Java-only Firebase Messaging, dexes it into the
// APK with DIL's service, and merges the manifest entries; the JSON becomes
// the options DIL initialises Firebase with, before any of the app's code runs.
// PUSH brings NOTIFICATIONS and BACKGROUND_WORK with it.
//
// What arrives, and where:
//   - a message with a `notification` part, while the app is not in front:
//     the system shows it itself; its tap reaches dil::notify's tap hook with
//     source "push" and the payload the message's data "dil_payload" (or, with
//     none, its data as `key=value` lines).
//   - any message while the app is in front, and a data-only message at any
//     time: the message hook, on the frame thread. With the app closed there is
//     no frame thread; DIL's service then acts on two data keys itself --
//       "dil_title" / "dil_body" [/ "dil_payload", "dil_channel"]: a local
//          notification (dil::notify), shown without starting any C++,
//       "dil_task" [/ "dil_data"]: runs that dil::work task at once, headless.
//     and the message is also kept and handed to the hook when the app next runs.
//
// Sending one is the server's business: FCM's HTTP v1 API with the token, or the
// Firebase console's test message.
//
// Windows and the preview: no transport (WNS is not in the plan); token() is
// empty and the hooks never run.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace dil {
namespace push {

struct Message
{
    std::string id;          // FCM's message id
    std::string from;        // the sender, or "/topics/<name>"
    std::string title;       // the notification part, when it had one
    std::string body;
    std::vector<std::pair<std::string, std::string>> data;

    // The value of one data key, or "".
    std::string get(const std::string& key) const;
};

// Whether this build has a transport at all.
bool available();

// The registration token, once FCM has one; empty until then (and after the
// app's data was cleared). Frame thread.
std::string token();

// Runs on the frame thread with the token when it first arrives and each time
// FCM rotates it. A token that arrived before the hook was set is handed over
// at once.
void set_token_hook(void (*hook)(const std::string& token));

// Runs on the frame thread for each message (see above), including ones kept
// while the app was closed.
void set_message_hook(void (*hook)(const Message& m));

// Topics: FCM's own fan-out. Harmless to repeat.
void subscribe(const std::string& topic);
void unsubscribe(const std::string& topic);

// Drops the token (FCM makes a new one; the hook hears it).
void delete_token();

// For backends: what arrived (any thread).
void deliver_token(const std::string& token);
void deliver_message(const Message& m);

} // namespace push
} // namespace dil
