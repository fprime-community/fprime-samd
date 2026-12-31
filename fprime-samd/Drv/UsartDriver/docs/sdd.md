# Samd21::UsartDriver

## 1. Introduction

The `Samd21::UsartDriver` component provides a hardware driver for the SAMD21 SERCOM peripheral configured in USART (Universal Synchronous and Asynchronous Receiver Transmitter) mode. This passive component uses a custom `AsyncNonQueuedByteStreamDriver` interface inspired by F´'s `Drv.ByteStreamDriver` pattern but adapted for baremetal deployments with DMA-accelerated transmission and reception.

The driver uses a dual-buffer circular receive strategy with DMA channels for both TX and RX operations. Transmission is queue-based with asynchronous completion callbacks. On receive, both RX buffers are queued into the DMA circular chain during `start()` and remain there for the lifetime of the driver — they are never popped off the chain. Instead, the driver extracts data in-place from the buffer the DMA is actively filling, tracking a per-buffer offset so that both full buffers (DMA completion) and partial buffers (in-progress receive) can be drained downstream without disturbing the DMA. The component is cycled via the `activeIn` port (typically connected to a `Svc::PassiveCycler` component) to deliver DMA completions and the `schedIn` port (typically connected to a rate group) to poll the in-progress RX transfer for newly received bytes while RX is idle.

**Design Note:** This driver does NOT implement the standard F´ `Drv.ByteStreamDriver` interface. The custom `AsyncNonQueuedByteStreamDriver` interface is required because the standard interface assumes either an active component with a queue or a purely synchronous passive component. This driver needs neither — it's passive (no thread) but handles asynchronous DMA completions via ISR-to-main-loop signaling. The topology must use baremetal-aware components (e.g., `Samd21.Framer`) that understand this custom interface rather than standard F´ components expecting `Drv.ByteStreamDriver`.

## 2. Requirements

| Name            | Description                                                                                                                                                                                                                                                                                   | Validation                |
| --------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------- |
| SAMD21-UART-001 | The UsartDriver shall configure SERCOM peripherals for USART operation with configurable baud rates (9600-921600), data formats (5-9 bits), parity (none/even/odd), stop bits (1 or 2), bit ordering (MSB/LSB-first), communication modes (async/sync), and clock sources (internal/external) | Unit Test, Hardware Test |
| SAMD21-UART-002 | The UsartDriver shall use DMA for both transmission and reception                                                                                                                                                                                                                             | Unit Test, Hardware Test |
| SAMD21-UART-003 | The UsartDriver shall implement double-buffering for continuous RX                                                                                                                                                                                                                            | Unit Test, Hardware Test |
| SAMD21-UART-004 | The UsartDriver shall poll the in-progress RX transfer on rate group ticks while RX is idle to extract partial RX frames                                                                                                                                                                      | Unit Test, Hardware Test |
| SAMD21-UART-005 | The UsartDriver shall queue TX requests with asynchronous completion                                                                                                                                                                                                                          | Unit Test, Hardware Test |
| SAMD21-UART-006 | The UsartDriver shall provide synchronous blocking transmission for early boot diagnostics                                                                                                                                                                                                    | Unit Test, Hardware Test |
| SAMD21-UART-007 | The UsartDriver shall continue operating when RX data arrives faster than it is drained, discarding unread data and counting it in telemetry                                                                                                                                                  | Unit Test                |
| SAMD21-UART-008 | The UsartDriver shall take its two RX buffers, of a per-instance size given to `configure()`, from a caller-supplied `Fw::MemAllocator`, shall assert if the allocator cannot supply them, and shall return them on `cleanup()`; its TX queue shall hold `USART_TX_BUFFER_N` entries | Inspection               |
| SAMD21-UART-009 | The UsartDriver shall sustain continuous RX and TX at 115200 baud through the F´ uplink/downlink path without data loss                                                                                                                                                                        | Hardware Test            |

## 3. Design

