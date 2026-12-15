// Tyre pressure plugin for the BMW CIC (HmiMain B1107-501-1121A, QNX 6.3.2, SH4).
// Stage 1: a page with fixed text, to see that HmiMain loads the library, shows
// the menu entry and calls the handlers. No vehicle data yet.
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "framework.h"

#define PLUGIN_VERSION "0.1"

namespace {

// Must match package/RDC/TyrePressure.xml.
enum {
    PAGE_MAIN = 10,
    EVENT_FOCUS = 1,
    ACTION_REFRESH = 30,
    MODEL_STATUS = 20,
    MODEL_FRONT_LEFT = 21,
    MODEL_FRONT_RIGHT = 22,
    MODEL_REAR_LEFT = 23,
    MODEL_REAR_RIGHT = 24
};

const char LOG_DIR[] = "/mnt/hbdebug/rdc";
const char LOG_FILE[] = "/mnt/hbdebug/rdc/plugin.log";

bmw::PluginApp *app;
unsigned focus_count;
unsigned refresh_count;

// The hard disk may not be mounted yet when HmiMain starts: then lines are lost.
void log_line(const char *text)
{
    char line[200];
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int length = snprintf(line, sizeof line, "%lu.%03lu %s\n", (unsigned long)now.tv_sec,
                          (unsigned long)(now.tv_nsec / 1000000), text);
    mkdir(LOG_DIR, 0755);
    int fd = open(LOG_FILE, O_WRONLY | O_APPEND | O_CREAT, 0644);

    if (fd >= 0) {
        write(fd, line, length);
        close(fd);
    }
}

void show_page()
{
    char status[100];
    snprintf(status, sizeof status, "Plugin %s: page shown %u times, refreshed %u", PLUGIN_VERSION,
             focus_count, refresh_count);
    app->updateModel(MODEL_STATUS, status);
    app->updateModel(MODEL_FRONT_LEFT, "Front left: -- bar");
    app->updateModel(MODEL_FRONT_RIGHT, "Front right: -- bar");
    app->updateModel(MODEL_REAR_LEFT, "Rear left: -- bar");
    app->updateModel(MODEL_REAR_RIGHT, "Rear right: -- bar");
}

bool on_focus(void *, const bmw::Parcel &)
{
    focus_count++;
    log_line("page focus");
    show_page();
    return true;
}

bool on_refresh(void *, const bmw::Parcel &)
{
    refresh_count++;
    log_line("refresh");
    show_page();
    return true;
}

void add_handler(unsigned id, bool (*function)(void *, const bmw::Parcel &))
{
    bmw::ParcelHandler handler = {app, function};
    app->addHandler(id, handler);
}

}

extern "C" void *tyre_create(bmw::IDispatcher &dispatcher, const char *name,
                             const bmw::Bundle &dependencies, const bmw::Bundle &parameters)
{
    log_line("create " PLUGIN_VERSION " built " __DATE__ " " __TIME__);
    app = new bmw::PluginApp(dispatcher, bmw::BasicString<char>(name), dependencies, parameters);

    if (!app) {
        log_line("no memory for PluginApp");
        return 0;
    }

    add_handler(ACTION_REFRESH, &on_refresh);
    bmw::ParcelHandler focus = {app, &on_focus};
    app->addHandler(PAGE_MAIN, EVENT_FOCUS, focus);
    show_page();
    log_line("ready");
    return app;
}

extern "C" void tyre_destroy(void *plugin)
{
    log_line("destroy");
    delete static_cast<bmw::PluginApp *>(plugin);
    app = 0;
}

// HmiMain looks this object up by name after loading the library. The first
// three words are left zero, as working third-party plugins leave them.
extern "C" {

struct PluginAppInfo {
    unsigned reserved[3];
    void *(*create)(bmw::IDispatcher &, const char *, const bmw::Bundle &, const bmw::Bundle &);
    void (*destroy)(void *);
};

typedef char plugin_app_info_is_20_bytes[sizeof(PluginAppInfo) == 20 ? 1 : -1];

PluginAppInfo pluginAppInfo = {{0, 0, 0}, &tyre_create, &tyre_destroy};
}
