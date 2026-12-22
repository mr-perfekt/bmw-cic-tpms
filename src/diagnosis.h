// Diagnosis requests to the car's control units from inside the CIC, through its
// own MOST-over-IP server (MoipServer, 127.0.0.1:10200), as MOST diagnosis
// function block 06/F7; the car's gateway passes them on to the K-CAN. The
// server's protocol was worked out and documented by josemalm32
// (cic-plugin-framework, docs/moip-api.md).
#ifndef TYRE_DIAGNOSIS_H
#define TYRE_DIAGNOSIS_H

namespace tyre {

// One connection, used by one thread. Every wait ends early, as a failure,
// once wanted() is false.
class Diagnosis {
public:
    explicit Diagnosis(bool (*wanted)());
    ~Diagnosis();

    bool open();
    void close();

    // Sends one KWP2000 request; the length of the unit's answer, 0 if none
    // came, -1 if the connection is lost.
    int request(unsigned char unit, const unsigned char *data, unsigned length, unsigned char *answer,
                unsigned size);

    // Reads and drops what the server sends until ms have passed; false if the
    // connection is lost or no longer wanted.
    bool idle(long ms);

private:
    enum {
        FRAME_SIZE = 4096
    };

    bool send_frame(const unsigned char *frame, unsigned length);
    int receive(unsigned char *data, unsigned length, long deadline);
    int read_frame(long deadline);

    bool (*wanted_)();
    int socket_;
    unsigned char frame_[FRAME_SIZE];
};

}

#endif