### 3.1 Component Diagram

`Samd21::UsartDriver` is a passive component that uses a custom `AsyncNonQueuedByteStreamDriver` interface defined in the same FPP file. This interface is based on the F´ `Drv.ByteStreamDriver` pattern but is specifically designed for baremetal deployments using passive cycling and DMA. Unlike the standard `Drv.ByteStreamDriver`, this component requires explicit wiring to a `PassiveCycler` (via `activeIn`) to function, and is recommended to be wired to a rate group (via `schedIn`) to extract partial RX frames.

![UsartDriver block diagram](UsartDriver.svg)

### 3.2 Ports

| Kind         | Name             | Port Type              | Usage                                                                                                     |
| ------------ | ---------------- | ---------------------- | --------------------------------------------------------------------------------------------------------- |
| `sync input` | `send`           | `Fw.BufferSend`        | Send data buffer out the UART (queued for DMA transmission)                                               |
| `sync input` | `sendSync`       | `Drv.ByteStreamSend`   | Synchronously transmit data (blocks until complete, no DMA)                                               |
| `sync input` | `recvReturnIn`   | `Fw.BufferSend`        | Return ownership of a received buffer view (no-op; buffers stay in the DMA chain)                         |
| `sync input` | `dmaReplyIn[2]`  | `Dma.TransactionReply` | DMA completion signals from DMAC (called in ISR context)                                                  |
| `sync input` | `schedIn`        | `Svc.Sched`            | **RECOMMENDED:** Rate group handler that polls the in-progress RX transfer (should connect to rate group) |
| `sync input` | `activeIn`       | `Svc.ActiveSched`      | **REQUIRED:** Delivers DMA completions (must connect to PassiveCycler); returns true when work was done   |
| `output`     | `ready`          | `Drv.ByteStreamReady`  | Signals driver is ready to send/receive data                                                              |
| `output`     | `recv`           | `Drv.ByteStreamData`   | Outputs received data to downstream consumers                                                             |
| `output`     | `sendReturnOut`  | `Drv.ByteStreamData`   | Returns ownership of sent buffer with completion status                                                   |
| `output`     | `dmaQueueOut[2]` | `Dma.Transaction`      | Sends DMA transaction requests to DMAC driver                                                             |
| `output`     | `dmaRxCircular`  | `Fw.Signal`            | Configures RX DMA channel for circular mode                                                               |
| `output`     | `dmaRxRead`      | `Dma.ReadWriteback`    | Reads the active RX transfer's remaining byte count in place (no descriptor pop)                          |
| `time get`   | `timeCaller`     | `Fw.Time`              | Timestamp source for telemetry                                                                            |
| `telemetry`  | `tlmOut`         | `Fw.Tlm`               | Telemetry output                                                                                          |

#### 3.2.1 activeIn and schedIn Port Pattern

The driver uses two cyclic inputs — `activeIn` is required for the driver to function; `schedIn` is recommended for partial RX frame extraction:

**activeIn (PassiveCycler) — required:**
- Compares the completion counts kept by the DMA ISRs against what it has already delivered
- Returns completed TX buffers to the sender and forwards received RX bytes downstream
- Must be driven by `Svc::PassiveCycler` from the main loop
- Without this connection, all TX/RX operations will hang

**schedIn (Rate Group) — recommended:**
- Checks the SERCOM RX overflow flag (`STATUS.BUFOVF`) and counts it
- While RX is idle, reads the fill level of the in-progress RX transfer via `dmaRxRead_out()` for `activeIn` to drain (see §3.6)
- Writes the telemetry channels
- The rate group frequency directly sets the partial-frame extraction latency and granularity
- Typically connected to a 1Hz-8Hz rate group
- Without this connection, driver can only receive full buffers

This pattern separates interrupt handling (an ISR that only increments a counter) from delivery (full F´ port invocations), keeping ISR latency low while maintaining clean component boundaries.

#### 3.2.2 Why Sync Ports?

