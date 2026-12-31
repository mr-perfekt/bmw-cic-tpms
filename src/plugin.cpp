// Tyre pressure plugin for the BMW CIC (HmiMain, QNX 6.3.2, SH4).
// Shows pressures and temperatures on the stock vehicle status screen, in the
// fields it has at each wheel and leaves empty on E-series cars.
//
// At start the plugin only puts its own functions into the method table of
// that screen; it calls nothing in HmiMain. When the driver opens the tyre
// view, the screen is told not to show the values: the plugin's function gets
// that call, on HmiMain's own thread, starts listening to the pressures
// (0x31C, through the CIC's gateway into the CRDCValues property), fills the
// fields and shows them. So a fault shows when the view is opened, never at
// start-up, where it could keep the unit restarting.
//
// The temperatures are not on the bus: a thread asks the RDC unit for them by
// diagnosis, only while the tyre view is open.
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "diagnosis.h"
#include "framework.h"
#include "hmimain.h"
#include "log.h"

#define PLUGIN_VERSION "1.1"

using tyre::LOG_DIR;
using tyre::log_line;
using tyre::log_thread;
using tyre::now_ms;

namespace {

enum {
    UNIT_BAR = 1,
    UNIT_KPA = 2,
    UNIT_PSI = 3
};

enum {
    UNIT_CELSIUS = 1,
    UNIT_FAHRENHEIT = 2
};

// What a field of the stock screen belongs to.
enum {
    PRESSURE = 0,
    TEMPERATURE = 1
};

const char SCREEN_MARK[] = "/mnt/hbdebug/rdc/screen.mark";
const unsigned WHEELS = 4;
const unsigned char NO_PRESSURE = 0xFF;
// HmiMain's strings are made from Latin-1.
const char DEGREES_CELSIUS[] = "\xB0" "C";
const char DEGREES_FAHRENHEIT[] = "\xB0" "F";
const signed char NO_TEMPERATURE = 127;
const unsigned MBAR_PER_STEP = 25;
const unsigned char RDC_UNIT = 0x20;

// The RDC unit's wheel blocks, and the byte in them with the wheel's position.
struct WheelBlocks {
    unsigned char first;
    unsigned char count;
    unsigned char position;
};

const WheelBlocks GENERATION_3 = {0x30, 4, 6};
const WheelBlocks GENERATION_2 = {0x10, 5, 7};    // RDC60 and RDC72; one is the spare wheel's
const unsigned char UNKNOWN_BLOCK[] = {0x7F, 0x21, 0x12};
const long POLL_MS = 15000;
const long FIRST_DISPLAY_MS = 5000;
const unsigned THREAD_STACK = 65536;
const unsigned RUNNABLE_WORDS = 16;
const unsigned RUNNABLE_METHODS = 12;
const unsigned LOGGED_UPDATES = 20;
const unsigned LOGGED_ROUNDS = 10;
const unsigned LOGGED_VIEWS = 20;

typedef void *(*CurrentProcUnit)();
typedef void (*Job)(void *object, int, void *runnable);
typedef int (*ExecutorAdd)(void *executor, void *object, Job job, int zero, void *runnable);
typedef void (*RunnableMethod)(void *self);
typedef void *(*ServiceManager)();
typedef void *(*ServiceObject)(unsigned instance);
typedef void (*DelegateTarget)(void *self);
typedef void (*PropertyCallback)(void *, void *);
typedef int (*AddPropertyListener)(void *property, void *target, PropertyCallback callback, unsigned zero);
typedef int (*PropertyValid)(void *property);
typedef void (*StringMethod)(void *self);
typedef void (*StringFormat)(void *self, const char *format, ...);
typedef void (*SetText)(void *self, int index, const void *string);
typedef void (*SetVisible)(void *self, int on);
typedef void (*Destructor)(void *self);

bmw::PluginApp *app;
const hmimain::Build *build;
pthread_t hmi_thread;
bool hooked;

// All below on HmiMain's thread only.
void *screen;    // the stock screen while it shows our values
bool first_use_done;
bool listening;
bool listening_failed;
char *vehicle;
unsigned long rdc_target[hmimain::DELEGATE_TARGET_WORDS];
unsigned long units_target[hmimain::DELEGATE_TARGET_WORDS];
bool rdc_target_built;
bool units_target_built;
void *units_status;
unsigned updates;
bool pressures_valid;
unsigned char pressures[WHEELS];    // front left, front right, rear left, rear right
int pressure_unit = UNIT_BAR;
int temperature_unit = UNIT_CELSIUS;

// Shared with the thread that reads the temperatures.
pthread_t reader;
bool reader_started;
void *executor;
unsigned long job_runnable[RUNNABLE_WORDS];
RunnableMethod job_methods[RUNNABLE_METHODS];
volatile bool job_queued;
pthread_mutex_t view_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t view_changed = PTHREAD_COND_INITIALIZER;
volatile bool view_open;
volatile bool ending;
volatile long opened_ms;
volatile unsigned views_opened;
volatile bool temperatures_read;
volatile bool first_display_over;
const WheelBlocks *wheel_blocks = &GENERATION_3;    // reading thread only
volatile signed char temperatures[WHEELS] = {NO_TEMPERATURE, NO_TEMPERATURE, NO_TEMPERATURE, NO_TEMPERATURE};

bool matches(const hmimain::Build &candidate)
{
    for (unsigned i = 0; i < hmimain::FINGERPRINT_COUNT; i++) {
        const hmimain::Fingerprint &print = hmimain::FINGERPRINTS[i];
        unsigned long address = candidate.*print.function;

        if (memcmp((const void *)address, print.bytes, print.size) != 0) {
            char text[80];
            snprintf(text, sizeof text, "not HmiMain %s: code at %08lX differs", candidate.name, address);
            log_line(text);
            return false;
        }
    }

    return true;
}

bool find_build()
{
    for (unsigned i = 0; i < hmimain::BUILD_COUNT && !build; i++) {
        if (matches(hmimain::BUILDS[i])) {
            build = &hmimain::BUILDS[i];
            log_line(build->name);
        }
    }

    return build != 0;
}

// True when the property is the class expected at that place in its service.
bool is_property(const void *property, unsigned long vtable, const char *name)
{
    unsigned long found = *(const unsigned long *)property;

    if (found == vtable) {
        return true;
    }

    char text[80];
    snprintf(text, sizeof text, "member at %p has %08lX, not %s", property, found, name);
    log_line(text);
    return false;
}

bool has_value(void *property)
{
    return ((PropertyValid)build->property_valid)(property) != 0;
}

void pressure_text(char *text, unsigned size, unsigned char value)
{
    unsigned mbar = value * MBAR_PER_STEP;

    if (!first_display_over || !pressures_valid || value == NO_PRESSURE) {
        snprintf(text, size, "--");
    } else if (pressure_unit == UNIT_KPA) {
        snprintf(text, size, "%u", (mbar + 5) / 10);
    } else {
        // 1 mbar = 0.0145038 psi; both in tenths, as the screen shows them on other cars.
        unsigned tenths = pressure_unit == UNIT_PSI ? (mbar * 145038 + 500000) / 1000000 : (mbar + 50) / 100;
        snprintf(text, size, "%u.%u", tenths / 10, tenths % 10);
    }
}

void temperature_text(char *text, unsigned size, int value)
{
    if (!first_display_over || value == NO_TEMPERATURE) {
        snprintf(text, size, "--");
    } else if (temperature_unit == UNIT_FAHRENHEIT) {
        snprintf(text, size, "%d", (value * 18 + (value < 0 ? -5 : 5)) / 10 + 32);
    } else {
        snprintf(text, size, "%d", value);
    }
}

void set_text(unsigned long method, int index, const char *text)
{
    void *string;
    ((StringMethod)build->string_new)(&string);
    ((StringFormat)build->string_format)(&string, "%s", text);
    ((SetText)method)(screen, index, &string);
    ((StringMethod)build->string_done)(&string);
}

void refresh_screen()
{
    if (!screen) {
        return;
    }

    // The first display is of everything at once: dashes until all of it is there or the wait is over.
    if (!first_display_over) {
        first_display_over =
            (pressures_valid && temperatures_read) || now_ms() - opened_ms >= FIRST_DISPLAY_MS;
    }

    set_text(build->stock_set_unit, PRESSURE,
             pressure_unit == UNIT_KPA ? "kPa" : pressure_unit == UNIT_PSI ? "psi" : "bar");
    set_text(build->stock_set_unit, TEMPERATURE,
             temperature_unit == UNIT_FAHRENHEIT ? DEGREES_FAHRENHEIT : DEGREES_CELSIUS);

    for (unsigned wheel = 0; wheel < WHEELS; wheel++) {
        char text[16];
        pressure_text(text, sizeof text, pressures[wheel]);
        set_text(build->stock_set_value, wheel * 2 + PRESSURE, text);
        temperature_text(text, sizeof text, temperatures[wheel]);
        set_text(build->stock_set_value, wheel * 2 + TEMPERATURE, text);
    }

    ((SetVisible)build->stock_set_visible)(screen, 1);
}

// True when a pressure or their validity changed.
bool take_pressures()
{
    const char *property = vehicle + hmimain::RDC_VALUES_MEMBER;
    bool valid = has_value((void *)property);
    bool changed = valid != pressures_valid;

    if (valid) {
        const char *now = property + hmimain::RDC_PRESSURES;
        changed = changed || memcmp(pressures, now, WHEELS) != 0;
        memcpy(pressures, now, WHEELS);
    }

    pressures_valid = valid;
    return changed;
}

void log_pressures(const char *what)
{
    char text[100];
    snprintf(text, sizeof text, "%s: valid %d, %02X %02X %02X %02X, units %d %d", what, (int)pressures_valid,
             pressures[0], pressures[1], pressures[2], pressures[3], pressure_unit, temperature_unit);
    log_line(text);
}

void on_rdc_values(void *, void *)
{
    bool changed = take_pressures();

    if (++updates <= LOGGED_UPDATES) {
        log_pressures("update");
    }

    if (changed) {
        refresh_screen();
    }
}

// True when a unit changed.
bool take_units()
{
    if (!has_value(units_status)) {
        return false;
    }

    int pressure = *(int *)((char *)units_status + hmimain::UNITS_PRESSURE);
    int temperature = *(int *)((char *)units_status + hmimain::UNITS_TEMPERATURE);
    bool changed = pressure != pressure_unit || temperature != temperature_unit;
    pressure_unit = pressure;
    temperature_unit = temperature;
    return changed;
}

void on_units(void *, void *)
{
    if (take_units()) {
        log_pressures("units changed");
        refresh_screen();
    }
}

int add_listener(void *property, unsigned long *target, bool &built, PropertyCallback callback)
{
    ((DelegateTarget)build->delegate_target)(target);
    built = true;
    return ((AddPropertyListener)build->add_property_listener)(property, target, callback, 0);
}

// Without the units the values stay in bar and degrees Celsius.
void listen_units()
{
    char *mmi = (char *)((ServiceObject)build->mmi_service)(hmimain::MMI_INSTANCE);

    if (!mmi || !is_property(mmi + hmimain::UNITS_MEMBER, build->units_vtable, "CNewCurrentUnits")) {
        log_line("no units");
        return;
    }

    units_status = mmi + hmimain::UNITS_MEMBER;

    if (!add_listener(units_status, units_target, units_target_built, &on_units)) {
        log_line("units listener refused");
    }

    take_units();
}

bool listen()
{
    if (!((ServiceManager)build->service_manager)()) {
        log_line("no service manager on this thread");
        return false;
    }

    vehicle = (char *)((ServiceObject)build->vehicle_service)(0);

    if (!vehicle || !is_property(vehicle + hmimain::RDC_VALUES_MEMBER, build->rdc_values_vtable, "CRDCValues") ||
        !is_property(vehicle + hmimain::RDC_FLAT_MEMBER, build->rdc_flat_vtable, "CRDCTireFlat") ||
        !is_property(vehicle + hmimain::CLAMP_MEMBER, build->clamp_vtable, "CClampStatus")) {
        log_line("no vehicle service as expected");
        return false;
    }

    if (!add_listener(vehicle + hmimain::RDC_VALUES_MEMBER, rdc_target, rdc_target_built, &on_rdc_values)) {
        log_line("pressure listener refused");
        return false;
    }

    listen_units();
    take_pressures();
    log_pressures("listening");
    return true;
}

void runnable_method(void *)
{
}

void refresh_job(void *, int, void *)
{
    job_queued = false;
    refresh_screen();
}

// From the reading thread: the screen is only touched on HmiMain's.
void request_refresh()
{
    if (!job_queued) {
        job_queued = true;

        if (((ExecutorAdd)build->executor_add)(executor, app, &refresh_job, 0, job_runnable) == -1) {
            job_queued = false;
        }
    }
}

// Leaving the page keeps the screen object; the stock controller only takes
// its listeners off then, and no one else listens to this property. They are
// not on yet when the page is first built.
bool page_shown()
{
    return *(void *volatile *)(vehicle + hmimain::RDC_FLAT_MEMBER + hmimain::PROPERTY_LISTENERS) != 0;
}

// The reading thread asks this at least every 250 ms, so it also ends the wait for the first display.
bool reading_wanted()
{
    bool wanted = view_open && page_shown() && !ending;

    if (wanted && !first_display_over && now_ms() - opened_ms >= FIRST_DISPLAY_MS) {
        request_refresh();
    }

    return wanted;
}

// Reads the RDC unit's wheel blocks; false once the connection is lost.
bool read_wheels(tyre::Diagnosis &diagnosis, bool logged)
{
    signed char now[WHEELS] = {NO_TEMPERATURE, NO_TEMPERATURE, NO_TEMPERATURE, NO_TEMPERATURE};
    int length = 1;

    for (unsigned i = 0; i < wheel_blocks->count && length > 0; i++) {
        unsigned char request[] = {0x21, wheel_blocks->first + i};
        unsigned char answer[32];
        length = diagnosis.request(RDC_UNIT, request, sizeof request, answer, sizeof answer);

        // Answer: 61, block, four bytes of wheel electronics id, three with position and pressure, temperature.
        if (length >= 10 && answer[0] == 0x61 && answer[wheel_blocks->position] < WHEELS) {
            now[answer[wheel_blocks->position]] = answer[9];
        }

        if (logged) {
            char text[120];
            int used = snprintf(text, sizeof text, "wheel block %02X:", request[1]);

            for (int i = 0; i < length; i++) {
                used += snprintf(text + used, sizeof text - used, " %02X", answer[i]);
            }

            log_line(length > 0 ? text : "no answer from the RDC unit");
        }

        // Only the third generation knows its blocks.
        if (wheel_blocks == &GENERATION_3 && length == sizeof UNKNOWN_BLOCK &&
            memcmp(answer, UNKNOWN_BLOCK, sizeof UNKNOWN_BLOCK) == 0) {
            wheel_blocks = &GENERATION_2;
            return read_wheels(diagnosis, logged);
        }
    }

    if (reading_wanted()) {
        memcpy((void *)temperatures, now, WHEELS);
    }

    return length >= 0;
}

bool rest(long ms)
{
    long until = now_ms() + ms;

    while (reading_wanted() && now_ms() < until) {
        usleep(250000);
    }

    return reading_wanted();
}

void log_view(const char *what)
{
    if (views_opened <= LOGGED_VIEWS) {
        log_line(what);
    }
}

// On return HmiMain sets the screen's fields again, after its listeners.
bool close_view_if_left()
{
    pthread_mutex_lock(&view_lock);
    bool left = view_open && !page_shown();

    if (left) {
        view_open = false;
    }

    pthread_mutex_unlock(&view_lock);

    if (left) {
        log_view("page not shown");
    }

    return left;
}

void set_view_open(bool open)
{
    pthread_mutex_lock(&view_lock);
    bool changed = open != view_open;

    if (changed && open) {
        opened_ms = now_ms();
        views_opened++;
    }

    view_open = open;
    pthread_cond_signal(&view_changed);
    pthread_mutex_unlock(&view_lock);

    if (changed) {
        log_view(open ? "view open" : "view closed");
    }
}

void *read_temperatures(void *)
{
    tyre::Diagnosis diagnosis(&reading_wanted);
    unsigned rounds = 0;

    while (!ending) {
        pthread_mutex_lock(&view_lock);

        while (!view_open && !ending) {
            pthread_cond_wait(&view_changed, &view_lock);
        }

        pthread_mutex_unlock(&view_lock);

        if (close_view_if_left()) {
            continue;
        }

        bool connected = diagnosis.open();

        do {
            connected = connected && read_wheels(diagnosis, ++rounds <= LOGGED_ROUNDS);

            if (reading_wanted()) {
                if (!connected) {
                    memset((void *)temperatures, NO_TEMPERATURE, WHEELS);
                }

                temperatures_read = true;
                request_refresh();
            }
        } while (connected && diagnosis.idle(POLL_MS));

        diagnosis.close();
        rest(POLL_MS);
    }

    return 0;
}

// Without the thread the temperatures stay dashes.
void start_reader()
{
    char *unit = (char *)((CurrentProcUnit)build->current_proc_unit)();
    void *found = unit ? unit + hmimain::EXECUTOR_OFFSET : 0;

    if (found && *(unsigned long *)found == build->executor_vtable) {
        for (unsigned i = 0; i < RUNNABLE_METHODS; i++) {
            job_methods[i] = &runnable_method;
        }

        job_runnable[0] = (unsigned long)job_methods;
        executor = found;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, THREAD_STACK);
        reader_started = pthread_create(&reader, &attributes, &read_temperatures, 0) == 0;
        pthread_attr_destroy(&attributes);
    }

