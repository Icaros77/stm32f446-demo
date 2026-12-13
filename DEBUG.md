# Debugging from the console (WSL)

Run everything from the project root: `~/stm32fe446`.
Build first (CLion hammer, or `cmake --build cmake-build-firmware-debug`).

## 0. Board visible in WSL?

Windows PowerShell (admin), once per plug-in / WSL restart:

    usbipd list
    usbipd attach --wsl --busid <BUSID>      # the ST-Link was 1-1

WSL check:

    probe-rs list

## 1. Server (terminal 1) - leave it running

    openocd -f board/st_nucleo_f4.cfg

Ready when it prints: `Listening on port 3333 for gdb connections`
Stop with Ctrl+C.

## 2. Client (terminal 2)

` gdb-multiarch cmake-build-firmware-debug/firmware.elf`

`gdb-multiarch -x gdbinit cmake-build-firmware-debug/firmware.elf`

`gdbinit` does: target extended-remote :3333, monitor reset halt, load, break main.
Useful: `continue`, `next`, `step`, `bt`, `info registers`, `monitor reset halt`, `quit`.

## Flash only (no GDB, one terminal)

    openocd -f board/st_nucleo_f4.cfg -c "program cmake-build-firmware-debug/firmware.elf verify reset exit"

## Pitfalls

- Only ONE program may use the ST-Link at a time: do not run the console
  OpenOCD while CLion is debugging (and the other way around).
  Check leftovers with `pgrep -a openocd`, stop with `pkill openocd`.
- CLion's OpenOCD run configuration has Download = Never: flash before debugging.
- Debug builds only (-g): use the `cmake-build-firmware-debug` ELF, not `MinSizeRel`.
- ARM needs `gdb-multiarch`; plain `gdb` is x86 and fails with
  "Truncated register 16 in remote 'g' packet".

# Fault analysis (HardFault, BusFault, UsageFault, MemManage)

The handlers in `main.c` (`HardFault_Handler` and friends) pick the right stack,
call `hardfault_c`, which calls `fault_capture()` (drivers/fault) and then loops
forever. Nothing to decode by hand: stop the core and print two variables.

## Recipe

1. Run (`continue`), wait a second, stop with Ctrl+C. `$pc` is inside `hardfault_c`.
2. Print:

        p/x error_frame
        p/x error_frame_status
        p error_frame_status.err_handler        (no /x: prints the name)
        p fault_cause(error_frame_status.cfsr, error_frame_status.hfsr)

   The last one needs a core that can run a call; if GDB refuses, decode by hand
   with the lists below.
3. Where did it happen:

        info line *0x<pc>
        list *0x<pc>
        bt                       (often useless after a fault, use lr below)
        arm-none-eabi-addr2line -f -e cmake-build-firmware-debug/firmware.elf 0x<pc> 0x<lr>

   Use the address WITHOUT the Thumb bit (even number) for `lr`, or `lr - 2`.

## What `error_frame` holds

The 8 words the core pushed before the handler ran:

    r0 r1 r2 r3 r12 lr pc xpsr

- `pc`   the instruction that faulted (see the PC rule below).
- `lr`   return address of the function that was running: who called it.
- `r0-r3` the arguments / scratch registers at that moment. For a bad load or a
  divide, the operands are here (the address in r3, the divisor in r3, ...).
- `xpsr` bit 24 = Thumb (always 1), low 9 bits = exception number of the code
  that was interrupted (0 = thread mode), bit 9 = the core inserted a padding
  word to align the stack to 8 bytes.

## The PC rule

- Precise faults (PRECISERR, DIVBYZERO, UNDEFINSTR, DACCVIOL): `pc` IS the
  faulting instruction.
- Faults on a jump (INVSTATE, INVPC, IBUSERR, IACCVIOL): `pc` is the DESTINATION.
  The call site is in `lr` (and in `xpsr` bit 24 = 0 for INVSTATE).
- IMPRECISERR (a buffered write): `pc` is some instruction AFTER the real one.
  Do not trust it; turn the write buffer off while debugging
  (`SCnSCB->ACTLR |= SCnSCB_ACTLR_DISDEFWBUF_Msk`) to make it precise.

## Status registers (SCB, base 0xE000ED00)

    CFSR   0xE000ED28   bits 7:0 MemManage, 15:8 BusFault, 31:16 UsageFault
    HFSR   0xE000ED2C   bit 30 FORCED, bit 1 VECTTBL
    MMFAR  0xE000ED34   valid only if CFSR.MMARVALID (bit 7)
    BFAR   0xE000ED38   valid only if CFSR.BFARVALID (bit 15)
    ICSR   0xE000ED04   low 9 bits = active exception: 3 Hard, 4 MemManage,
                        5 Bus, 6 Usage

CFSR bits we use (as CFSR bit numbers):

    0 IACCVIOL   1 DACCVIOL   7 MMARVALID
    8 IBUSERR    9 PRECISERR  10 IMPRECISERR  15 BFARVALID
    16 UNDEFINSTR  17 INVSTATE  18 INVPC  19 NOCP  24 UNALIGNED  25 DIVBYZERO

- BFAR / MMFAR hold junk when the valid bit is clear (we saw the address of the
  register itself, 0xE000ED38). `fault_capture` ignores them in that case.
- HFSR.FORCED = the fault was escalated because its own handler was not enabled.
  We enable all three in `main()` (`SCB->SHCSR`), so FORCED stays 0.

## Values measured on the board (the deliberate faults in main.c)

    fault_bus()     read of 0x30000000   cfsr 0x8200      bfar 0x30000000   Bus (5)
    fault_div0()    10 / 0               cfsr 0x02000000   operands in r2/r3 Usage (6)
    fault_undef()   udf #255             cfsr 0x00010000                     Usage (6)
    fault_state()   blx to even address  cfsr 0x00020000   pc = target,      Usage (6)
                                                           xpsr 0x60000000

With the handlers disabled, every one of them arrives as HardFault with
hfsr = 0x40000000 (FORCED) and the same CFSR.

DIV_0_TRP is off after reset: `SCB->CCR |= SCB_CCR_DIV_0_TRP_Msk` first, or the
division just returns 0. Unaligned word loads are fine on the M4 unless
`SCB_CCR_UNALIGN_TRP_Msk` is set.

## Without our handler (vector points to Default_Handler)

The core is stuck in the `for(;;)` of `Default_Handler`. The frame is still on
the stack, but at -O0 the handler has done `push {r7}`, so `$sp` is 4 bytes
BELOW the frame:

    x/9wx $sp          first word = saved r7, then r0 r1 r2 r3 r12 lr pc xpsr
    x/4wx 0xE000ED28   CFSR HFSR DFSR MMFAR
    x/wx  0xE000ED38   BFAR

(`DFSR` = 0x9 just means "halted by the debugger, vector catch".)

## Pitfalls

- A handler has to be spelled exactly like the weak alias in `startup.c`
  (`HardFault_Handler`). A typo compiles, links, and the fault lands in
  `Default_Handler`: check with `arm-none-eabi-nm firmware.elf | grep -i fault`.
- `-nostdlib`: no `memcpy`. Copy loops are protected by
  `-fno-tree-loop-distribute-patterns`, which stops GCC from turning them into
  a `memcpy` call.
- Do not call library code from a fault handler; it runs when things are
  already broken. `fault_capture` only copies words and picks string literals.