The `send` and `recvReturnIn` ports are `sync` (not `guarded`) because this is a baremetal deployment with no RTOS — there are no concurrent threads, only ISR context and main context. All port invocations happen in the main context (via `activeIn_handler` or external callers). The ISR completion counters already provide ISR-to-main-context decoupling. Mutex protection (`guarded`) would add unnecessary overhead with no concurrency benefit.

### 3.3 Hardware Configuration

The driver configures SAMD21 SERCOM peripherals (SERCOM0-5, device-dependent) with the following features:

| Feature           | Configuration                                                       |
| ----------------- | ------------------------------------------------------------------- |
| Clock Source      | Internal (GCLK0 @ 48MHz) or External                                |
| Communication     | Asynchronous (standard UART) or Synchronous                         |
| Baud Rate         | 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600           |
| Data Bits         | 5, 6, 7, 8, or 9 bits                                               |
| Parity            | None, Even, or Odd                                                  |
| Stop Bits         | 1 or 2                                                              |
| Bit Order         | MSB-first (non-standard) or LSB-first (standard)                    |
| Pin Configuration | Configurable RX (PAD0-3) and TX (PAD0/2 with optional flow control) |
| DMA Channels      | 2 channels (one for TX, one for RX)                                 |
| RX Buffer         | Double-buffered circular mode for continuous reception              |

### 3.4 Public Interface

```cpp
enum class ClockMode : U8 {
    EXTERNAL = 0x0,  // External clock on XCK pin
    INTERNAL = 0x1,  // Internal clock (48MHz GCLK0)
};

enum class CommunicationMode : U8 {
    ASYNC = 0x0,  // Asynchronous mode (standard UART)
    SYNC = 0x1,   // Synchronous mode (clock on XCK pin)
};

enum class RxPinOut : U8 {
    PAD0 = 0, PAD1 = 1, PAD2 = 2, PAD3 = 3,
};

enum class TxPinOut : U8 {
    PAD0 = 0,                    // TX on PAD[0], XCK on PAD[1]
    PAD2_XCK_PAD3 = 1,           // TX on PAD[2], XCK on PAD[3]
    PAD0_RTS_PAD2_CTS_PAD3 = 2,  // TX on PAD[0], RTS on PAD[2], CTS on PAD[3]
};

enum class DataOrder : U8 {
    MSB_FIRST = 0x0,  // MSB transmitted first (non-standard)
    LSB_FIRST = 0x1,  // LSB transmitted first (standard)
};

enum class Parity : U8 {
    NONE, EVEN, ODD,
};

enum class StopBits : U8 {
    ONE = 0x0, TWO = 0x1,
};

enum class DataBits : U8 {
    BITS_8 = 0x0, BITS_9 = 0x1,
    BITS_5 = 0x5, BITS_6 = 0x6, BITS_7 = 0x7,
};

enum class BaudRate : U32 {
    BAUD_9600 = 9600,     BAUD_19200 = 19200,
    BAUD_38400 = 38400,   BAUD_57600 = 57600,
    BAUD_115200 = 115200, BAUD_230400 = 230400,
    BAUD_460800 = 460800, BAUD_921600 = 921600,
};

void configure(SercomKind sercom,
               RxPinOut rx,
               TxPinOut tx,
               ClockMode clock,
               CommunicationMode mode,
               BaudRate baud_rate,
               DataOrder data_order,
               DataBits data_bits,
               StopBits stop_bits,
               Parity parity,
               FwEnumStoreType allocationId,
               Fw::MemAllocator& allocator,
               U16 rxBufferSize);

void start();

void cleanup();

static constexpr FwSizeType rxMemorySize(U16 bufferSize);  // 2 * bufferSize
```

Initialization is split into two calls:

