// dil::work on iOS (D92 stage 4; DIL only, rdil's iOS waits for R13): BGTaskScheduler.
// iOS runs only the task identifiers the Info.plist lists, so every request of the
// app rides on two: "<bundle id>.dil.refresh" (a BGAppRefreshTask: short, any time
// the system likes) and "<bundle id>.dil.processing" (a BGProcessingTask: for one that
// needs the network or the mains, which it can ask for). The requests themselves are
// records in <files>/dil_work/<tag>.txt; when the system starts a task, everything
// due runs (on a thread of its own, the expiration handler asking it to stop), the
// one-shots' records go, and the next earliest is asked for again.
//
// When a task runs is the system's choice -- not before its time, often much later
// (the app's use, the battery): a period is a wish. Run with the app closed means the
// system launches it in the background: the host registers the handlers before the
// launch ends (register_handlers()). dil_ios.cmake lists the identifiers and the
// background modes (fetch, processing) for an app with BACKGROUND_WORK.

#include "dil/work/dil_work_backend.h"
#include "dil/work/dil_work_ios.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_log.h"

#import <BackgroundTasks/BackgroundTasks.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <cstdio>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#define LOGE(...) ::dil::log_error("dil.work", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.work", __VA_ARGS__)

namespace dil {
namespace work {
namespace {

struct Record
{
    std::string tag, task, data;
    int64_t     at_ms = 0, period_ms = 0;
    bool        net = false, ac = false;
};

std::string dir() { return dil::platform::files_dir() + "/dil_work"; }

// A file name for a tag: hex, so any tag fits.
std::string path_of(const std::string& tag)
{
    static const char* digits = "0123456789abcdef";
    std::string        n;
    for (unsigned char c : tag)
    {
        n += digits[c >> 4];
        n += digits[c & 15];
    }
    return dir() + "/" + n + ".txt";
}

int64_t now_ms() { return (int64_t)([NSDate date].timeIntervalSince1970 * 1000.0); }

std::string ident(const char* kind)
{
    NSString* b = NSBundle.mainBundle.bundleIdentifier ?: @"dil";
    return std::string(b.UTF8String) + ".dil." + kind;
}

bool write_record(const Record& r)
{
    mkdir(dir().c_str(), 0700);
    FILE* f = fopen(path_of(r.tag).c_str(), "wb");
    if (!f)
        return false;
    fprintf(f, "%s\n%s\n%s\n%lld\n%lld\n%d\n%d\n", dil::base64_encode(r.tag).c_str(), dil::base64_encode(r.task).c_str(),
            dil::base64_encode(r.data).c_str(), (long long)r.at_ms, (long long)r.period_ms, r.net ? 1 : 0, r.ac ? 1 : 0);
    return fclose(f) == 0;
}

std::vector<Record> records()
{
    std::vector<Record> out;
    DIR*                d = opendir(dir().c_str());
    if (!d)
        return out;
    while (dirent* e = readdir(d))
    {
        const std::string name = e->d_name;
        if (name.size() < 5 || name.compare(name.size() - 4, 4, ".txt") != 0)
            continue;
        FILE* f = fopen((dir() + "/" + name).c_str(), "rb");
        if (!f)
            continue;
        char      buf[16384];
        const size_t n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = 0;
        std::vector<std::string> lines;
        std::string              cur;
        for (size_t i = 0; i < n; ++i)
        {
            if (buf[i] == '\n')
            {
                lines.push_back(cur);
                cur.clear();
            }
            else
                cur += buf[i];
        }
        if (lines.size() < 7)
            continue;
        Record r;
        r.tag       = dil::base64_decode(lines[0]);
        r.task      = dil::base64_decode(lines[1]);
        r.data      = dil::base64_decode(lines[2]);
        r.at_ms     = strtoll(lines[3].c_str(), nullptr, 10);
        r.period_ms = strtoll(lines[4].c_str(), nullptr, 10);
        r.net       = lines[5] == "1";
        r.ac        = lines[6] == "1";
        out.push_back(r);
    }
    closedir(d);
    return out;
}

// Asks the system for the next earliest of each kind (replacing what was asked).
void submit()
{
    int64_t refresh = -1, processing = -1;
    bool    net = false, ac = false;
    for (const Record& r : records())
    {
        if (r.net || r.ac)
        {
            processing = processing < 0 ? r.at_ms : std::min(processing, r.at_ms);
            net        = net || r.net;
            ac         = ac || r.ac;
        }
        else
            refresh = refresh < 0 ? r.at_ms : std::min(refresh, r.at_ms);
    }
    BGTaskScheduler* s = BGTaskScheduler.sharedScheduler;
    NSString*        ri = @(ident("refresh").c_str());
    NSString*        pi = @(ident("processing").c_str());
    [s cancelTaskRequestWithIdentifier:ri];
    [s cancelTaskRequestWithIdentifier:pi];
    NSError* err = nil;
    if (refresh >= 0)
    {
        BGAppRefreshTaskRequest* q = [[BGAppRefreshTaskRequest alloc] initWithIdentifier:ri];
        q.earliestBeginDate        = [NSDate dateWithTimeIntervalSince1970:refresh / 1000.0];
        if (![s submitTaskRequest:q error:&err])
            LOGE("the refresh task was refused: %s", err.localizedDescription.UTF8String ?: "");
    }
    if (processing >= 0)
    {
        BGProcessingTaskRequest* q    = [[BGProcessingTaskRequest alloc] initWithIdentifier:pi];
        q.earliestBeginDate           = [NSDate dateWithTimeIntervalSince1970:processing / 1000.0];
        q.requiresNetworkConnectivity = net;
        q.requiresExternalPower       = ac;
        if (![s submitTaskRequest:q error:&err])
            LOGE("the processing task was refused: %s", err.localizedDescription.UTF8String ?: "");
    }
}

// Set by the expiration handler: what run() is handed to stop on.
volatile bool g_stop = false;

// The system started one of the two: what is due runs, then the next is asked for.
void handle(BGTask* t, bool processing)
{
    g_stop              = false;
    t.expirationHandler = ^{ g_stop = true; };
    std::thread([t, processing] {
        bool all_done = true;
        for (const Record& r : records())
        {
            if ((r.net || r.ac) != processing || r.at_ms > now_ms())
                continue;
            if (g_stop)
            {
                all_done = false;
                break;
            }
            const Result res = run(r.task, r.data, &g_stop);
            LOGI("task '%s' (%s): %d", r.task.c_str(), r.tag.c_str(), (int)res);
            Record next = r;
            if (res == Result::Retry)
                next.at_ms = now_ms() + 5 * 60 * 1000;
            else if (r.period_ms > 0)
                next.at_ms = now_ms() + r.period_ms;
            else
            {
                unlink(path_of(r.tag).c_str());
                continue;
            }
            write_record(next);
        }
        submit();
        [t setTaskCompletedWithSuccess:all_done];
    }).detach();
}

} // namespace

namespace ios {

void register_handlers()
{
    BGTaskScheduler* s = BGTaskScheduler.sharedScheduler;
    [s registerForTaskWithIdentifier:@(ident("refresh").c_str()) usingQueue:nil
                       launchHandler:^(__kindof BGTask* t) { handle(t, false); }];
    [s registerForTaskWithIdentifier:@(ident("processing").c_str()) usingQueue:nil
                       launchHandler:^(__kindof BGTask* t) { handle(t, true); }];
}

} // namespace ios

namespace backend {

const char* unavailable_reason() { return nullptr; }

bool schedule(const Request& r, const std::string& tag)
{
    Record rec;
    rec.tag       = tag;
    rec.task      = r.task;
    rec.data      = r.data;
    rec.at_ms     = now_ms() + (r.delay_ms > 0 ? r.delay_ms : 0);
    rec.period_ms = r.period_ms > 0 ? r.period_ms : 0;
    rec.net       = r.network || r.unmetered;
    rec.ac        = r.charging;
    if (!write_record(rec))
    {
        LOGE("schedule '%s': the record could not be written", tag.c_str());
        return false;
    }
    submit();
    return true;
}

void cancel(const std::string& tag)
{
    unlink(path_of(tag).c_str());
    submit();
}

bool scheduled(const std::string& tag)
{
    struct stat st;
    return stat(path_of(tag).c_str(), &st) == 0;
}

int64_t system_download(const SystemDownload&)
{
    LOGE("system_download: not on iOS (a background URLSession is not DIL's); download() runs one in the app");
    return 0;
}

DownloadStatus system_status(int64_t id)
{
    DownloadStatus s;
    s.id = id;
    return s;
}

void system_cancel(int64_t) {}

} // namespace backend
} // namespace work
} // namespace dil