    if (!reader_started) {
        log_line("no thread for the temperatures");
        temperatures_read = true;
    }
}

void leave_screen()
{
    screen = 0;
    set_view_open(false);
}

// The screen itself shows no wheel status with the ignition off, so no pressures either.
bool ignition_on()
{
    char *clamp = vehicle + hmimain::CLAMP_MEMBER;
    return has_value(clamp) && *(int *)(clamp + hmimain::CLAMP_15) == 1;
}

// A mark on the disk brackets the first use after each start. Found at the
// next start, it means HmiMain ended in there: the screen is then left as it
// was until the stick installs another version and removes the mark.
bool mark_first_use()
{
    mkdir(LOG_DIR, 0755);
    int fd = open(SCREEN_MARK, O_WRONLY | O_CREAT, 0644);
    bool kept = fd >= 0 && fsync(fd) == 0;

    if (fd >= 0) {
        close(fd);
    }

    if (!kept) {
        unlink(SCREEN_MARK);
        log_line("no mark on the disk: the screen is left alone this time");
    }

    return kept;
}

// In place of the screen's own method. On E-series cars it is always called
// with 0; with 1 HmiMain fills the fields itself.
void on_set_visible(void *self, int on)
{
    if (on || listening_failed || !pthread_equal(pthread_self(), hmi_thread) ||
        (!first_use_done && !mark_first_use())) {
        ((SetVisible)build->stock_set_visible)(self, on);
        return;
    }

    if (!listening) {
        log_thread("tyre view");
        listening = listen();
        listening_failed = !listening;

        if (listening) {
            start_reader();
        }
    }

    if (listening && ignition_on()) {
        screen = self;
        set_view_open(true);
        refresh_screen();
    } else {
        leave_screen();
        ((SetVisible)build->stock_set_visible)(self, 0);
    }

    if (!first_use_done) {
        first_use_done = screen != 0;
        unlink(SCREEN_MARK);
    }
}