- `configure()` programs and enables the SERCOM and takes `rxMemorySize(rxBufferSize)` bytes from `allocator` for the two RX buffers (A is the first `rxBufferSize` bytes, B the next). It asserts if `rxBufferSize` is 0 or the allocator cannot supply the whole request. It makes **no port calls**, so it may be called before `init()` and `connectComponents()`. After it returns, `sendSync` is usable. A deployment can call it early so the fatal path (`sendSync`) works while the rest of the topology is still being set up.
- `start()` queues the RX buffers to the DMA, sets circular mode, and invokes `ready`. It calls output ports, so it must run after `init()` and `connectComponents()`. Call it from the `startTasks` phase. With `FW_DIRECT_PORT_CALLS`, the output port target is chosen by the instance ID set in `init()`. A port call made before `init()` goes to the wrong instance when the deployment has more than one `UsartDriver`.

`schedIn` does nothing until `start()` has run, because it reads the RX DMA channel that `start()` fills.

`cleanup()` returns the RX buffers to the allocator. Call it only once RX DMA has stopped (the `tearDownComponents` phase, or a unit test). It is a no-op if `configure()` was never called.

### 3.5 Transmission Architecture

The driver implements two transmission modes:

**Asynchronous Transmission (DMA-based):**
- FIFO queue holds up to `USART_TX_BUFFER_N` pending TX buffers (default: 2)
- When `send_handler()` is called, buffer is enqueued and DMA transaction is submitted
- If queue is full, `SEND_RETRY` status is returned immediately
- Each DMA completion increments a TX completion count in the ISR
- `activeIn_handler()` returns one buffer per completion, in submission order, via `sendReturnOut_out()` with `OP_OK`

**Synchronous Transmission (Blocking):**
- Invoked via `sendSync_handler()` for early boot diagnostics
- Blocks the calling context until all bytes are transmitted
- Polls USART DATA register directly without DMA
- Returns immediately with `OP_OK` status (no async callback)
- Not recommended for production telemetry (use async `send` instead)

### 3.6 Reception Architecture

The driver implements a double-buffered circular receive strategy with per-tick polling. The two RX buffers are queued into the DMA circular chain once during `start()` and are **never popped off the chain**. Rather than handing DMA descriptors to downstream consumers, the driver reads data out of the buffer the DMA is currently filling and forwards views into it, so the DMA continues receiving uninterrupted.

**RX Double-Buffer Operation:**
- Two equal-size buffers (A and B) statically allocated within the component
- Both buffers queued to DMA in circular mode during `start()` and left in the chain permanently
- `m_active_rx` tracks which buffer (A or B) holds the oldest undelivered data
- `m_active_processed` tracks how many bytes of that buffer have already been forwarded downstream
- When the DMA fills a buffer completely, the remainder (from `m_active_processed` to the end) is forwarded downstream, then `m_active_rx` flips to the other buffer and `m_active_processed` resets to 0. The DMA has already advanced to the other buffer via the circular chain.

**Completion counting:** the RX DMA ISR only increments `m_rx_done_count`; `activeIn` counts the buffers it has retired in `m_rx_consumed_count`. Buffer number *N* is filled while `m_rx_done_count == N` and lives in buffer `N % 2`, so the difference (the lag) says exactly where the driver is relative to the DMA:

| Lag | Meaning | `activeIn` action |
| --- | ------- | ----------------- |
| 0   | The DMA is filling the active buffer | Forward any partial read |
| 1   | The active buffer is complete; the DMA is filling the other one | Forward the remainder, flip |
| > 1 | The DMA has wrapped back into the active buffer and overwritten undelivered bytes | Drop the `lag - 1` lost buffers, count them in `rxOverruns`, then handle as lag 1 |

A counter cannot overflow however far the main loop falls behind. This replaced an earlier signal queue whose overflow asserted when RX arrived faster than the cycler drained it.

