# Samd21::Seq

A component for dispatching a static command list on a schedule.

## 1. Introduction

`Seq` runs pre-built command sequences stored in
flash. Sequences are compiled at build time from `.seq` files into byte blobs
— there's no filesystem or spare RAM to hold an uplinked sequence, so
everything is static and selected by name (`Samd21.SeqNames`).

The component walks the blob, dispatches one command at a time to a command
dispatcher, and waits for its response before dispatching the next. Blocking
delays are just commands (`WAIT_TICKS`, `WAIT_UNTIL`) inside the sequence
itself.

## 2. Requirements

| Name         | Description                                                                 | Validation |
| ------------ | --------------------------------------------------------------------------- | ---------- |
| SAMD21-SEQ-001 | Dispatch the commands of a named sequence in order, one at a time.          | Unit Test  |
| SAMD21-SEQ-002 | Advance only after the in-flight command's response is `OK`.                | Unit Test  |
| SAMD21-SEQ-003 | Abort the rest of the sequence when a command fails (default behavior).     | Unit Test  |
| SAMD21-SEQ-004 | `RUN` pends a sequence; it starts once the component is idle.               | Unit Test  |
| SAMD21-SEQ-005 | `RUN_ON_ERROR` arms a one-shot recovery sequence run on failure.            | Unit Test  |
| SAMD21-SEQ-006 | `WAIT_TICKS` / `WAIT_UNTIL` block the sequence until their condition holds. | Unit Test  |
| SAMD21-SEQ-007 | `CANCEL` stops execution and resets the program counter to the start.       | Unit Test  |
| SAMD21-SEQ-008 | A malformed record is rejected and ends the sequence.                       | Unit Test  |
| SAMD21-SEQ-009 | `SET_ERROR_BEHAVIOR CONTINUE` makes a failed command advance to the next one instead of aborting; the behavior resets to `ABORT` when a sequence starts. | Unit Test  |

## 3. Design

`Seq` is a passive component driven by two ticks and a state
machine with one command in flight at a time:

- **`activeIn`** starts a pending sequence and dispatches the next command
  once the previous one has responded.
- **`schedIn`** services an active `WAIT_TICKS` / `WAIT_UNTIL` sleep and
  resumes dispatch once it expires.