// In place of each destructor of the screen: self is one of its base classes,
// somewhere inside the object; the odd ones also free it.
//
// For a base class other than the first, HmiMain's table holds a stub that
// moves self to the start of the object and jumps on through r12, HmiMain's
// global offset table. From the plugin, with its own in r12, that jump goes
// astray, so the destructors behind the stubs are called instead.
template <unsigned N> void on_destroyed(void *self)
{
    char *object = (char *)self - hmimain::STOCK_DESTRUCTOR_BASES[N];

    if (object == screen) {
        leave_screen();
    }

    ((Destructor)build->stock_destructors[N % 2])(object);
}

const Destructor DESTROYED[] = {
    &on_destroyed<0>, &on_destroyed<1>, &on_destroyed<2>, &on_destroyed<3>, &on_destroyed<4>,
    &on_destroyed<5>, &on_destroyed<6>, &on_destroyed<7>, &on_destroyed<8>, &on_destroyed<9>,
};

typedef char every_destructor_is_hooked[sizeof DESTROYED / sizeof DESTROYED[0] == hmimain::STOCK_DESTRUCTOR_COUNT ? 1
                                                                                                                 : -1];

volatile unsigned long *stock_slot(unsigned index)
{
    return (volatile unsigned long *)build->stock_vtable + index;
}