**Per-Tick RX Polling (partial reads):**
- On a `schedIn` tick with RX idle, the DMA's remaining beat count is read via `dmaRxRead_out()` without modifying the descriptor, giving the fill level `rxBufferSize - btcnt`
- The fill level is recorded together with the completion count it was read under (both inside a critical section), and only if it shows something new
- `activeIn` applies a partial read only to the buffer it was taken for. It applies a partial for the active buffer before that buffer's completion, and one for the next buffer after it. A partial for a buffer that has since been retired or dropped is discarded.
- A fill level at or below what was already forwarded is ignored. This covers a read that races a completion: the DMA has moved to the next buffer (low fill level) while its completion interrupt is still pending (count names the old buffer).

**High-RX watchdog:** reading the in-progress transfer suspends the RX DMA channel briefly (`DmaChannel::readWriteback`). While bytes are streaming in, that suspension risks a SERCOM `BUFOVF` drop, since the SERCOM RX buffer is only two characters deep. So `schedIn` skips the partial read on any tick where a buffer completed since the previous tick. Full buffers are delivered by their completion regardless, so nothing is lost by skipping. A partial read only matters once RX goes idle, to extract a tail shorter than a buffer, and it happens on the first idle tick.

**Buffer Return:**
- Because RX buffers are never removed from the DMA chain, `recvReturnIn_handler()` is a no-op — downstream consumers borrow a view into a live DMA buffer and simply return ownership when done. Overrun is detected from the completion count rather than on return.

This mechanism allows extraction of short messages without waiting for a full buffer, while keeping both RX buffers continuously available to the DMA.

### 3.7 ISR Safety

The TX and RX DMA reply handlers run in ISR context. They only validate the reply and increment their completion count, so no F´ port call ever happens in ISR context. Each count has a single writer (its ISR); the main context only reads it, so no critical section is needed apart from the partial read, which must pair a fill level with a completion count.

DMA bus errors are treated as fatal. A bus error is raised by the DMAC only when the channel is handed an invalid source/destination address — a programming error that cannot occur with correctly configured descriptors. The TX/RX DMA reply ISRs therefore assert immediately (`FW_ASSERT(false, m_sercom)`) on a `BUS_ERROR` status rather than attempting to recover the channel.

The ISR asserts would only fire on a programming error, never on rate or line conditions: a completion without a queued send, or an RX completion that reports remaining bytes.

### 3.8 Telemetry

All channels are cumulative counters written on every `schedIn` tick.

| Channel       | Meaning |
| ------------- | ------- |
| `rxOverflows` | SERCOM hardware RX overflows (`STATUS.BUFOVF`): bytes the peripheral dropped because the RX DMA did not service it within two character times |
| `rxOverruns`  | Whole RX buffers the DMA refilled before the driver drained them (`activeIn` not cycled fast enough for the RX rate) |
| `rxBytes`     | Bytes forwarded downstream on `recv` |
| `txBytes`     | Bytes accepted for transmission on `send` |

### 3.9 Sequence Diagrams

TX:

```mermaid
sequenceDiagram
    participant P as Producer (Framer)
    participant U as UsartDriver
    participant D as DmaDriver
    participant C as PassiveCycler
    P->>U: send(buffer)
    U->>D: dmaQueueOut[TX] (buffer -> DATA)
    D-->>U: dmaReplyIn[TX] (ISR): count TX completion
    C->>U: activeIn
    U->>P: sendReturnOut(buffer, OP_OK)
```

RX, with a partial read during idle and a completion:

```mermaid
sequenceDiagram
    participant D as DmaDriver
    participant U as UsartDriver
    participant R as Rate group
    participant C as PassiveCycler
    participant F as Consumer (FrameAccumulator)
    R->>U: schedIn (RX idle)
    U->>D: dmaRxRead (fill level of active buffer)
    Note over U: record (fill level, completion count)
    C->>U: activeIn
    U->>F: recv(new bytes of active buffer)
    D-->>U: dmaReplyIn[RX] (ISR): count RX completion
    R->>U: schedIn (completion since last tick: skip read)
    C->>U: activeIn
    U->>F: recv(remainder of active buffer)
    Note over U: flip active buffer
```

