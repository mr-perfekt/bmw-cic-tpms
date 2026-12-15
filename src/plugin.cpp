// Tyre pressure plugin for the BMW CIC (HmiMain B1107-501-1121A, QNX 6.3.2, SH4).
// Stage 2: listens to the pressures the tyre pressure monitor sends (0x31C,
// through the CIC's gateway into HmiMain's CRDCValues property) and shows them.
// The listener is registered when the page is first opened, never at start-up,
// so a fault there cannot keep the unit restarting.
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "framework.h"
#include "hmimain.h"

#define PLUGIN_VERSION "0.2"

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

enum Listening {
    NOT_TRIED,
    OTHER_BUILD,
    NO_SERVICE,
    OTHER_LAYOUT,
    REFUSED,
    LISTENING
};

const char LOG_DIR[] = "/mnt/hbdebug/rdc";
const char LOG_FILE[] = "/mnt/hbdebug/rdc/plugin.log";
const unsigned PRESSURE_COUNT = 5;
const unsigned char NO_PRESSURE = 0xFF;
const unsigned MBAR_PER_STEP = 25;
const unsigned LOGGED_UPDATES = 20;

bmw::PluginApp *app;
pthread_t hmi_thread;
Listening listening = NOT_TRIED;
void *rdc_values;
unsigned long delegate_target[hmimain::DELEGATE_TARGET_WORDS];
bool delegate_target_built;
unsigned updates;
unsigned updates_elsewhere;
unsigned char last_raw[2 + PRESSURE_COUNT];

typedef void *(*VehicleService)(unsigned instance);
typedef void (*DelegateTarget)(void *self);
typedef void (*PropertyCallback)(void *, void *);
typedef int (*AddPropertyListener)(void *property, void *target, PropertyCallback callback, unsigned zero);
typedef int (*PropertyValid)(void *property);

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

bool same_build()
{
    for (unsigned i = 0; i < sizeof hmimain::FINGERPRINTS / sizeof hmimain::FINGERPRINTS[0]; i++) {
        const hmimain::Fingerprint &print = hmimain::FINGERPRINTS[i];

        if (memcmp((const void *)print.address, print.bytes, sizeof print.bytes) != 0) {
            char text[80];
            snprintf(text, sizeof text, "code at %08lX differs from HmiMain %s", print.address, hmimain::BUILD);
            log_line(text);
            return false;
        }
    }

    return true;
}

// Seven bytes from the property: the 16-bit field, then the five pressures.
bool read_raw(unsigned char *raw)
{
    if (!rdc_values || !((PropertyValid)hmimain::PROPERTY_VALID)(rdc_values)) {
        return false;
    }

    memcpy(raw, (const unsigned char *)rdc_values + hmimain::RDC_FIELD, 2);
    memcpy(raw + 2, (const unsigned char *)rdc_values + hmimain::RDC_PRESSURES, PRESSURE_COUNT);
    return true;
}

void show_pressure(unsigned model, const char *wheel, unsigned char value, bool valid)
{
    char text[40];

    if (!valid || value == NO_PRESSURE) {
        snprintf(text, sizeof text, "%s: -- bar", wheel);
    } else {
        unsigned centibar = (value * MBAR_PER_STEP + 5) / 10;
        snprintf(text, sizeof text, "%s: %u.%02u bar", wheel, centibar / 100, centibar % 100);
    }

    app->updateModel(model, text);
}

const char *listening_text()
{
    switch (listening) {
    case NOT_TRIED:
        return "RDC: not listening yet";
    case OTHER_BUILD:
        return "RDC: other HmiMain build";
    case NO_SERVICE:
        return "RDC: no vehicle service";
    case OTHER_LAYOUT:
        return "RDC: unexpected layout";
    case REFUSED:
        return "RDC: listener refused";
    default:
        return "";
    }
}