bool stock_table_as_expected()
{
    bool same = *stock_slot(hmimain::SLOT_SET_VALUE) == build->stock_set_value &&
                *stock_slot(hmimain::SLOT_SET_UNIT) == build->stock_set_unit &&
                *stock_slot(hmimain::SLOT_SET_VISIBLE) == build->stock_set_visible;

    for (unsigned i = 0; i < hmimain::STOCK_DESTRUCTOR_COUNT; i++) {
        same = same && *stock_slot(hmimain::STOCK_DESTRUCTOR_SLOTS[i]) == build->stock_destructors[i];
    }

    return same;
}

void hook_screen()
{
    if (!find_build()) {
        return;
    }

    if (access(SCREEN_MARK, F_OK) == 0) {
        log_line("the last use of the screen did not end: not used again");
        return;
    }

    if (!stock_table_as_expected()) {
        log_line("the screen's method table is not as expected: not used");
        return;
    }

    hmi_thread = pthread_self();

    for (unsigned i = 0; i < hmimain::STOCK_DESTRUCTOR_COUNT; i++) {
        *stock_slot(hmimain::STOCK_DESTRUCTOR_SLOTS[i]) = (unsigned long)DESTROYED[i];
    }

    *stock_slot(hmimain::SLOT_SET_VISIBLE) = (unsigned long)&on_set_visible;
    hooked = true;
    log_line("waiting for the tyre view");
}

void unhook_screen()
{
    if (!hooked) {
        return;
    }

    *stock_slot(hmimain::SLOT_SET_VISIBLE) = build->stock_set_visible;

    for (unsigned i = 0; i < hmimain::STOCK_DESTRUCTOR_COUNT; i++) {
        *stock_slot(hmimain::STOCK_DESTRUCTOR_SLOTS[i]) = build->stock_destructors[i];
    }

    hooked = false;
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

    hook_screen();
    return app;
}

extern "C" void tyre_destroy(void *plugin)
{
    log_thread("destroy");
    unhook_screen();

    if (reader_started) {
        pthread_mutex_lock(&view_lock);
        ending = true;
        pthread_cond_signal(&view_changed);
        pthread_mutex_unlock(&view_lock);
        pthread_join(reader, 0);
    }

    // The targets belong to HmiMain's thread; elsewhere they are left, as HmiMain is ending.
    if (pthread_equal(pthread_self(), hmi_thread)) {
        if (rdc_target_built) {
            ((DelegateTarget)build->delegate_target_done)(rdc_target);
        }

        if (units_target_built) {
            ((DelegateTarget)build->delegate_target_done)(units_target);
        }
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
