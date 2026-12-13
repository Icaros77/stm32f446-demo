# The coding rule

This project has one rule.

> **A function body holds at most 60 statements. 85 is the hard limit.**

A statement is counted by its semicolon: every `;` in the body counts, including those in
nested blocks. Comments and string literals do not count, and neither do the two semicolons
in a `for (init; condition; step)` header.

| Statements | What it means |
|---|---|
| up to 60 | normal |
| 61 to 85 | allowed when the function really does one thing; say in review why it cannot be split |
| over 85 | not allowed; split it |

Nearly every function in the project is far below this. Sixty is where a function stops being
comfortable to read in one go, and where it nearly always does more than one job.

## Why statements, not lines

Lines change with formatting: where the braces go, how a call is wrapped, how many blank lines
there are. A statement does not. Counting semicolons gives the same number for a function
whatever the style, so the rule cannot be met by reformatting.

## Why this rule

The rule is not about length. It is a way to enforce one idea: **a function has one
responsibility, and a piece of code lives in the place that is responsible for it.**

A function that needs more than 60 statements is almost always doing more than one thing:
checking arguments, talking to hardware, deciding what a result means, and reporting it. The
fix is to split it by those responsibilities, and each part then has to land where it belongs:
the register work in a driver, the choice of pins in board, the decision in app. The layers in
[architecture.md](architecture.md) are what this produces when the rule is followed. They were
not drawn first.

So the rule has no list of other rules behind it about structure. If the splitting is done
properly, and each piece of work goes to the module that is responsible for it, the structure
follows.

## How to split

Split by responsibility, not by count. A good extraction has a name that says one job, and it
can be understood, and tested, on its own.

- **Separate what changes for different reasons.** `serial.c` has `rx_service` and
  `tx_service` for the two interrupt flags, and `serial_irq` only calls them. The
  `board/` library has a file for each peripheral, because a binary should link only the wiring
  it starts.
- **Separate deciding from doing.** `app.c` has `read_and_report`, which reads, decides and
  sends, and `app_step`, which only decides when it is time. The bootloader's `protocol.c`
  has one `handle_<command>` for each command and `dispatch` that picks one.
- **Move the code to the layer that owns the knowledge.** If a function in app has to know
  which pin a servo is on, the pin belongs in board. If a function in board has to know what
  a CRC mismatch means, the decision belongs higher up.
- **Early returns are a tool.** Checking arguments first and returning at once keeps the main
  path short and flat.

What the rule does not ask for:

- **No thin wrappers.** A function that only forwards a call to another function is not an
  extraction. It adds a name and nothing else. If a piece has no decision, check or step of
  its own, leave it inline.
- **No splitting to hit the number.** Cutting a function in the middle of a thought, so that
  both halves pass the limit, is worse than a function of 70 statements that reads in order.
  This is what the 61 to 85 band is for.
- **No merging to avoid a split.** A function over the limit is not made shorter by moving
  its code into a macro.

## What the rule applies to

- Every function in the firmware, bootloader, board, drivers and libraries.
- Tests, with one exception: the `main` of a test file is a list of `RUN_TEST(...)` lines, one
  statement each. It is a table, not logic, and it may go up to the hard limit of 85.
- The Rust code follows the same idea. It is not measured yet; the closest tool is clippy's
  `too_many_lines` lint, which is off by default and counts lines, not statements.

## Where the code stands

Measured over the C sources when this was written (2026-12-13), counting semicolons:

- 152 functions in firmware, bootloader, board, drivers and libraries
- none over 60, none over 85
- the longest are `protocol_poll` (51), `rcc_clock_init` (43), `rcc_config_verify` (27),
  `rcc_clocks_read` (27) and the bootloader's `main` (25)
- in the tests, every test function is at most 32; only the `main` of `test_uart.c` (73) and
  `test_flash.c` (69) are over 60, which is the table case above

`protocol_poll` is the one to watch: it is the main state machine, and it holds the
frame-reading state. Adding a case there is where the rule will first ask for a split.

## Checking

`tools/check_function_length.py` counts the statements of every function in the C sources and
headers (not `third_party/`). It warns above 60 and fails above 85, and CI runs it on every push.
The `main` of a test file only has the hard limit. To run it yourself:

```bash
python3 tools/check_function_length.py            # all sources
python3 tools/check_function_length.py bootloader # one directory or file
```

The script is a counter and does not judge. A function can pass and still do two jobs, and a
long one can be right. Review is where that is decided.
