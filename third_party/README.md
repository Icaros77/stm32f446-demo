# third_party

Vendored, unmodified, pruned to what the STM32F446RE needs. No .git inside (this
project is not a git repo yet); the exact upstream commits are recorded here.

- cmsis-device-f4  https://github.com/STMicroelectronics/cmsis-device-f4  tag v2.6.12
  commit 8c79dcf2f1d866d139a5d66240083ae6194b6dd1
  kept: Include/{stm32f446xx.h,stm32f4xx.h,system_stm32f4xx.h}, Source/Templates (system file, gcc startup + linker)
- cmsis_core       https://github.com/STMicroelectronics/cmsis_core        tag v5.9.0_20250520
  commit b7487de1303e2eb77c402432e368691e9dcfb5f0
  kept: Include/ (core_cm4.h, cmsis_gcc.h, ...)

Licenses: Apache-2.0 (see LICENSE.md in each folder).
