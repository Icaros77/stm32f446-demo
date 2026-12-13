// Pseudo-terminal setup for proto_sim. Kept apart because <termios.h> defines CR1 and
// friends, which clash with the register names in ST's device headers.

#define _GNU_SOURCE
#include <fcntl.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include "pty.h"

int pty_open_raw(const char **slave_path) {
    const int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) < 0 || unlockpt(master) < 0) {
        return -1;
    }
    *slave_path = ptsname(master);

    // Raw mode, or the line discipline would echo and edit the binary frames. The slave
    // stays open for the life of the process so reads on the master never see a hang-up.
    const int slave = open(*slave_path, O_RDWR | O_NOCTTY);
    if (slave < 0) {
        return -1;
    }
    struct termios t;
    tcgetattr(slave, &t);
    cfmakeraw(&t);
    tcsetattr(slave, TCSANOW, &t);

    return master;
}
