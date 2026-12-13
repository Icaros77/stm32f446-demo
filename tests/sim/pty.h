#ifndef PROTO_SIM_PTY_H
#define PROTO_SIM_PTY_H

// Opens a pseudo-terminal in raw mode. Returns the master fd (or -1) and the slave's path.
int pty_open_raw(const char **slave_path);

#endif