void show_page()
{
    unsigned char raw[2 + PRESSURE_COUNT];
    bool valid = read_raw(raw);
    show_pressure(MODEL_FRONT_LEFT, "Front left", raw[2], valid);
    show_pressure(MODEL_FRONT_RIGHT, "Front right", raw[3], valid);
    show_pressure(MODEL_REAR_LEFT, "Rear left", raw[4], valid);
    show_pressure(MODEL_REAR_RIGHT, "Rear right", raw[5], valid);
    char status[60];

    if (listening != LISTENING) {
        snprintf(status, sizeof status, "%s", listening_text());
    } else if (!valid) {
        snprintf(status, sizeof status, "RDC %u: no value yet", updates);
    } else {
        snprintf(status, sizeof status, "RDC %u: %02X%02X %02X %02X %02X %02X %02X", updates, raw[0], raw[1],
                 raw[2], raw[3], raw[4], raw[5], raw[6]);
    }

    app->updateModel(MODEL_STATUS, status);
}

void on_rdc_values(void *first, void *second)
{
    updates++;
    unsigned char raw[2 + PRESSURE_COUNT];
    bool valid = read_raw(raw);
    bool changed = valid && memcmp(raw, last_raw, sizeof raw) != 0;

    if (updates <= LOGGED_UPDATES || changed) {
        char text[120];
        snprintf(text, sizeof text, "update %u (%p, %p) valid %d: %02X%02X %02X %02X %02X %02X %02X", updates,
                 first, second, valid, raw[0], raw[1], raw[2], raw[3], raw[4], raw[5], raw[6]);
        log_line(text);
    }

    if (changed) {
        memcpy(last_raw, raw, sizeof raw);
    }

    // updateModel belongs to HmiMain's own thread; elsewhere the next page
    // opening or Refresh shows the values.
    if (pthread_equal(pthread_self(), hmi_thread)) {
        show_page();
    } else if (updates_elsewhere++ == 0) {
        log_line("update arrived on another thread");
    }
}

void listen()
{
    if (listening != NOT_TRIED) {
        return;
    }

    hmi_thread = pthread_self();

    if (!same_build()) {
        listening = OTHER_BUILD;
        return;
    }

    // A line before each call into HmiMain shows in the log where a crash was.
    log_line("build matches, asking for the vehicle service");
    void *vehicle = ((VehicleService)hmimain::VEHICLE_SERVICE)(0);

    if (!vehicle) {
        log_line("no vehicle service");
        listening = NO_SERVICE;
        return;
    }

    void *property = (char *)vehicle + hmimain::RDC_VALUES_MEMBER;

    if (*(unsigned long *)property != hmimain::RDC_VALUES_VTABLE) {
        char text[80];
        snprintf(text, sizeof text, "member at %p has %08lX, not CRDCValues", property, *(unsigned long *)property);
        log_line(text);
        listening = OTHER_LAYOUT;
        return;
    }

    rdc_values = property;
    log_line("registering the listener");
    ((DelegateTarget)hmimain::DELEGATE_TARGET)(delegate_target);
    delegate_target_built = true;
    int added = ((AddPropertyListener)hmimain::ADD_PROPERTY_LISTENER)(property, delegate_target, &on_rdc_values, 0);
    unsigned char raw[2 + PRESSURE_COUNT];
    bool valid = read_raw(raw);
    char text[120];
    snprintf(text, sizeof text, "listener on %p: %d, value valid %d: %02X%02X %02X %02X %02X %02X %02X", property,
             added, valid, raw[0], raw[1], raw[2], raw[3], raw[4], raw[5], raw[6]);
    log_line(text);
    listening = added ? LISTENING : REFUSED;
}

bool on_focus(void *, const bmw::Parcel &)
{
    log_line("page focus");
    listen();
    show_page();
    return true;
}

bool on_refresh(void *, const bmw::Parcel &)
{
    log_line("refresh");
    show_page();
    return true;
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

    bmw::ParcelHandler refresh = {app, &on_refresh};
    app->addHandler(ACTION_REFRESH, refresh);
    bmw::ParcelHandler focus = {app, &on_focus};
    app->addHandler(PAGE_MAIN, EVENT_FOCUS, focus);
    show_page();
    log_line("ready");
    return app;
}

extern "C" void tyre_destroy(void *plugin)
{
    log_line("destroy");

    if (delegate_target_built) {
        ((DelegateTarget)hmimain::DELEGATE_TARGET_DONE)(delegate_target);
        delegate_target_built = false;
        rdc_values = 0;
    }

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
