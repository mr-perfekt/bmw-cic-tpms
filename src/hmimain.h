// What the plugin calls inside HmiMain, which exports none of it: addresses in
// each HmiMain build the plugin knows. It first compares the code at each
// address with the bytes at the end and calls nothing unless one build matches
// in all of them, so another build only loses the pressures.
//
// HmiMain keeps its services per thread: a call for one from a thread that has
// none dereferences 0. So everything here is called on HmiMain's own thread,
// the one that runs create and calls the stock screen's methods.
#ifndef TYRE_HMIMAIN_H
#define TYRE_HMIMAIN_H

namespace hmimain {

const unsigned STOCK_DESTRUCTOR_COUNT = 10;

struct Build {
    const char *name;

    // void *(): the ProcUnit of the calling thread, 0 if it has none.
    unsigned long current_proc_unit;
    unsigned long executor_vtable;

    // int (void *executor, void *object, void (*job)(void *object, int, void *runnable),
    // 0, void *runnable): queues job to run on the ProcUnit's thread. Object, job
    // and runnable must not be 0 ("pObject && pMethod && pRunnable"), else -1.
    unsigned long executor_add;

    // void *(): the calling thread's service manager, 0 if it has none.
    unsigned long service_manager;

    // CPxyVehicle *(unsigned instance): HmiMain's vehicle service object. Crashes
    // on a thread without a service manager.
    unsigned long vehicle_service;

    // CPxyManMachineInterface *(unsigned instance): its man-machine interface
    // service object, got the same way (service 0x10 in place of 5).
    unsigned long mmi_service;

    // CDelegateTarget(void *self), ~CDelegateTarget(void *self): the object a
    // listener is registered with; destroying it drops its registrations.
    unsigned long delegate_target;
    unsigned long delegate_target_done;

    // int (void *property, void *target, void (*callback)(void *, void *), 0):
    // non-zero when the listener is registered.
    unsigned long add_property_listener;

    // int (void *property): non-zero while the property holds a received value.
    unsigned long property_valid;

    unsigned long rdc_values_vtable;
    unsigned long units_vtable;
    unsigned long rdc_flat_vtable;
    unsigned long clamp_vtable;
    unsigned long stock_vtable;
    unsigned long stock_set_value;
    unsigned long stock_set_unit;
    unsigned long stock_set_visible;

    // HmiMain's string, one pointer: constructor (self), printf into it
    // (self, format, ...), destructor (self).
    unsigned long string_new;
    unsigned long string_format;
    unsigned long string_done;

