// Tyre pressure plugin for the BMW CIC (HmiMain B1107-501-1121A, QNX 6.3.2, SH4).
// Listens to the pressures the tyre pressure monitor sends (0x31C, through the
// CIC's gateway into HmiMain's CRDCValues property) and shows them. The
// listener is registered when the page is first opened, never at start-up, so
// a fault there cannot keep the unit restarting; the registration runs on
// HmiMain's own thread, queued there through its executor (src/hmimain.h).
// The page is written on that thread too, by a queued job, whenever the
// values change: one thread for every update, as the CarPlay plugin does.
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "framework.h"
#include "hmimain.h"

#define PLUGIN_VERSION "0.6"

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
    MODEL_REAR_RIGHT = 24,
    DATA_UNITS = 40
};

enum Listening {
    NOT_STARTED,
    OTHER_BUILD,
    MARK_PRESENT,
    NO_DISK,
    NO_EXECUTOR,
    QUEUE_REFUSED,
    QUEUED,
    WRONG_THREAD,
    NO_SERVICES,
    NO_VEHICLE,
    OTHER_LAYOUT,
    REFUSED,
    LISTENING
};

const char LOG_DIR[] = "/mnt/hbdebug/rdc";
const char LOG_FILE[] = "/mnt/hbdebug/rdc/plugin.log";
const char START_MARK[] = "/mnt/hbdebug/rdc/start.mark";
const unsigned RAW_SIZE = 7;
const unsigned char NO_PRESSURE = 0xFF;
const unsigned MBAR_PER_STEP = 25;
const unsigned LOGGED_UPDATES = 20;
const unsigned RUNNABLE_WORDS = 16;
const unsigned RUNNABLE_METHODS = 12;
const unsigned HELD_LOG_SIZE = 2048;

typedef void *(*CurrentProcUnit)();
typedef void (*Job)(void *object, int, void *runnable);
typedef int (*ExecutorAdd)(void *executor, void *object, Job job, int zero, void *runnable);
typedef void *(*ServiceManager)();
typedef void *(*ServiceObject)(unsigned instance);
typedef void (*DelegateTarget)(void *self);
typedef void (*PropertyCallback)(void *, void *);
typedef int (*AddPropertyListener)(void *property, void *target, PropertyCallback callback, unsigned zero);
typedef int (*PropertyValid)(void *property);
typedef void (*RunnableMethod)(void *self);

bmw::PluginApp *app;
pthread_t hmi_thread;
void *executor;
volatile Listening listening = NOT_STARTED;
int disk_errno;

// Written and read on HmiMain's thread only.
void *rdc_values;
unsigned long delegate_target[hmimain::DELEGATE_TARGET_WORDS];
bool delegate_target_built;
volatile unsigned updates;
unsigned char raw[RAW_SIZE];
bool raw_valid;
volatile bool job_queued;
bool queued_logged;
bool refused_logged;

// The driver's unit for tyre pressures: from the units property, or from the
// mmi.units data model, which only reports a change. Bar until one arrives.
enum {
    UNIT_BAR = 1,
    UNIT_KPA = 2,
    UNIT_PSI = 3
};

volatile int pressure_unit = UNIT_BAR;
void *units_status;
unsigned long units_target[hmimain::DELEGATE_TARGET_WORDS];
bool units_target_built;
bool units_active;
char units_seen[200];

// The executor takes a runnable object along with the job and calls methods
// on it; ours do nothing.
unsigned long job_runnable[RUNNABLE_WORDS];
RunnableMethod job_methods[RUNNABLE_METHODS];

pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
char held_log[HELD_LOG_SIZE];
unsigned held_length;

// While the hard disk cannot be written, lines are held in memory and written
// before the next line that can be; what does not fit is lost.
void log_line(const char *text)
{
    char line[200];
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int length = snprintf(line, sizeof line, "%lu.%03lu %s\n", (unsigned long)now.tv_sec,
                          (unsigned long)(now.tv_nsec / 1000000), text);

    if (length >= (int)sizeof line) {
        length = sizeof line - 1;
    }

    pthread_mutex_lock(&log_lock);
    mkdir(LOG_DIR, 0755);
    int fd = open(LOG_FILE, O_WRONLY | O_APPEND | O_CREAT, 0644);
    bool written = false;

    if (fd >= 0) {
        if (held_length && write(fd, held_log, held_length) == (int)held_length) {
            held_length = 0;
        }

        written = held_length == 0 && write(fd, line, length) == length;
        close(fd);
    }

    if (!written && held_length + length <= HELD_LOG_SIZE) {
        memcpy(held_log + held_length, line, length);
        held_length += length;
    }

    pthread_mutex_unlock(&log_lock);
}

