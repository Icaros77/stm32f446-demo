#!/usr/bin/env python3
"""Checks the interrupt vector table of a compiled startup object, slot by slot.

A slot is wrong in a way no compiler sees: a handler in the neighbour's place runs for the
wrong peripheral, and a line past the end of the table fetches its handler from the fill bytes.
This reads the slot numbers from the CMSIS device header (the IRQn of each line, plus 16) and
the relocations of the object (which symbol each slot holds), and checks that:
  * the table is long enough for every interrupt line of the chip;
  * every slot holds Default_Handler or the handler named after its own line;
  * the handlers the project relies on have a real slot.

usage: check_vector_table.py <startup object> <stm32f446xx.h>
"""
import re
import subprocess
import sys

CORE_HANDLERS = {   # slot: the handler symbol the exception is known by (no IRQn for 0, 1 and 3)
    0: "_estack", 1: "Reset_Handler", 3: "HardFault_Handler",
}
CORE_NAMES = {      # the CMSIS name of a core exception -> the handler symbol
    "MemoryManagement": "MemManage_Handler", "BusFault": "BusFault_Handler",
    "UsageFault": "UsageFault_Handler", "SVCall": "SVC_Handler", "DebugMonitor": "DebugMon_Handler",
    "PendSV": "PendSV_Handler", "SysTick": "SysTick_Handler", "NonMaskableInt": "NMI_Handler",
}
REQUIRED = ["SysTick_Handler", "USART2_IRQHandler"] + [
    f"DMA{c}_Stream{s}_IRQHandler" for c in (1, 2) for s in range(8)
]
CORE_SLOTS = 16


def irq_lines(header):
    """{IRQn number: handler symbol} from the IRQn_Type enum of the header."""
    lines = {}
    for name, number in re.findall(r"^\s*(\w+)_IRQn\s*=\s*(-?\d+)", open(header).read(), re.M):
        number = int(number)
        lines[number] = CORE_NAMES[name] if number < 0 else f"{name}_IRQHandler"
    return lines


def slots(obj):
    """{slot: symbol} from the relocations of .isr_vector."""
    out = subprocess.run(["arm-none-eabi-objdump", "-r", "-j", ".isr_vector", obj],
                         capture_output=True, text=True, check=True).stdout
    found = {}
    for offset, symbol in re.findall(r"^([0-9a-f]{8})\s+R_ARM_ABS32\s+(\S+)", out, re.M):
        found[int(offset, 16) // 4] = symbol
    return found


def main():
    obj, header = sys.argv[1], sys.argv[2]
    lines = irq_lines(header)
    table = slots(obj)
    problems = []

    needed = CORE_SLOTS + max(lines) + 1
    if len(table) < needed:
        problems.append(f"{len(table)} slots, {needed} needed to reach the last interrupt line")

    for slot, symbol in sorted(table.items()):
        if slot in CORE_HANDLERS:
            if symbol != CORE_HANDLERS[slot]:
                problems.append(f"slot {slot}: {symbol}, expected {CORE_HANDLERS[slot]}")
        elif symbol != "Default_Handler" and lines.get(slot - CORE_SLOTS) != symbol:
            problems.append(f"slot {slot} (line {slot - CORE_SLOTS}): {symbol}, "
                            f"which belongs to line {next((n for n, s in lines.items() if s == symbol), '?')}")

    held = set(table.values())
    for handler in REQUIRED:
        if handler not in held:
            problems.append(f"{handler} has no slot")

    for problem in problems:
        print("vector table:", problem)
    print(f"vector table: {len(table)} slots, {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