## 4. Usage

### 4.1 Configuration

The driver supports compile-time configuration via [`fprime-samd/config/UsartDriverConfig.hpp`](../../config/UsartDriverConfig.hpp):

```cpp
namespace Samd21 {
enum UsartDriverConfig {
    //! Length of the TX job queue
    USART_TX_BUFFER_N = 2,
};
}
```

**Configuration Notes:**
- `USART_TX_BUFFER_N`: Increasing this allows more TX requests to be queued simultaneously, reducing `SEND_RETRY` occurrences under high TX load. It only helps if the senders can have more than this many buffers in flight at once. Default is 2.
- **RX buffer size** is set per instance by the `rxBufferSize` argument to `configure()`, so instances can differ. Each instance takes `rxMemorySize(rxBufferSize)` = `2 * rxBufferSize` bytes from its allocator. On SAMD21 with 16KB RAM this is a significant allocation, so size each instance for its link. A buffer must be drained before the DMA laps it: at a given baud rate a smaller buffer tolerates a shorter main-loop stall before `rxOverruns` counts a loss (§3.6).

### 4.2 Error Handling

**RX faster than the driver drains it:** not an error condition. Lost buffers are dropped and counted in `rxOverruns`, and reception continues (§3.6). Hardware drops are counted in `rxOverflows`.

**DMA Bus Errors (TX and RX):**
A DMA `BUS_ERROR` is only raised when the DMAC is given an invalid source or destination address. For this driver the descriptors are built from statically allocated buffers and the SERCOM `DATA` register, so a bus error indicates a programming error rather than a recoverable runtime condition. Both the TX and RX DMA reply ISRs therefore assert immediately (`FW_ASSERT(false, m_sercom)`) when a `BUS_ERROR` status is received. There is no attempt to flush the TX queue or reset the RX channel — the failure is treated as fatal.

### 4.3 Initialization

**IMPORTANT:** GPIO pin muxing must be configured BEFORE calling `configure()`. Use `Samd21::PinMux::configure()` to assign GPIO pins to the SERCOM peripheral function.

#### 4.3.1 Standard Async UART (115200 8N1, LSB-first)

```cpp
// Configure GPIO pins for SERCOM0
Samd21::PinMux::configure(PINMUX_PA22C_SERCOM0_PAD0);  // PA22 -> SERCOM0 PAD[0] (TX)
Samd21::PinMux::configure(PINMUX_PA23C_SERCOM0_PAD3);  // PA23 -> SERCOM0 PAD[3] (RX)

usartDriver.configure(
    SercomKind::SERCOM_0,
    UsartDriver::RxPinOut::PAD3,    // RX on PAD3
    UsartDriver::TxPinOut::PAD0,    // TX on PAD0
    UsartDriver::ClockMode::INTERNAL,
    UsartDriver::CommunicationMode::ASYNC,
    UsartDriver::BaudRate::BAUD_115200,
    UsartDriver::DataOrder::LSB_FIRST,  // Standard
    UsartDriver::DataBits::BITS_8,
    UsartDriver::StopBits::ONE,
    UsartDriver::Parity::NONE,
    0,                        // allocation id
    usartRxAllocator,         // e.g. Samd21::StaticMallocator<UsartDriver::rxMemorySize(256)>
    256                       // bytes per RX buffer
);
```

**Note on Data Order:**
- `DataOrder::LSB_FIRST` is the **standard** UART bit order used by most devices and should be used for normal operation
- `DataOrder::MSB_FIRST` is **non-standard** and only needed for compatibility with specific hardware that expects MSB-first transmission

Then start the driver from the `startTasks` phase, after the topology is connected:

```fpp
instance usartDriver: Samd21.UsartDriver base id 0xF00 {
    phase Fpp.ToCpp.Phases.configComponents """
    // PinMux + usartDriver.configure(...) as above
    """

    phase Fpp.ToCpp.Phases.startTasks """
    usartDriver.start();
    """

    phase Fpp.ToCpp.Phases.tearDownComponents """
    usartDriver.cleanup();
    """
}
```

