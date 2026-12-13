# Running the host tests

The unit tests run on the PC, not on the board. They use a fake register block
(`USART_TypeDef regs;` and so on), so no hardware is needed. Every test file
`tests/test_<name>.c` becomes its own program `test_<name>`, registered in
`tests/CMakeLists.txt` with `add_unity_test(<name> ...)`.

Below, `build-tests` is the build directory configured from `tests/`:

```bash
cmake -S tests -B build-tests        # once, or after editing a CMakeLists.txt
```

## 1. Run one test program directly

Build only the program you are working on, then run it:

```bash
cmake --build build-tests --target test_rcc_config
./build-tests/test_rcc_config
```

Unity prints one line per test and a summary:

```
tests/test_rcc_config.c:305:test_verify_our_180mhz_config:PASS
...
-----------------------
46 Tests 0 Failures 0 Ignored
OK
```

Show only the failures:

```bash
./build-tests/test_rcc_config | grep -v PASS
```

Useful when something crashes (the programs are built with AddressSanitizer
and UBSan, so an out-of-bounds access or a division by zero aborts with a report):

```bash
./build-tests/test_rcc_config            # the sanitizer report prints on stderr
gdb ./build-tests/test_rcc_config        # step through a failing test
```

Build everything at once:

```bash
cmake --build build-tests
```

## 2. Run through CTest

CTest knows every program by the name given in `add_unity_test`. `ctest -N` lists them:
the C tests (`gpio`, `board`, `app`, `systick`, `rcc`, `rcc_waits`, `rcc_clocks`,
`rcc_config`, `rcc_init`, `fault`, `uart`, `serial`, `serial_rx`, `serial_tx`, `i2c_timing`,
`i2c_master`, `ring_buffer`, `mpu6050`, `pwm`, `servo`, `common_format`, `crc32`, `image`,
`flash`, `app_flash`, `protocol`, `handlers`) and the tests of the upload tools
(`upload_script`, `cli_build`, `cli_unit`, `cli_vs_sim`). Run from the build directory:

```bash
cd build-tests
ctest                                  # all of them, one line each
ctest --output-on-failure              # print the output of the ones that fail
ctest -R rcc_config                    # only this one
ctest -R "rcc_config|rcc_clocks"       # two of them
ctest -R '^uart$'                      # exact name (see the note below)
ctest -V -R serial_tx                    # verbose: every test line
ctest --rerun-failed --output-on-failure   # only what failed last time
```

`-R` takes a regular expression, so it matches substrings:

- `-R serial` runs `serial`, `serial_rx` and `serial_tx`.
- `-R rcc` runs `rcc`, `rcc_waits`, `rcc_clocks` and `rcc_config`.
- Anchor it (`'^uart$'`) to run exactly one.

`ctest` does not rebuild. After editing code, build first:

```bash
cmake --build build-tests && ctest --output-on-failure
```

## Which one to use

- Working on one module and running it many times: build that one target and run the program.
- A test fails and you want to debug it: run the program under `gdb`.
- Checking that nothing else broke: `cmake --build build-tests && ctest --output-on-failure`.
- Re-running only the failures: `ctest --rerun-failed --output-on-failure`.

## In CLion

Every `test_*` target gets its own run configuration. Pick it in the toolbar to
run it, or click the gutter icon and choose Debug to stop at a breakpoint inside
the test or the driver.
