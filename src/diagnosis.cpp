#include "diagnosis.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "log.h"

namespace {

const unsigned short PORT = 10200;
const unsigned char TESTER = 0xF7;
const unsigned char NETWORK_ON = 4;
const long NETWORK_MS = 10000;
const long SETTLE_MS = 2000;
const long ANSWER_MS = 2500;
const long PENDING_MS = 5000;
const long REST_OF_FRAME_MS = 2000;
const long SLICE_MS = 250;

// Offsets in a frame: 16-bit length of all of it, kind, then for a MOST
// message the function block, its instance, the function and the operation.
enum {
    KIND = 2,
    NETWORK_STATUS = 3,
    BLOCK = 6,
    INSTANCE = 7,
    FUNCTION = 8,
    OPERATION = 10,
    UNIT = 12,
    REPLY = 14
};

enum {
    KIND_MESSAGE = 2,
    KIND_NETWORK = 3
};

enum {
    ERROR = 0x09,
    PROCESSING = 0x0A,
    PROCESSING_ACK = 0x0B,
    STATUS = 0x0C,
    RESULT = 0x0D,
    ERROR_ACK = 0x0F
};

}

namespace tyre {

Diagnosis::Diagnosis(bool (*wanted)()) : wanted_(wanted), socket_(-1)
{
}

Diagnosis::~Diagnosis()
{
    close();
}

void Diagnosis::close()
{
    if (socket_ >= 0) {
        ::close(socket_);
        socket_ = -1;
    }
}

bool Diagnosis::send_frame(const unsigned char *frame, unsigned length)
{
    return send(socket_, frame, length, 0) == (int)length;
}

// 1 when all of it came, 0 at the deadline or once it is not wanted, -1 on error.
int Diagnosis::receive(unsigned char *data, unsigned length, long deadline)
{
    while (length > 0) {
        long left = deadline - now_ms();

        if (left <= 0 || !wanted_()) {
            return 0;
        }

        long slice = left < SLICE_MS ? left : SLICE_MS;
        timeval timeout;
        timeout.tv_sec = 0;
        timeout.tv_usec = slice * 1000;
        fd_set sockets;
        FD_ZERO(&sockets);
        FD_SET(socket_, &sockets);
        int ready = select(socket_ + 1, &sockets, 0, 0, &timeout);

        if (ready < 0) {
            return -1;
        }

        if (ready == 0) {
            continue;
        }

        int count = recv(socket_, data, length, 0);

        if (count <= 0) {
            return -1;
        }

        data += count;
        length -= count;
    }

    return 1;
}

// The length of the frame now in frame_, 0 if none came, -1 on error.
int Diagnosis::read_frame(long deadline)
{
    int got = receive(frame_, 2, deadline);

    if (got <= 0) {
        return got;
    }

    int length = frame_[0] << 8 | frame_[1];

    if (length < 4 || length > FRAME_SIZE) {
        log_line("diagnosis: bad frame length");
        return -1;
    }

    // Half a frame cannot be taken up again later.
    return receive(frame_ + 2, length - 2, now_ms() + REST_OF_FRAME_MS) == 1 ? length : -1;
}

bool Diagnosis::open()
{
    static const unsigned char HELLO[] = {0x00, 0x08, 0x06, 0xDB, 0x00, 0x01, 0x00, 0x02, 0x00, 0x04, 0x01, 0x09};
    static const unsigned char REGISTER[] = {0x00, 0x08, 0x01, 0x00, 0x05, 0x06, TESTER, 0x00};

    close();
    socket_ = socket(AF_INET, SOCK_STREAM, 0);

    if (socket_ < 0) {
        return false;
    }

    sockaddr_in server;
    memset(&server, 0, sizeof server);
    server.sin_family = AF_INET;
    server.sin_port = htons(PORT);
    server.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (connect(socket_, (sockaddr *)&server, sizeof server) < 0 || !send_frame(HELLO, sizeof HELLO)) {
        log_line("diagnosis: no server");
        close();
        return false;
    }

    // Registering before the network is on makes the server drop the connection.
    long deadline = now_ms() + NETWORK_MS;
    bool network_on = false;

    while (!network_on) {
        int length = read_frame(deadline);

        if (length <= 0) {
            if (wanted_()) {
                log_line("diagnosis: the network did not come on");
            }

            close();
            return false;
        }

        network_on = length == 4 && frame_[KIND] == KIND_NETWORK && frame_[NETWORK_STATUS] == NETWORK_ON;
    }

    if (!send_frame(REGISTER, sizeof REGISTER) || !idle(SETTLE_MS)) {
        close();
        return false;
    }

    return true;
}

bool Diagnosis::idle(long ms)
{
    long deadline = now_ms() + ms;
    int length;

    do {
        length = read_frame(deadline);
    } while (length > 0);

    return length == 0 && wanted_();
}

int Diagnosis::request(unsigned char unit, const unsigned char *data, unsigned length, unsigned char *answer,
                       unsigned size)
{
    unsigned char message[32] = {0x00, 0x00, KIND_MESSAGE, 0xDB, 0x00, 0x00, 0x06, TESTER, 0x00, 0x50, 0x00, 0x00,
                                 TESTER, unit};

    if (REPLY + length > sizeof message) {
        return 0;
    }

    message[1] = REPLY + length;
    memcpy(message + REPLY, data, length);

    if (!send_frame(message, REPLY + length)) {
        return -1;
    }

    long deadline = now_ms() + ANSWER_MS;

    for (;;) {
        int received = read_frame(deadline);

        if (received <= 0) {
            return received;
        }

        if (received < UNIT || frame_[KIND] != KIND_MESSAGE || memcmp(frame_ + BLOCK, message + BLOCK, 4) != 0) {
            continue;
        }

        switch (frame_[OPERATION]) {
        case PROCESSING:
        case PROCESSING_ACK:
            deadline = now_ms() + PENDING_MS;
            break;

        case ERROR:
        case ERROR_ACK:
            return 0;

        case STATUS:
        case RESULT: {
            int count = received - REPLY;

            if (count <= 0 || frame_[UNIT] != unit) {
                break;
            }

            // KWP2000 negative response 78: the answer is still to come.
            if (count >= 3 && frame_[REPLY] == 0x7F && frame_[REPLY + 2] == 0x78) {
                deadline = now_ms() + PENDING_MS;
                break;
            }

            if (count > (int)size) {
                count = size;
            }

            memcpy(answer, frame_ + REPLY, count);
            return count;
        }
        }
    }
}

}