- A failing command response always emits `CommandFailed`. What happens next
  depends on the error behavior (see [3.1](#31-error-behavior)).

### 3.1 Error Behavior

`SET_ERROR_BEHAVIOR` picks what a failed command does:

| Behavior          | On command failure                                                                   |
| ----------------- | ------------------------------------------------------------------------------------ |
| `ABORT` (default) | Stop the sequence. A `RUN_ON_ERROR` sequence (if armed) is pended and then disarmed.  |
| `CONTINUE`        | Advance to the next command as if it succeeded. `RUN_ON_ERROR` stays armed.           |

The behavior resets to `ABORT` each time a sequence starts. It only applies
to the rest of the sequence that set it, so a sequence can't leave it set for
the next one and every sequence (including recovery sequences) starts out
aborting on failure. Use it inside a sequence to mark a stretch of
best-effort commands:

```
R00:00:00 SamdReference.seq.SET_ERROR_BEHAVIOR CONTINUE
R00:00:00 SamdReference.adc.READ_CHANNEL 0   ; failure tolerated
R00:00:00 SamdReference.seq.SET_ERROR_BEHAVIOR ABORT
R00:00:00 SamdReference.adc.READ_CHANNEL 1   ; failure aborts
```

Sending `SET_ERROR_BEHAVIOR` from ground while a sequence runs changes the
behavior for the rest of that sequence. Sending it while idle has no effect
on the next sequence, because starting a sequence resets it.

`WAIT_TICKS` / `WAIT_UNTIL` are ordinary commands dispatched like any other
record — their handlers just record the wait and reply `OK`, which drives the
component into a sleeping state instead of advancing immediately.

## 4. Sequence Format

A sequence is a flat list of records in a flash-resident byte blob, with no
header/footer:

```
U32  cmdSize     length of the command that follows
U8[] cmd         serialized opcode + arguments
```

repeated to the end of the blob. There are no time tags — timing is expressed
with explicit `WAIT_TICKS` / `WAIT_UNTIL` commands in the sequence.

### 4.1 Writing a `.seq`

Sequences are written using the normal `fprime-seqgen` `.seq` syntax and
built against the deployment's dictionary, so a typo or bad command fails
the build. Time tags in the file are ignored (write `R00:00:00` always);
use `WAIT_TICKS` / `WAIT_UNTIL` for delays:

```
; SENSORS.seq
R00:00:00 SamdReference.seq.RUN_ON_ERROR SENSORS_RECOVER

R00:00:00 SamdReference.adc.READ_CHANNEL 0
R00:00:00 SamdReference.adc.READ_CHANNEL 1

; Loop: re-run this sequence, then wait 7 ticks (8Hz -> 1s cadence)
R00:00:00 SamdReference.seq.RUN SENSORS
R00:00:00 SamdReference.seq.WAIT_TICKS 7
```

### 4.2 Build Pipeline

`.seq` files are compiled by a build autocoder,
`cmake/autocoder/seq.cmake`, registered project-wide via:

```cmake
register_fprime_build_autocoder("autocoder/seq" OFF)
```

It turns each `.seq` passed as an `AUTOCODER_INPUT` into a linkable
`fprime_seq_<NAME>[]` / `_len` symbol pair, compiled directly into the
owning module — no separate library target needed:

1. `fprime-seqgen` assembles the `.seq` against the *owning module's own*
   dictionary into a `.bin`. The dictionary is read from that module's
   `FPRIME_DICTIONARIES` target property, so the `.seq` file must be an
   `AUTOCODER_INPUT` of the topology module itself (the one whose
   `CMakeLists.txt` defines `topology.fpp`/`instances.fpp`), not the
   deployment that links it — a `.seq` attached anywhere else would have no
   dictionary to build against.
2. `tools/seq_to_c.py` strips the seqgen header/footer and each record's
   descriptor + time tag, leaving the `(cmdSize, cmd)` list above, and emits
   a `.c`/`.h` pair.

A deployment's `Top/CMakeLists.txt` lists its `.seq` files alongside
`topology.fpp`:

```cmake
register_fprime_module(
  AUTOCODER_INPUTS
    "${CMAKE_CURRENT_LIST_DIR}/instances.fpp"
    "${CMAKE_CURRENT_LIST_DIR}/topology.fpp"
    "${CMAKE_CURRENT_LIST_DIR}/../seqs/STARTUP.seq"
  SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/TopTopology.cpp"
)
```

The generated `<NAME>.h` lands in the topology module's own binary
directory, so `TopTopology.cpp` includes it module-root-relative, matching
the autocoded topology headers:

```cpp
#include "Breadboard_Curiosity/Top/STARTUP.h"
```

## 5. Commands

| Command        | Arguments                         | Effect                                                                 |
| -------------- | --------------------------------- | ---------------------------------------------------------------------- |
| `RUN`          | `table: SeqNames`                 | Pend `table`; starts once idle.                                        |
| `RUN_ON_ERROR` | `table: SeqNames`                 | Arm `table` to run if the current command fails. Clears pending `RUN`. |
| `CANCEL`       | —                                 | Stop and reset the program counter. Clears pending/armed runs.         |
| `WAIT_TICKS`   | `n: U32`                          | Block for `n` `schedIn` ticks (`n=0` = resume next tick).              |
| `WAIT_UNTIL`   | `timeBase`, `seconds`, `useconds` | Block until the FSW clock reaches this time on this base.              |
| `SET_ERROR_BEHAVIOR` | `behavior: ErrorBehavior`   | `ABORT` or `CONTINUE` on command failure. Resets to `ABORT` when a sequence starts. |

## 6. Ports

![Seq block diagram](Seq.svg)

| Kind         | Name                | Port Type         | Usage                                          |
| ------------ | ------------------- | ----------------- | ---------------------------------------------- |
| `sync input` | `activeIn`          | `Svc.ActiveSched` | Main-context tick: start/dispatch next command |
| `sync input` | `schedIn`           | `Svc.Sched`       | Rate-group tick: service `WAIT_*` sleeps       |
| `output`     | `commandOut`        | `Fw.Com`          | Dispatch a command to a dispatcher             |
| `sync input` | `commandResponseIn` | `Fw.CmdResponse`  | Response to the in-flight command              |

## 7. Usage

### 7.1 Configuring Sequence Names

Override the `Samd21.SeqNames` dictionary enum per deployment:

```fpp
module Samd21 {
    dictionary enum SeqNames : U8 {
        STARTUP
        SENSORS
        SENSORS_RECOVER
    } default STARTUP
}
```

### 7.2 Wiring Up the Component

```fpp
instance seq: Samd21.Seq base id 0xAA40

connections {
  cycler.cycleOut         -> seq.activeIn
  rg8Hz.RateGroupMemberOut -> seq.schedIn

  seq.commandOut          -> cmdDisp.seqCmdBuff[1]
  cmdDisp.seqCmdStatus[1] -> seq.commandResponseIn
}
```

- `activeIn` must be connected or nothing ever dispatches.
- `schedIn` must be connected or `WAIT_*` never wakes.
- `commandOut`/`commandResponseIn` must use the same dispatcher port index.

### 7.3 Loading and Starting Sequences

```cpp
// Indexed by SeqNames
static const Samd21::Seq::Sequence seqs[Samd21::SeqNames::NUM_CONSTANTS] = {
    Samd21::Seq::Sequence(fprime_seq_STARTUP, fprime_seq_STARTUP_len),
    Samd21::Seq::Sequence(fprime_seq_SENSORS, fprime_seq_SENSORS_len),
    Samd21::Seq::Sequence(fprime_seq_SENSORS_RECOVER, fprime_seq_SENSORS_RECOVER_len),
};

seq.configure(seqs);
seq.run(Samd21::SeqNames::STARTUP);  // starts on first activeIn tick
```

`run()` pends a sequence from topology setup (e.g. to auto-start at boot); the
`RUN` command does the same thing from ground.

## 8. Limitations

- Sequence length limited to 64KB (`U16` program counter).
- No telemetry. Execution is observable only via events.

## 9. Tested Configurations

| Platform              | Notes                                      |
| --------------------- | ------------------------------------------- |
| `microchip_curiosity` | Ran a single sequence for smoke testing |
| `ncc`                 | Multiple sequences with a loop background sequence and a fail response sequence. |
