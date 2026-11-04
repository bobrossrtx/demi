# Frame-based locals — findings from the attempted implementation (2026-11-04)

## What was attempted
Replaced the register-window local model (49 locals max in VM registers
R8-R15/R22-R30/R102-133) with stack-frame locals: prologue PUSH R5/MOV R5,R4/
SUB R4,FRAME_SIZE; locals at [R4+off]; epilogue ADD R4/POP R5/RET.

## Why it was reverted
1. The VM's SP auto-scales with memory (up to 4GB); the frame SUB/ADD on the
   32-bit SP wraps/interacts with the dynamic memory sizing — hello.dem
   printed "Hello" ~20x then "Stack underflow" on POP.
2. STACK_LIMIT/stack-overflow detection (stack_limit_=64) rejects frames
   allocated in unexpected SP ranges.
3. Root cause of the original -407 corruption was NOT only the register
   window: get_address_size() returning 8 in x64 mode made the VM's
   LOAD/STORE read 8-byte addresses while both assemblers encode 4-byte.
   That fix (get_address_size() -> 4) is committed separately and is the
   real repair for the -407 class of bugs.

## Correct design for the future (when revisiting)
- get_address_size() must stay 4 (committed).
- The frame model needs: (a) SP-aware frame arithmetic that respects the
  dynamic memory size, (b) a decision on STACK_LIMIT interaction, (c) the
  load/store byte-composition accessors (the fixed-scratch R0-R3 version
  worked — see git history 7abd6be..d845cb9 window).
- The LOADR/STORER-based dword compose (4 byte-ops per access) is correct
  but ~10 instructions per access; acceptable for correctness-first.
- Recursion safety REQUIRES per-invocation frames (static slots broke
  fib). The register window works for flat code; recursion needs the frame.

## State after revert
- Register-window model restored (49 locals max, no recursion support for
  locals — recursive calls clobber caller locals).
- All suites green: 49/49 x64 examples, 5/5 Demi VM+native, 403/403 unit,
  544/560 in-assembly, 21+R8-R15 assembler.
