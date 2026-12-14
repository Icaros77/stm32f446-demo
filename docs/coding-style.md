# Coding style

This is how the code in this repository is written. Most of it is checked by the compiler
or the tests; the rest is convention. Where the code does not follow a rule yet, it is
listed under [Known exceptions](#known-exceptions), so the rule is still the target.

The one rule of the project, the size of a function body, is in [coding-rule.md](coding-rule.md).
The shape of the code that results is in [architecture.md](architecture.md).

## Language and build

- C23 (`-std=c23`, extensions off). Use what it gives: `nullptr`, `constexpr`,
  `[[nodiscard]]`, `[[noreturn]]`, enums with an underlying type (`enum : uint8_t`), `auto`
  only where the type is obvious from the right side.
- Freestanding: `-ffreestanding -nostdlib -nostartfiles`. No libc. Whatever the code needs
  from it (`memcpy`, string helpers) lives in `common/`.
- Target: Cortex-M4, `arm-none-eabi-gcc` 13 or newer.
- The warning set is `-Wall -Wextra -Wswitch-enum -Wconversion -Wshadow`. A change adds no
  new warnings. `-Wswitch-enum` means a `switch` over an enum lists every value, with no
  `default` that hides a new one.
- Fixed-width types (`uint32_t`) for anything that touches hardware, protocols or memory.
  `size_t` for sizes and counts of memory. `bool` for yes/no.
- Integer literals carry their type: `0u`, `1000000u`. Mixing signed and unsigned has to be
  a decision, written with an explicit cast.

## Formatting

The rules are in `.editorconfig`; let the editor apply them.

- Line endings are LF, everywhere. The repository stores LF, and so do the CI runners; a CRLF
  after `#!` also breaks a script on Linux. `third_party/` is vendored and left as it came.
- 4 spaces, never tabs. UTF-8. A newline at the end of the file.
- Lines stay under about 100 characters.
- Braces on the same line (`if (x) {`), and always present, also for one statement.
  `else` follows the closing brace.
- A function with more than two or three parameters puts one parameter per line, and the
  closing `) {` on its own line:

  ```c
  Serial_Result_t serial_init(
      Serial_t *serial,
      Uart_t *uart,
      uint8_t *rx_storage,
      uint32_t rx_size
  ) {
  ```

- A long condition breaks before the operator, with `||` or `&&` leading the new line.
- `*` binds to the name: `Uart_t *uart`.
- `()` is never used for "no parameters": write `(void)`.

## Names

| What | Style | Example |
|---|---|---|
| Files | lowercase, underscores | `board_usart2.c`, `serial_transport.h` |
| Functions | `module_verb_noun`, lowercase | `uart_irq_enable`, `flash_region_erase` |
| File-private functions | `static`, no module prefix | `rx_service` |
| Handle and struct types | `Name_t` | `Uart_t`, `Serial_t`, `Flash_Region_t` |
| Config types | `Name_Config` | `I2C_Config`, `PWM_Config` |
| Status enums | `MODULE_STATUS` | `UART_STATUS` |
| Status values | `MODULE_OK`, `MODULE_ERR_<WHAT>` | `UART_ERR_TIMEOUT` |
| Operation enums | `MODULE_OP`, values `MODULE_OP_<WHAT>` | `FLASH_OP_ERASE` |
| Constants and macros | `UPPER_SNAKE` | `READ_PERIOD_MS` |
| Include guards | `BLINK_<FILE>_H` | `BLINK_SERIAL_H` |

- The module prefix is the library's name, so a reader can see where a function lives.
- `MODULE_OK` is 0, so `{0}` and a zero-initialised result mean success.
- Constants are `constexpr` (or `static constexpr` in a `.c` file) and not `#define`, unless
  the preprocessor is needed (a guard, a macro that uses `__LINE__`).
- Register-level names follow the datasheet (`UART_FLAG_RXNE`, `CR1_TXEIE`), so the code
  can be checked against the manual.
- Booleans read as a question: `uart_irq_enabled`, `board_button_pressed`.

## Headers

- One feature per header. `board.h` only holds the shared status types; each part of the
  board has its own header and its own `.c` file, so a binary links only what it uses.
- A header includes only what its declarations need. A `.c` file includes its own header
  first.
- Every public function has a comment in its header that states the contract: what the
  arguments must be, who owns the memory, and when an output is valid. The comment explains
  what the name cannot.
- Every function that returns a status or a result is `[[nodiscard]]`.
- Private declarations go into a separate header that is not on the public include path
  (`board_internal.h`).

## Errors

- A function that can fail returns a status. The richer modules return a result struct:

  ```c
  typedef struct {
      MODULE_STATUS status;    // the outcome; MODULE_OK is 0
      MODULE_OP operation;     // what was being done
      uint32_t source;         // left 0; the layer above fills it in for the log
      uint32_t code;           // the detail: a hardware flag, an offset, the driver's code
      uint32_t line;           // where in the .c file it was decided (__LINE__)
  } Module_Result_t;
  ```

  Each `.c` file defines `RESULT_OK(op)` and `RESULT_FAILED(op, status, detail)` for it.
  `Flash_Result_t`, `Uart_Result_t`, `Serial_Result_t` and `Board_Result_t` are the
  examples to copy.
- A layer reports its own status and puts the layer below's code into `code`. It does not
  hide the lower code and does not translate it away.
- An output parameter is written only when the function succeeds. A caller that reads it
  after a failure is wrong, and the header comment says so.
- Arguments are checked at the top, `nullptr` first, and the function returns before it has
  touched anything.
- A hardware wait always has a bound and returns a timeout. Nothing spins forever.
- Nothing is silently ignored. A result that is dropped on purpose is cast to `(void)` with
  a reason next to it.
- A fatal error in the application goes through the board's `board_fail(code)`, which blinks
  the code on the LED. Libraries never call it; they return the error.

## Structure and layering

```
drivers  ->  board, serial  ->  app / bootloader  ->  main.c
```

- A **driver** knows one peripheral of the chip and nothing about the board. It takes the
  register block as an argument, so a test can give it a fake one.
- **board** is the wiring: which pin, which alternate function, which clock. It owns no
  state for the peripherals it starts; the caller passes in the handle to fill.
- **serial** and **app** work on handles. `app` never includes a `board_*.h`.
- **main.c** is the composition root: it calls board, passes the handles into the app, and
  defines the interrupt handlers as a single line that calls into a library.
- Dependencies point downwards. A lower layer never includes or calls a higher one.
- A function that only forwards to one other function is not added. A new function has to
  decide something, check something or combine steps.
- The patterns that are there to show a technique (typestate builders, the framer and
  transport split, hooks as `{fn, ctx}`) are kept, even where a shorter solution exists.

## State and interrupts

- No hidden global state in a library. State lives in a struct the caller owns, and the
  storage (buffers, handles) is passed in. The only globals are in `main.c`.
  One exception, in `board` only: a peripheral with a fixed role here (USART2, I2C1, TIM2, ADC1, ADC2) has a
  `static atomic_flag`, and each stream of DMA1 and DMA2 a bit in one atomic byte each, that records it was
  given away. A second
  `_init` answers `BOARD_ERR_TAKEN` and a `_release` hands it back. The hardware is a singleton,
  and the flag is that fact in code. A driver never has one: it serves any instance.
- Data shared with an interrupt handler is `volatile`, and every access outside the
  handler that must not be torn is in a short critical section or is a single word.
- An interrupt handler stays small: it reads flags, moves bytes and sets counters.
  Anything that needs time goes to the main loop.
- Ring buffers have a power-of-two size, the caller provides the storage, and a full ring
  drops and counts instead of blocking.
- A race that was found gets a test that fails without the fix (see the TXEIE test in
  `test_serial.c`).

## Comments

- A comment says why, or states a contract. It does not repeat the line below it.
- A block comment at the top of a test file lists what the tests cover, what the fake
  hardware is, and the register bits it uses.
- No commented-out code. Git has the old version.
- `TODO` marks work that is known and has a reason it is not done yet. A placeholder value
  carries a `// tmp` and a `TODO` that says what replaces it.

## Tests

- The framework is Unity, run through CTest. One test program per module:
  `tests/test_<module>.c`, registered in `tests/CMakeLists.txt` with `add_unity_test`.
- Test names start with `test_` and read as a sentence that says what happens and when:
  `test_clock_init_failure_is_reported_with_the_drivers_code_and_skips_systick`.
- The hardware is a fake register block (`USART_TypeDef regs;`). When a layer is tested
  on its own, the layer below is replaced with the linker's `--wrap` and a recorder that
  keeps a log of the calls. The tests then read the log.
- A test states its expectation with a literal written by hand, not by calling the code
  under test. Two literals that look alike are not shared.
- Tests cover the error paths as much as the normal ones: every status a function can
  return has a test that produces it, and every null argument has one.
- A test that is meant to catch a bug is proven by breaking the code on purpose and
  watching it fail.
- The test code is held to the same formatting and warning rules as the firmware. The
  host's `-Wconversion` noise in the CMSIS headers is a known exception.
- What the host tests cannot check (that PA2 really is the ST-Link's TX line, timing,
  interrupts) is checked on the board, and the README says which parts were.

## Rust (the host tool in `tools/app`)

- `cargo fmt` and `cargo clippy` are run before a commit and are expected to be clean.
  Edition and tooling follow the workspace.
- Test names are `should_<expected>_when_<condition>`, one module per function under test.
- The assertions stay in the crate that is being tested; the helper crates build inputs,
  mocks and the expected bytes, and never assert.
- An `Op` decides what to do with a result and what to tell the user; the protocol layer
  just returns it.

## Known exceptions

These are not yet in line with the rules above. Do not copy them into new code.

- Type names: `Flash_Config`, `Flash_t`, `Image_Header`, `Image_Entry`, `Protocol_Handlers`,
  `Bootloader_Ctx` and `UART_CONFIG` do not follow `Name_t` / `Name_Config`.
- Drivers other than flash, uart and serial return a bare status enum instead of a result
  struct. They move to result structs with the logging layer.
- `source` is 0 everywhere until the logger exists.
- The `5u // tmp` placeholders in `bootloader/handlers.c`.
- The `switch` in the bootloader's poll loop has no `break` after the last case.
- `logger/logger.c` is empty.
- `cargo fmt --check` still reports differences in the Rust tool; it has not been run over the
  workspace yet.
- About 50 lines in 13 firmware files are longer than 100 characters.