**Configuration Steps:**
The `configure()` method performs the following:
1. Validates configuration parameters (called only once)
2. Takes the two RX buffers from the allocator (asserts if it cannot supply them)
3. Enables SERCOM peripheral clock and assigns GCLK0 (48MHz)
4. Builds and writes CTRLA/CTRLB registers (mode, pins, parity, stop bits, data bits)
5. Calculates and writes BAUD register (for internal clock mode)
6. Enables USART peripheral, transmitter, and receiver
7. Initializes the RX state machine

The `start()` method then performs the following:
1. Queues both RX buffers to the RX DMA channel
2. Configures RX DMA for circular mode
3. Enables `schedIn`/`activeIn` processing
4. Signals ready via `ready_out()` port

**Early configuration (fatal reporting):**
`configure()` makes no port calls, so a deployment may call it before `initComponents()` (for example in `setupTopology()`, right after `dmaDriver.configure()`). Then `sendSync` can report an assert raised during the rest of topology setup. In that case, leave `configure()` out of the instance's `configComponents` phase, since it asserts if called twice. `start()` still belongs in `startTasks`.

**Safety Features:**
- All register writes wait for SYNCBUSY to clear
- `configure()` and `start()` can each only be called once (asserted)
- `start()` asserts if `configure()` has not been called
- SERCOM hardware pointer validated

### 4.4 Driving the Component

The UsartDriver requires two cyclic inputs:

**Active Cycling (PassiveCycler):**

```cpp
// Main loop
while (true) {
    passiveCycler.cycle();  // Calls usartDriver.activeIn_handler()
    __WFI();                // Optional: sleep until interrupt
}
```

The `activeIn_handler()` delivers DMA completions, returning buffers and status to producers/consumers.

**Rate Group Cycling:**

```cpp
// Topology connections
rateGroup1Hz.RateGroupMemberOut[0] -> usartDriver.schedIn
```

The `schedIn_handler()` polls the in-progress RX transfer on idle ticks and records a partial read whenever new bytes have arrived.

### 4.5 Topology Connections

```fpp
instance passiveCycler: Svc.PassiveCycler base id 0xD00
instance usartDriver: Samd21.UsartDriver base id 0xF00
instance dmaDriver: Samd21.DmaDriver base id 0xF10
instance rateGroup1Hz: Svc.ActiveRateGroup base id 0xF30

connections UsartComm {
  # REQUIRED: Cycler drives the driver (delivers DMA completions counted by the ISRs)
  passiveCycler.cycleOut -> usartDriver.activeIn

  # RECOMMENDED: Rate group ticks drive per-tick RX polling (detects partial RX frames)
  rateGroup1Hz.RateGroupMemberOut[0] -> usartDriver.schedIn

  # DMA channel connections (TX)
  usartDriver.dmaQueueOut[Samd21.UsartDriver.DmaChannel.TX] -> dmaDriver.sendTransactionIn[0]
  dmaDriver.transactionIsrOut[0] -> usartDriver.dmaReplyIn[Samd21.UsartDriver.DmaChannel.TX]

  # DMA channel connections (RX)
  usartDriver.dmaQueueOut[Samd21.UsartDriver.DmaChannel.RX] -> dmaDriver.sendTransactionIn[1]
  dmaDriver.transactionIsrOut[1] -> usartDriver.dmaReplyIn[Samd21.UsartDriver.DmaChannel.RX]
  usartDriver.dmaRxCircular -> dmaDriver.linkToFrontIn[1]
  usartDriver.dmaRxRead -> dmaDriver.readWritebackIn[1]
}
```

