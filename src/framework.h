// The part of HmiMain's plugin framework (libAppFramework.A.so) this plugin
// uses, declared by hand: the target has no headers for it. Every name here
// must mangle to a symbol in stubs/libAppFramework.A.so.syms, which lists the
// library's exports; the build links against stubs made from that list.
#ifndef TYRE_FRAMEWORK_H
#define TYRE_FRAMEWORK_H

namespace bmw {

class IDispatcher;
class Bundle;
class Parcel;

// One pointer in the library (its constructors write only offset 0).
template <class T> class BasicString {
public:
    explicit BasicString(const T *text);
    BasicString(const BasicString &other);
    ~BasicString();

private:
    T *data_;
};

// The library calls function(object, argument).
template <class R, class A1, class A2, class A3, class A4> struct Delegate {
    void *object;
    R (*function)(void *object, A1 argument);
};

typedef Delegate<bool, const Parcel &, void, void, void> ParcelHandler;

class PluginApp {
public:
    PluginApp(IDispatcher &dispatcher, BasicString<char> name, const Bundle &dependencies,
              const Bundle &parameters);
    ~PluginApp();

    // An raAction of the description, or an event (focus is 1) of a state.
    void addHandler(unsigned id, const ParcelHandler &handler);
    void addHandler(unsigned id, unsigned event, const ParcelHandler &handler);

    // Text for an raDataModel of the description.
    void updateModel(unsigned id, const char *text);

private:
    // The library's object is smaller (its constructor writes up to about
    // offset 124); new must only reserve at least that much.
    unsigned char opaque_[1024];
};

}

#endif
