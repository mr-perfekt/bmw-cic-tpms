// What the plugin calls inside HmiMain, which exports none of it: addresses in
// HmiMain B1107-501-1121A (CIC_L6_1107 Build 11, the E60 LCI build). The plugin
// first compares the code at each address with the bytes below and calls
// nothing if one differs, so another build only loses the pressures.
#ifndef TYRE_HMIMAIN_H
#define TYRE_HMIMAIN_H

namespace hmimain {

const char BUILD[] = "B1107-501-1121A";

// CPxyVehicle *(unsigned instance): HmiMain's vehicle service object.
const unsigned long VEHICLE_SERVICE = 0x08CC643C;

// CDelegateTarget(void *self), ~CDelegateTarget(void *self): the object a
// listener is registered with; destroying it drops its registrations.
const unsigned long DELEGATE_TARGET = 0x08201B38;
const unsigned long DELEGATE_TARGET_DONE = 0x08D6DD88;
const unsigned DELEGATE_TARGET_WORDS = 5;

// int (void *property, void *target, void (*callback)(void *, void *), 0):
// non-zero when the listener is registered.
const unsigned long ADD_PROPERTY_LISTENER = 0x082C2130;

// int (void *property): non-zero while the property holds a received value.
const unsigned long PROPERTY_VALID = 0x08D19E80;

// CPxyVehicle::CRDCValues, gateway function 0x207, fed from 0x31C bytes 2 to 6:
// a 16-bit field at +124, then five pressure bytes (front left, front right,
// rear left, rear right, spare) at +126, each 25 mbar gauge, 0xFF for none.
const unsigned RDC_VALUES_MEMBER = 0x838;
const unsigned long RDC_VALUES_VTABLE = 0x09225B40;
const unsigned RDC_FIELD = 124;
const unsigned RDC_PRESSURES = 126;

struct Fingerprint {
    unsigned long address;
    unsigned char bytes[16];
};

const Fingerprint FINGERPRINTS[] = {
    {VEHICLE_SERVICE, {0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x0D, 0xC7, 0x0C, 0xDC, 0x0C, 0x3C, 0xF3, 0x6E, 0x43, 0x65}},
    {DELEGATE_TARGET, {0xE6, 0x2F, 0x22, 0x4F, 0xF3, 0x6E, 0x04, 0xD1, 0x12, 0x24, 0x04, 0xD1, 0x0B, 0x41, 0x04, 0x74}},
    {DELEGATE_TARGET_DONE, {0x86, 0x2F, 0x96, 0x2F, 0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x17, 0xC7, 0x16, 0xDC, 0x0C, 0x3C}},
    {ADD_PROPERTY_LISTENER, {0xC6, 0x2F, 0xE6, 0x2F, 0x22, 0x4F, 0x08, 0xC7, 0x07, 0xDC, 0x0C, 0x3C, 0xF3, 0x6E, 0x53, 0x61}},
    {PROPERTY_VALID, {0xE6, 0x2F, 0x22, 0x4F, 0xF3, 0x6E, 0x40, 0x74, 0x49, 0x50, 0xE3, 0x6F, 0x26, 0x4F, 0x0B, 0x00}},
};

}

#endif