**Wiring Requirements:**
- `activeIn` **must** be connected to a `PassiveCycler` driven by the main loop. Without this connection, TX/RX buffers will never be returned to their owners.
- `schedIn` **should** be connected to a rate group (1Hz-8Hz recommended). Without this connection, the driver can only receive full buffers and will miss short messages.

### 4.6 Tested Configurations

This component has been tested on the following hardware venues with the following tests:

1. In the main F Prime communications pipeline. Here we do two things:
    a. Send telemetry and events at the requested baud-rate
    b. Receive command packets at the requested baud. The ground will spam NO_OP commands at the maximum rate of the UART bus and we will watch for dispatch.

    **This test is the `Fw` column**. It is the rate that we can practically run at before the MCU chokes on too many commands.

2. Loopback mode. Use a component that Tx-es what it Rx-es
    a. The ground will just spam NO_OP commands though it doesn't make a difference

    **This test is the `Loopback` column**

| Board Name               | Chip       | SERCOM    | Config     | Baud   | Data Order | Loopback | Fw  |
| ------------------------ | ---------- | --------- | ---------- | ------ | ---------- | -------- | --- |
| Microchip Curiosity Nano | SAMD21G17A | SERCOM3/0 | Async, 8N1 | 9600   | LSB-first  | Y        | Y   |
| Microchip Curiosity Nano | SAMD21G17A | SERCOM3/0 | Async, 8N1 | 19200  | LSB-first  | Y        | Y   |
| Microchip Curiosity Nano | SAMD21G17A | SERCOM3/0 | Async, 8N1 | 115200 | LSB-first  | Y        | Y   |
| Microchip Curiosity Nano | SAMD21G17A | SERCOM3   | Async, 8N1 | 230400 | LSB-first  | Y        |     |
| Microchip Curiosity Nano | SAMD21G17A | SERCOM3   | Async, 8N1 | 460800 | LSB-first  | Y        |     |
| Microchip Curiosity Nano | SAMD21G17A | SERCOM3   | Async, 8N1 | 921600 | LSB-first  | Y        |     |
| FFB                      | SAMD21J17D | SERCOM4/2 | Async, 8N1 | 115200 | LSB-first  |          | Y   |

## 5. Performance Characteristics

### 5.1 Timing

- **TX Latency**: one DMA descriptor setup in `send_handler()` + DMA transfer time; the buffer is returned on the first `activeIn` after the transfer completes
- **RX Latency**: full buffers on the first `activeIn` after completion; a shorter tail up to one rate group period after RX goes idle (the first idle `schedIn` tick)
- **ISR Duration**: reply validation and one counter increment, no port calls. Not measured on hardware.

### 5.2 Memory Usage

- **Static per instance** (SAMD21-UART-008):
  - Component state: ~70 bytes (counters, RX state, RX buffer pointers, allocator reference, flags)
  - TX queue: `USART_TX_BUFFER_N * sizeof(ThinBuffer)` (8 bytes each)
- **From the allocator per instance**: `2 * rxBufferSize` bytes of RX buffers, taken once in `configure()`. With `Samd21::StaticMallocator` this is static memory in the deployment, plus the allocator's own bookkeeping.
- **Heap**: none, unless the deployment passes a heap-backed allocator
- **Stack**: Minimal (< 100 bytes worst-case for handler call chains)

### 5.3 Limitations

- Maximum TX queue depth: `USART_TX_BUFFER_N` (configurable, default = 2)
- RX buffer overrun occurs if `activeIn` is not cycled fast enough to drain the active buffer before the DMA laps back around the circular chain and overwrites unread bytes. The driver detects this, drops the lost buffers and counts them in `rxOverruns` (§3.6). Because downstream consumers borrow a view into a live DMA buffer, they must also consume the data before the DMA laps it.
- Sustained throughput on the F´ path is verified at 115200 baud (SAMD21-UART-009). Loopback is verified to 921600 baud.
- Partial RX frame extraction resolution limited by rate group frequency (e.g., 125ms at 8Hz)
- Component configuration is one-time only (no runtime reconfiguration)
