# app: host tool for the STM32 bootloader

A command-line tool in Rust that talks to the bootloader of the STM32F446RE over a serial
port (the ST-Link virtual COM port). It can check the link, erase the application region,
upload an image, ask the bootloader to verify it, and boot it.

> This project is a showcase. Some parts are built with more structure than the task needs
> (typestate frame builders, a framer/transport split, separate crates for traits and test
> helpers) to show those patterns. A shorter solution exists for most of them.

## Usage

```
cargo build --release            # binary: target/release/app
app <command> [port=PATH] [baud=N] [timeout=MS]
```

| Command | What it does |
|---|---|
| `help` | prints the usage |
| `hello` | protocol version and largest payload of the bootloader |
| `selftest` | exercises the error paths without touching flash (run on a freshly reset bootloader) |
| `erase` | erases the application region |
| `upload file=PATH [boot]` | erase, write, verify; with `boot` starts the app afterwards |
| `finish` | asks the bootloader to verify the image in flash |
| `boot` | starts the app (only after a successful `finish`) |

Options and defaults: `port=/dev/ttyACM0`, `baud=115200`, `timeout=500` (milliseconds per
read; erase always waits 60 s).

Exit code: 0 ok, 1 the command failed, 2 the port cannot be used.

To enter the bootloader, hold the blue USER button, press and release the black RESET
button, and keep holding the blue one for about a second.

Example:

```
app hello port=/dev/ttyACM0
app upload file=build/app.bin boot
```

## Cross-compiling for a Raspberry Pi 5

The board is wired to a Pi, so the tool is usually built on a PC and copied over. One-time
setup on an Ubuntu/Debian x86_64 host:

```
rustup target add aarch64-unknown-linux-gnu
sudo apt install gcc-aarch64-linux-gnu
```

`.cargo/config.toml` already tells cargo to link that target with `aarch64-linux-gnu-gcc`.
`serialport` is built without its default features (no `libudev`): the tool opens the port
by the path it is given and never lists ports, so there is nothing to link on the Pi.

Build and copy:

```
cargo build --release --target aarch64-unknown-linux-gnu
scp target/aarch64-unknown-linux-gnu/release/app <user>@<pi>:~/
```

The binary needs glibc 2.34 or newer, which Raspberry Pi OS Bookworm (2.36) has. For an
older system, the `aarch64-unknown-linux-musl` target gives a static binary instead.

## The protocol

Request: `A5 | cmd | len (u16 LE) | payload | crc32 (u32 LE)`.
Reply: `A5 | cmd | 0x80 | len | status, data... | crc32`.
The CRC is zlib's CRC-32 and covers everything except the start byte. The payload is at
most 512 bytes.

Commands: 1 HELLO, 2 ERASE, 3 WRITE (u32 offset + data, 4-byte aligned), 4 FINISH, 5 BOOT.
Statuses: 0 OK, 1 BadCrc, 2 BadLength, 3 BadCommand, 4 HandlerFailed, 5 NotReady.

The bootloader side is in `boot/` and `bootloader/protocol.c`.

## Layout

A Cargo workspace:

```
cli/          the crate with the binary `app`
contracts/    traits and types shared between cli and the test helpers
test_utils/   mocks and helpers for the tests of cli
```

Inside `cli/src`:

- `args`: turns the command line into arguments
- `ops`: one module per command; each Op decides what to do with a result and what advice
  to print
- `protocol`: `Protocol<T: Transport, F: Framer>` and the `UartFramer`
- `transport` and `peripherals`: the serial port

The protocol has three layers:

1. Transport moves bytes (`Transport`).
2. Framing delimits and checks them (`Framer`: `encode`, `read_frame`, `decode`). It differs
   per link, so another link (SPI, say) gets another framer.
3. Messages are commands and their replies. Ops work on a `Reply` only.

`UartFramer` builds and checks frames with typestate builders: the steps must be taken in
order, and a reply is only returned when every check passed. The CRC is checked before
anything in the frame is trusted.

## Tests

```
cargo test --workspace           # unit tests of all three crates
ctest --test-dir tests/build-tests   # from the repo root: also runs the app against the simulator
```

- `contracts` is a crate of traits, so `test_utils` can implement them without depending
  on `cli`.
- `test_utils` provides `LocalTransport` and `LocalFramer` (in-memory stand-ins),
  `mockall` mocks of both traits, and `wire`, which builds the expected bytes independently
  of the code under test. It never asserts; the assertions stay in `cli`.
- Test names follow `should_<expected>_when_<condition>`, with one module per function.
- `tests/test_cli_rust.py` runs the built binary against `proto_sim`, the C simulator of
  the bootloader.