    // The stock screen's, one pair per base class, each called with a pointer
    // to that base inside the object; their slots are STOCK_DESTRUCTOR_SLOTS.
    // All but the first pair are stubs that jump to it (src/plugin.cpp, on_destroyed).
    unsigned long stock_destructors[STOCK_DESTRUCTOR_COUNT];
};

// 1121A: CIC_L6_1107 Build 11, the E60 LCI build. 1123L: Build 32, from an E84.
const Build BUILDS[] = {
    {
        "B1107-501-1121A",
        0x08D5B544, // current_proc_unit
        0x0922C14C, // executor_vtable
        0x08D5E9C0, // executor_add
        0x08D2AB44, // service_manager
        0x08CC643C, // vehicle_service
        0x08BE9120, // mmi_service
        0x08201B38, // delegate_target
        0x08D6DD88, // delegate_target_done
        0x082C2130, // add_property_listener
        0x08D19E80, // property_valid
        0x09225B40, // rdc_values_vtable
        0x09212704, // units_vtable
        0x09225AB8, // rdc_flat_vtable
        0x092259A8, // clamp_vtable
        0x091F3304, // stock_vtable
        0x08A7E7C0, // stock_set_value
        0x08A7E94C, // stock_set_unit
        0x08A7EABC, // stock_set_visible
        0x081F9738, // string_new
        0x08D6A300, // string_format
        0x081F9270, // string_done
        {0x08A7CA74, 0x08A7CCE4, 0x08A7CA64, 0x08A7CCD4, 0x08A7CA54,
         0x08A7CCC4, 0x08A7CA44, 0x08A7CCB4, 0x08A7CA30, 0x08A7CCA0},
    },
    {
        "B1107-501-1123L",
        0x08D5C528, // current_proc_unit
        0x0922D2B8, // executor_vtable
        0x08D5F9A4, // executor_add
        0x08D2BB28, // service_manager
        0x08CC72E8, // vehicle_service
        0x08BE9FB0, // mmi_service
        0x08201C58, // delegate_target
        0x08D6ED6C, // delegate_target_done
        0x082C2268, // add_property_listener
        0x08D1AE64, // property_valid
        0x09226CAC, // rdc_values_vtable
        0x09213870, // units_vtable
        0x09226C24, // rdc_flat_vtable
        0x09226B14, // clamp_vtable
        0x091F4470, // stock_vtable
        0x08A7F5E4, // stock_set_value
        0x08A7F770, // stock_set_unit
        0x08A7F8E0, // stock_set_visible
        0x081F9858, // string_new
        0x08D6B2E4, // string_format
        0x081F9390, // string_done
        {0x08A7D898, 0x08A7DB08, 0x08A7D888, 0x08A7DAF8, 0x08A7D878,
         0x08A7DAE8, 0x08A7D868, 0x08A7DAD8, 0x08A7D854, 0x08A7DAC4},
    },
};
const unsigned BUILD_COUNT = sizeof BUILDS / sizeof BUILDS[0];

// The rest is the same in all of them.

// The ProcUnit's executor, a CHmiExecutorTask embedded at this offset.
const unsigned EXECUTOR_OFFSET = 0x3C8;

// As all of HmiMain's own calls: for 0 it makes another object that never gets a value.
const unsigned MMI_INSTANCE = 1;

const unsigned DELEGATE_TARGET_WORDS = 5;

// CPxyVehicle::CRDCValues, gateway function 0x207, fed from 0x31C bytes 2 to 6:
// five pressure bytes (front left, front right,
// rear left, rear right, spare) at +126, each 25 mbar gauge, 0xFF for none.
const unsigned RDC_VALUES_MEMBER = 0x838;
const unsigned RDC_PRESSURES = 126;

// CPxyManMachineInterface::CNewCurrentUnits: the units the driver set. The
// stock tyre screen and the mmi.units data model both read the pressure unit
// at +0x94: 1 bar, 2 kPa, 3 psi; the temperature unit at +0x84: 1 C, 2 F. (CPxyVehicle has a CCurrentUnitsStatus too,
// which nothing fills.)
const unsigned UNITS_MEMBER = 0x970;
const unsigned UNITS_PRESSURE = 0x94;
const unsigned UNITS_TEMPERATURE = 0x84;

// CPxyVehicle::CRDCTireFlat, function 0x20B: only the stock tyre screen listens
// to it, and only while its page is shown.
const unsigned RDC_FLAT_MEMBER = 0x93C;

// The first of a property's listeners, 0 when it has none.
const unsigned PROPERTY_LISTENERS = 0x50;

// CPxyVehicle::CClampStatus, function 0x220: terminal 15 (ignition) at +0x84, 1 when on.
const unsigned CLAMP_MEMBER = 0xB44;
const unsigned CLAMP_15 = 0x84;

// The stock vehicle status screen's drawing object, CPeerL6VehicleCheckRDC: the
// car with, at each wheel, a pressure and a temperature that E-series cars
// never fill. Its method table is exported and lies in writable memory.
// Slots, in words: set value (self, 0 2 4 6 = pressure front left, front
// right, rear left, rear right, 1 3 5 7 = the temperatures; string), set unit
// (self, 0 = pressure, 1 = temperature; string),
// set visible (self, on).
const unsigned SLOT_SET_VALUE = 39;
const unsigned SLOT_SET_UNIT = 40;
const unsigned SLOT_SET_VISIBLE = 41;
const unsigned STOCK_DESTRUCTOR_SLOTS[STOCK_DESTRUCTOR_COUNT] = {0, 1, 44, 45, 107, 108, 113, 114, 118, 119};

// Where in the object self points, for each of them.
const unsigned STOCK_DESTRUCTOR_BASES[STOCK_DESTRUCTOR_COUNT] = {0, 0, 4, 4, 8, 8, 12, 12, 0x15C, 0x15C};

struct Fingerprint {
    unsigned long Build::*function;
    unsigned size;
    unsigned char bytes[32];
};

const Fingerprint FINGERPRINTS[] = {
    {&Build::current_proc_unit,
     32,
     {0x86, 0x2F, 0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x12, 0xC7, 0x12, 0xDC, 0x0C, 0x3C, 0x12, 0xD1,
      0x03, 0x01, 0xF3, 0x6E, 0x08, 0x20, 0x09, 0x8D, 0x00, 0xE8, 0x03, 0x64, 0x0F, 0xD0, 0xCE, 0x05}},
    {&Build::executor_add,
     32,
     {0x86, 0x2F, 0x96, 0x2F, 0xA6, 0x2F, 0xB6, 0x2F, 0xC6, 0x2F, 0xD6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F,
      0x5D, 0xC7, 0x5D, 0xDC, 0x0C, 0x3C, 0xF4, 0x7F, 0xF3, 0x6E, 0x43, 0x6A, 0x53, 0x6B, 0x63, 0x68}},
    {&Build::service_manager,
     32,
     {0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x07, 0xC7, 0x06, 0xDC, 0x0C, 0x3C, 0x06, 0xD1, 0xC3, 0x64,
      0x1C, 0x34, 0x06, 0xD1, 0x03, 0x01, 0xF3, 0x6E, 0xE3, 0x6F, 0x26, 0x4F, 0xF6, 0x6E, 0x0B, 0x00}},
    {&Build::vehicle_service,
     32,
     {0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x0D, 0xC7, 0x0C, 0xDC, 0x0C, 0x3C, 0xF3, 0x6E, 0x43, 0x65,
      0x0B, 0xD1, 0x03, 0x01, 0x05, 0xE4, 0x08, 0x20, 0x09, 0x8D, 0x00, 0xE1, 0x03, 0x64, 0x09, 0xD0}},
    {&Build::mmi_service,
     32,
     {0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x0D, 0xC7, 0x0C, 0xDC, 0x0C, 0x3C, 0xF3, 0x6E, 0x43, 0x65,
      0x0B, 0xD1, 0x03, 0x01, 0x10, 0xE4, 0x08, 0x20, 0x09, 0x8D, 0x00, 0xE1, 0x03, 0x64, 0x09, 0xD0}},
    {&Build::delegate_target,
     24,
     {0xE6, 0x2F, 0x22, 0x4F, 0xF3, 0x6E, 0x04, 0xD1, 0x12, 0x24, 0x04, 0xD1, 0x0B, 0x41, 0x04, 0x74,
      0xE3, 0x6F, 0x26, 0x4F, 0x0B, 0x00, 0xF6, 0x6E}},
    {&Build::delegate_target_done,
     32,
     {0x86, 0x2F, 0x96, 0x2F, 0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x17, 0xC7, 0x16, 0xDC, 0x0C, 0x3C,
      0xF4, 0x7F, 0xF3, 0x6E, 0x43, 0x68, 0x15, 0xD0, 0xCE, 0x01, 0x08, 0x71, 0x12, 0x24, 0x11, 0xA0}},
    {&Build::add_property_listener,
     32,
     {0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x08, 0xC7, 0x07, 0xDC, 0x0C, 0x3C, 0xF3, 0x6E, 0x53, 0x61,
      0xF8, 0x7F, 0x62, 0x2F, 0x71, 0x1F, 0x13, 0x66, 0x04, 0xD1, 0x03, 0x01, 0x50, 0x74, 0xE3, 0x6F}},
    {&Build::property_valid,
     32,
     {0xE6, 0x2F, 0x22, 0x4F, 0xF3, 0x6E, 0x40, 0x74, 0x49, 0x50, 0xE3, 0x6F, 0x26, 0x4F, 0x0B, 0x00,
      0xF6, 0x6E, 0x00, 0x00, 0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x0A, 0xC7, 0x09, 0xDC, 0x0C, 0x3C}},
    {&Build::stock_set_value,
     32,
     {0x86, 0x2F, 0x96, 0x2F, 0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x07, 0xC7, 0x06, 0xDC, 0x0C, 0x3C,
      0xE0, 0x7F, 0xF3, 0x6E, 0x07, 0xE1, 0x16, 0x35, 0x18, 0x8D, 0x63, 0x69, 0x03, 0xC7, 0x5C, 0x01}},
    {&Build::stock_set_unit,
     32,
     {0x86, 0x2F, 0x96, 0x2F, 0xA6, 0x2F, 0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x47, 0xC7, 0x47, 0xDC,
      0x0C, 0x3C, 0xE0, 0x7F, 0xF3, 0x6E, 0x43, 0x69, 0x53, 0x60, 0x58, 0x25, 0x05, 0x8D, 0x63, 0x6A}},
    {&Build::stock_set_visible,
     32,
     {0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x08, 0xC7, 0x07, 0xDC, 0x0C, 0x3C, 0xF3, 0x6E, 0x09, 0x90,
      0x56, 0x04, 0x04, 0x74, 0x05, 0xD1, 0x03, 0x01, 0x00, 0xE5, 0xE3, 0x6F, 0x26, 0x4F, 0xF6, 0x6E}},
    {&Build::string_new,
     32,
     {0x86, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0xF3, 0x6E, 0x06, 0xD0, 0x0B, 0x40, 0x43, 0x68, 0x03, 0x64,
      0x05, 0xD0, 0x0B, 0x40, 0x09, 0x00, 0x02, 0x28, 0xE3, 0x6F, 0x26, 0x4F, 0xF6, 0x6E, 0x0B, 0x00}},
    {&Build::string_format,
     32,
     {0x86, 0x2F, 0x96, 0x2F, 0xA6, 0x2F, 0xC6, 0x2F, 0xE6, 0x2F, 0xCB, 0xFF, 0x22, 0x4F, 0x2C, 0xC7,
      0x2B, 0xDC, 0x0C, 0x3C, 0xBC, 0x7F, 0xF3, 0x6E, 0xE3, 0x61, 0x34, 0x71, 0x6D, 0x1E, 0x7E, 0x1E}},
    {&Build::string_done,
     32,
     {0x86, 0x2F, 0x96, 0x2F, 0xA6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0xF3, 0x6E, 0x0E, 0xDA, 0x0B, 0x4A,
      0x43, 0x69, 0x03, 0x68, 0x0D, 0xD0, 0x0B, 0x40, 0x09, 0x00, 0x00, 0x38, 0x0C, 0x89, 0x0B, 0x4A}},
};
const unsigned FINGERPRINT_COUNT = sizeof FINGERPRINTS / sizeof FINGERPRINTS[0];

}

#endif