void log_thread(const char *what)
{
    char text[80];
    snprintf(text, sizeof text, "%s, thread %d", what, (int)pthread_self());
    log_line(text);
}

void log_raw(const char *what)
{
    char text[120];
    snprintf(text, sizeof text, "%s: valid %d, %02X%02X %02X %02X %02X %02X %02X", what, (int)raw_valid, raw[0],
             raw[1], raw[2], raw[3], raw[4], raw[5], raw[6]);
    log_line(text);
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

// The one call into HmiMain while it starts. A crash there would restart the
// unit before a stick can help, so a mark on the disk brackets the call: found
// at the next start, it means the call failed, and it is not made again until
// the stick installs another version and removes the mark. Without a disk to
// write it on, the call is not made either. NOT_STARTED: the mark is on the
// disk; anything else is the state to show.
Listening mark_start()
{
    mkdir(LOG_DIR, 0755);

    if (access(START_MARK, F_OK) == 0) {
        log_line("the last start stopped at the ProcUnit: not asked again");
        return MARK_PRESENT;
    }

    int fd = open(START_MARK, O_WRONLY | O_CREAT | O_EXCL, 0644);

    if (fd < 0) {
        disk_errno = errno;
        log_line("no start mark written: ProcUnit not asked");
        return NO_DISK;
    }

    bool kept = fsync(fd) == 0;
    disk_errno = kept ? 0 : errno;
    close(fd);

    if (!kept) {
        unlink(START_MARK);
        log_line("start mark not kept on the disk: ProcUnit not asked");
        return NO_DISK;
    }

    return NOT_STARTED;
}

void runnable_method(void *)
{
}

// Runs on the thread that calls create, which is HmiMain's own.
void find_executor()
{
    if (!same_build()) {
        listening = OTHER_BUILD;
        return;
    }

    Listening mark = mark_start();

    if (mark != NOT_STARTED) {
        listening = mark;
        return;
    }

    log_line("build matches, asking for the ProcUnit");
    char *unit = (char *)((CurrentProcUnit)hmimain::CURRENT_PROC_UNIT)();
    unlink(START_MARK);
    void *candidate = unit ? unit + hmimain::EXECUTOR_OFFSET : 0;

    if (!candidate || *(unsigned long *)candidate != hmimain::EXECUTOR_VTABLE) {
        char text[80];
        snprintf(text, sizeof text, "no executor: ProcUnit %p", unit);
        log_line(text);
        listening = NO_EXECUTOR;
        return;
    }

    for (unsigned i = 0; i < RUNNABLE_METHODS; i++) {
        job_methods[i] = &runnable_method;
    }

    job_runnable[0] = (unsigned long)job_methods;
    hmi_thread = pthread_self();
    executor = candidate;
    char text[80];
    snprintf(text, sizeof text, "executor at %p", executor);
    log_line(text);
}

// HmiMain's thread only. True when the bytes or their validity changed.
bool take_values()
{
    unsigned char now[RAW_SIZE];
    bool valid = ((PropertyValid)hmimain::PROPERTY_VALID)(rdc_values) != 0;

    if (!valid) {
        bool was_valid = raw_valid;
        raw_valid = false;
        return was_valid;
    }

    memcpy(now, (const unsigned char *)rdc_values + hmimain::RDC_FIELD, 2);
    memcpy(now + 2, (const unsigned char *)rdc_values + hmimain::RDC_PRESSURES, RAW_SIZE - 2);
    bool changed = !raw_valid || memcmp(now, raw, RAW_SIZE) != 0;
    memcpy(raw, now, RAW_SIZE);
    raw_valid = true;
    return changed;
}

void show_page();
void request_page();

// Called by HmiMain when CRDCValues receives a message.
void on_rdc_values(void *, void *)
{
    updates++;

    if (updates == 1) {
        log_thread("first update");
    }

    bool changed = take_values();

    if (changed || updates <= LOGGED_UPDATES) {
        char text[40];
        snprintf(text, sizeof text, "update %u", updates);
        log_raw(text);
    }

    if (changed) {
        request_page();
    }
}

// HmiMain's thread only. True when the unit changed.
bool take_unit()
{
    if (!((PropertyValid)hmimain::PROPERTY_VALID)(units_status)) {
        return false;
    }

    int unit = *(int *)((char *)units_status + hmimain::UNITS_PRESSURE);

    if (unit == pressure_unit) {
        return false;
    }

    char text[40];
    snprintf(text, sizeof text, "pressure unit %d", unit);
    log_line(text);
    pressure_unit = unit;
    return true;
}

void on_units_status(void *, void *)
{
    if (take_unit()) {
        request_page();
    }
}

// HmiMain's thread only. Without the units property the page stays in bar
// until mmi.units reports a change.
void listen_units(char *mmi)
{
    void *property = mmi + hmimain::UNITS_MEMBER;

    if (*(unsigned long *)property != hmimain::UNITS_VTABLE) {
        char text[80];
        snprintf(text, sizeof text, "units member has %08lX, not CNewCurrentUnits", *(unsigned long *)property);
        log_line(text);
        return;
    }

    units_status = property;
    ((DelegateTarget)hmimain::DELEGATE_TARGET)(units_target);
    units_target_built = true;
    int added = ((AddPropertyListener)hmimain::ADD_PROPERTY_LISTENER)(property, units_target, &on_units_status, 0);
    take_unit();
    char text[60];
    snprintf(text, sizeof text, "units listener: %d, unit %d", added, pressure_unit);
    log_line(text);
}

void listen(void *runnable)
{
    log_thread("listener job");

    if (!pthread_equal(pthread_self(), hmi_thread) || runnable != job_runnable) {
        listening = WRONG_THREAD;
        return;
    }

    if (!((ServiceManager)hmimain::SERVICE_MANAGER)()) {
        log_line("no service manager on this thread");
        listening = NO_SERVICES;
        return;
    }

    log_line("asking for the vehicle service");
    char *vehicle = (char *)((ServiceObject)hmimain::VEHICLE_SERVICE)(0);

    if (!vehicle) {
        log_line("no vehicle service");
        listening = NO_VEHICLE;
        return;
    }

    void *property = vehicle + hmimain::RDC_VALUES_MEMBER;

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
    take_values();
    char text[60];
    snprintf(text, sizeof text, "listener on %p: %d", property, added);
    log_raw(text);
    listening = added ? LISTENING : REFUSED;
    log_line("asking for the man-machine interface service");
    char *mmi = (char *)((ServiceObject)hmimain::MMI_SERVICE)(0);

    if (mmi) {
        listen_units(mmi);
    } else {
        log_line("no man-machine interface service");
    }
}

// The executor keeps the job in the runnable it is given, so one runnable holds
// one job: 0.4 queued the page job into the runnable that still held the
// listener job, and the listener never ran. So there is one job, which
// registers the listener while it is due and then writes the page.
void hmi_job(void *, int, void *runnable)
{
    if (listening == QUEUED) {
        listen(runnable);
    }

    show_page();
    job_queued = false;
}

// From any thread: the job runs on HmiMain's thread, behind whatever runs
// there now. Without the executor, or when it refuses the job, the page is
// written here, as before 0.4.
void request_page()
{
    if (!executor) {
        show_page();
        return;
    }

    if (job_queued) {
        return;
    }

    job_queued = true;
    int id = ((ExecutorAdd)hmimain::EXECUTOR_ADD)(executor, app, &hmi_job, 0, job_runnable);

    if (listening == QUEUED && !queued_logged) {
        queued_logged = true;
        char text[40];
        snprintf(text, sizeof text, "queued: %d", id);
        log_line(text);
    }

    if (id == -1) {
        job_queued = false;

        if (listening == QUEUED) {
            listening = QUEUE_REFUSED;
        }

        if (!refused_logged) {
            refused_logged = true;
            log_line("job refused by the executor: page written directly");
        }

        show_page();
    }
}

void show_pressure(unsigned model, const char *wheel, unsigned char value, bool valid)
{
    char text[40];

    int unit = pressure_unit;
    const char *name = unit == UNIT_KPA ? "kPa" : unit == UNIT_PSI ? "psi" : "bar";
    unsigned mbar = value * MBAR_PER_STEP;

    if (!valid || value == NO_PRESSURE) {
        snprintf(text, sizeof text, "%s: -- %s", wheel, name);
    } else if (unit == UNIT_KPA) {
        snprintf(text, sizeof text, "%s: %u kPa", wheel, (mbar + 5) / 10);
    } else if (unit == UNIT_PSI) {
        // 1 mbar = 0.0145038 psi; in tenths of a psi.
        unsigned tenths = (mbar * 145038 + 500000) / 1000000;
        snprintf(text, sizeof text, "%s: %u.%u psi", wheel, tenths / 10, tenths % 10);
    } else {
        unsigned centibar = (mbar + 5) / 10;
        snprintf(text, sizeof text, "%s: %u.%02u bar", wheel, centibar / 100, centibar % 100);
    }

    app->updateModel(model, text);
}

const char *listening_text()
{
    switch (listening) {
    case NOT_STARTED:
        return "RDC: not started";
    case OTHER_BUILD:
        return "RDC: other HmiMain build";
    case MARK_PRESENT:
        return "RDC: last start failed";
    case NO_DISK: {
        static char text[40];
        snprintf(text, sizeof text, "RDC: no disk at start (%d)", disk_errno);
        return text;
    }
    case NO_EXECUTOR:
        return "RDC: no HmiMain executor";
    case QUEUE_REFUSED:
        return "RDC: queue refused";
    case QUEUED:
        return "RDC: starting";
    case WRONG_THREAD:
        return "RDC: job on another thread";
    case NO_SERVICES:
        return "RDC: no services on thread";
    case NO_VEHICLE:
        return "RDC: no vehicle service";
    case OTHER_LAYOUT:
        return "RDC: unexpected layout";
    case REFUSED:
        return "RDC: listener refused";
    default:
        return "";
    }
}

// HmiMain's thread, or any thread while there is no executor (request_page).
void show_page()
{
    bool valid = raw_valid;
    show_pressure(MODEL_FRONT_LEFT, "Front left", raw[2], valid);
    show_pressure(MODEL_FRONT_RIGHT, "Front right", raw[3], valid);
    show_pressure(MODEL_REAR_LEFT, "Rear left", raw[4], valid);
    show_pressure(MODEL_REAR_RIGHT, "Rear right", raw[5], valid);
    const char *status = "";

    if (listening != LISTENING) {
        status = listening_text();
    } else if (!valid) {
        status = "Waiting for the tyre pressure monitor";
    } else if (raw[2] == NO_PRESSURE && raw[3] == NO_PRESSURE && raw[4] == NO_PRESSURE && raw[5] == NO_PRESSURE) {
        status = "No pressures from the sensors yet";
    }

    app->updateModel(MODEL_STATUS, status);
}

// mmi.units: seven numbers, "1,2,1,3,1,1,1", the fourth the pressure unit.
// HmiMain sends them only when the driver changes a unit.
bool on_units(void *, const bmw::Parcel &parcel)
{
    bmw::BasicString<unsigned short> text;
    const unsigned short *wide = parcel.readWString(text) ? text.c_str() : 0;
    char ascii[sizeof units_seen];
    unsigned length = 0;

    for (; wide && wide[length] && length + 1 < sizeof ascii; length++) {
        ascii[length] = wide[length] < 0x80 ? (char)wide[length] : '?';
    }

    ascii[length] = 0;

    if (!wide) {
        log_line("units: not readable");
        return true;
    }

    if (strcmp(ascii, units_seen) != 0) {
        memcpy(units_seen, ascii, sizeof units_seen);
        char line[sizeof units_seen + 20];
        snprintf(line, sizeof line, "units: %s", ascii);
        log_line(line);
    }

    int code;

    if (sscanf(ascii, "%*d,%*d,%*d,%d", &code) == 1 && code != pressure_unit) {
        pressure_unit = code;
        request_page();
    }

    return true;
}

bool on_focus(void *, const bmw::Parcel &)
{
    log_thread("page focus");

    if (!units_active) {
        units_active = true;
        app->activateDataUpdate(DATA_UNITS, true);
        log_line("units requested");
    }

    if (listening == NOT_STARTED && executor) {
        listening = QUEUED;
        log_line("queueing the listener job");
    }

    request_page();
    return true;
}

bool on_refresh(void *, const bmw::Parcel &)
{
    log_line("refresh");
    request_page();
    return true;
}

}

extern "C" void *tyre_create(bmw::IDispatcher &dispatcher, const char *name,
                             const bmw::Bundle &dependencies, const bmw::Bundle &parameters)
{
    log_thread("create " PLUGIN_VERSION " built " __DATE__ " " __TIME__);
    app = new bmw::PluginApp(dispatcher, bmw::BasicString<char>(name), dependencies, parameters);

    if (!app) {
        log_line("no memory for PluginApp");
        return 0;
    }

    bmw::ParcelHandler refresh = {app, &on_refresh};
    app->addHandler(ACTION_REFRESH, refresh);
    bmw::ParcelHandler focus = {app, &on_focus};
    app->addHandler(PAGE_MAIN, EVENT_FOCUS, focus);
    bmw::ParcelHandler units = {app, &on_units};
    app->addDataUpdateHandler(DATA_UNITS, units);
    find_executor();
    show_page();
    log_line("ready");
    return app;
}

extern "C" void tyre_destroy(void *plugin)
{
    log_thread("destroy");

    // The target belongs to HmiMain's thread; elsewhere it is left, as HmiMain is ending.
    if (delegate_target_built && pthread_equal(pthread_self(), hmi_thread)) {
        ((DelegateTarget)hmimain::DELEGATE_TARGET_DONE)(delegate_target);
        delegate_target_built = false;
    }

    if (units_target_built && pthread_equal(pthread_self(), hmi_thread)) {
        ((DelegateTarget)hmimain::DELEGATE_TARGET_DONE)(units_target);
        units_target_built = false;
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
