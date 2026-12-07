# Samd21::TmFramer

Packs downlink packets as CCSDS Space Packets into fixed-length CCSDS TM Transfer Frames and sends
them to the driver from two static buffers.

## 1. Introduction

`TmFramer` is the passive, statically allocated CCSDS downlink framer for SAMD21 deployments. Each
packet it receives becomes one CCSDS Space Packet (CCSDS 133.0-B-2). Space Packets are appended to a
TM Transfer Frame (CCSDS 132.0-B-3) of `ComCfg::TmFrameFixedSize` bytes. A frame is closed and sent
on `drvSendOut` when the next packet would not fit, or on `schedIn`. Any space left in a closed
frame is filled with an idle Space Packet.

Unlike `Svc::Ccsds::TmFramer`, which sends one packet per frame and gets its buffers from a buffer
manager, `TmFramer` packs several packets into one frame and owns its two frame buffers: one is
filled while the driver sends the other.

Packets arrive on one of two ports:

- `comPacketQueueIn` (`Fw.Com`) for telemetry and event packets. It cannot report back, so a packet
  that finds no free buffer is dropped and counted.
- `bufferPacketIn` (`Samd21.PacketQueue`) for packets larger than an `Fw::ComBuffer`, such as file
  downlink packets. It returns `BUSY` instead of dropping, and the caller offers the same packet
  again later.

The frame layout (data field size, virtual channel, fixed header fields) is defined in
`Svc/TmFrameLayout/TmFrameLayout.hpp` and shared with `Samd21::SyncTmFramer`, so both framers send
the same frames.

## 2. Requirements

| Name                | Description                                                                                                                                                                                                                                                                | Validation |
| ------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------- |
| SAMD21-TMFRAMER-001 | TmFramer shall send TM Transfer Frames of `ComCfg::TmFrameFixedSize` bytes carrying `ComCfg::SpacecraftId`, virtual channel `TmFrameLayout::VIRTUAL_CHANNEL_ID`, no Operational Control Field, a First Header Pointer of 0, and a CRC-16 Frame Error Control Field. | Unit Test  |
| SAMD21-TMFRAMER-002 | TmFramer shall send each packet received on `comPacketQueueIn` or `bufferPacketIn` as one unsegmented Space Packet whose APID is the packet's leading `FwPacketDescriptorType`, with the packet bytes unchanged.                                                         | Unit Test  |
| SAMD21-TMFRAMER-003 | TmFramer shall frame the same packet bytes identically whether they arrive on `comPacketQueueIn` or `bufferPacketIn`.                                                                                                                                                     | Unit Test  |
| SAMD21-TMFRAMER-004 | TmFramer shall keep a separate 14-bit Space Packet sequence count for each APID, wrapping mod 16384.                                                                                                                                                                      | Unit Test  |
| SAMD21-TMFRAMER-005 | TmFramer shall put packets received between flushes into the same frame while they fit.                                                                                                                                                                                   | Unit Test  |
| SAMD21-TMFRAMER-006 | TmFramer shall fill the unused part of a frame's data field with one idle Space Packet.                                                                                                                                                                                   | Unit Test  |
| SAMD21-TMFRAMER-007 | TmFramer shall send the active frame before accepting a packet that would overflow its data field or leave a remainder smaller than an idle Space Packet.                                                                                                                  | Unit Test  |
| SAMD21-TMFRAMER-008 | TmFramer shall send the active frame on `drvSendOut` when `schedIn` is invoked, if it holds data and the other buffer is not in flight.                                                                                                                                    | Unit Test  |
| SAMD21-TMFRAMER-009 | TmFramer shall not write to a buffer sent on `drvSendOut` until that buffer is returned on `drvReturnIn`.                                                                                                                                                                 | Unit Test  |
| SAMD21-TMFRAMER-010 | TmFramer shall drop a `comPacketQueueIn` packet that finds both buffers in flight and count it in the `DroppedPackets` channel.                                                                                                                                           | Unit Test  |
| SAMD21-TMFRAMER-011 | TmFramer shall return `BUSY` for a `bufferPacketIn` packet that finds both buffers in flight, without copying it, using a sequence count, or counting it as dropped, and shall accept the same packet once a buffer is returned.                                          | Unit Test  |
| SAMD21-TMFRAMER-012 | TmFramer shall assert on a `bufferPacketIn` packet that cannot go in a frame by itself (`TmFrameLayout::fitsInOneFrame()` false).                                                                                                                                        | Unit Test  |
| SAMD21-TMFRAMER-013 | TmFramer shall send packets from an APID beyond `MAX_TRACKED_APIDS` with sequence count 0, without asserting, and count each in the `ApidOverflowCount` channel.                                                                                                         | Unit Test  |
| SAMD21-TMFRAMER-014 | TmFramer shall increment the Master and Virtual Channel Frame Counts once per frame, wrapping mod 256.                                                                                                                                                                    | Unit Test  |
| SAMD21-TMFRAMER-015 | TmFramer shall assert when a buffer it did not send is returned on `drvReturnIn`.                                                                                                                                                                                         | Unit Test  |
| SAMD21-TMFRAMER-016 | TmFramer shall not send on `drvSendOut` before `drvConnected` is invoked. Before then, a packet that does not fit in the active frame shall be dropped and counted (`comPacketQueueIn`) or refused with `BUSY` (`bufferPacketIn`), without asserting.                   | Unit Test  |
| SAMD21-TMFRAMER-017 | TmFramer shall drop a `comPacketQueueIn` packet shorter than `FwPacketDescriptorType` and count it in the `DroppedPackets` channel, without asserting.                                                                                                                     | Unit Test  |
| SAMD21-TMFRAMER-018 | TmFramer shall assert on a `bufferPacketIn` packet shorter than `FwPacketDescriptorType`.                                                                                                                                                                                 | Unit Test  |
| SAMD21-TMFRAMER-019 | TmFramer shall access its frame buffers only inside a `Samd21::CriticalSection`, so `comPacketQueueIn` may be called from an ISR.                                                                                                                                       | Inspection |

## 3. Design

### Frame layout

| Field                 | Size                           | Content                                                                         |
| --------------------- | ------------------------------ | ------------------------------------------------------------------------------- |
| TM primary header     | 6 B                            | SCID, VCID, MC/VC frame counts, segment length ID `0b11`, First Header Pointer 0 |
| Data field            | `TmFrameLayout::DATA_FIELD_SIZE` | Space Packets back to back, then one idle Space Packet if space is left         |
| Frame Error Control   | 2 B                            | CRC-16 of header and data field                                                 |

Each Space Packet is a 6 B primary header (type TM, no secondary header, sequence flags `0b11`,
per-APID sequence count, data length) followed by the packet bytes. The packet's leading
`FwPacketDescriptorType` stays in the payload and is also used as the APID.

A packet is never split across frames, so the First Header Pointer is always 0. The idle packet is
written by `Svc::Ccsds::Utils::IdlePacket` (APID `SPP_IDLE_PACKET`) and does not use a sequence
count slot.

### Packet sizes

An idle Space Packet is at least `IdlePacket::MIN_SIZE` (7 B). A frame must therefore end either
exactly full or with at least 7 B free, and some packet sizes can never be sent in a frame by
themselves. `TmFrameLayout::fitsInOneFrame(size)` is true for:

- `MAX_PACKET_SIZE` (data field minus one Space Packet header): the packet fills the frame exactly
- any size up to `MAX_PADDED_PACKET_SIZE` (`MAX_PACKET_SIZE` minus 7): an idle packet follows

Sizes in between (1 to 6 B short of `MAX_PACKET_SIZE`) and sizes above `MAX_PACKET_SIZE` never fit.

- `comPacketQueueIn`: a `static_assert` checks that `FW_COM_BUFFER_MAX_SIZE` fits in one frame. A
  smaller packet that would leave a 1–6 B remainder in a partly full frame closes the frame first and
  goes into the next one.
- `bufferPacketIn`: the size is checked with `FW_ASSERT` before any state changes. Callers should
  send packets of `MAX_PACKET_SIZE` or at most `MAX_PADDED_PACKET_SIZE` bytes.

Every packet must also be at least `sizeof(FwPacketDescriptorType)` bytes (1 or 2, depending on
the project's `ComCfg.fpp`), since its APID is read from those bytes. A shorter `comPacketQueueIn` packet is dropped and counted in `DroppedPackets`;
`Fw.Com` cannot report an error, and a malformed packet must not stop the downlink. A shorter
`bufferPacketIn` packet asserts, like any other size that can never be sent.

### Buffer states

Each of the two buffers is `IDLE`, `ACTIVE` (being filled) or `TRANSMITTING` (owned by the driver).

| Event              | Effect                                                                                                                                  |
| ------------------ | --------------------------------------------------------------------------------------------------------------------------------------- |
| `comPacketQueueIn` | Packet appended to the active buffer, closing and sending it first if needed. Dropped and counted if no buffer is free.                 |
| `bufferPacketIn`   | Same as `comPacketQueueIn`, but returns `QUEUED`, or `BUSY` with nothing copied if no buffer is free.                                   |
| `schedIn`          | Telemetry written; active buffer closed and sent if it holds data and the other buffer is not `TRANSMITTING`. No effect before `drvConnected`. |
| `drvReturnIn`      | Matching buffer back to `IDLE`, empty. The status is not checked.                                                                       |
| `drvConnected`     | Sending enabled. Until then packets accumulate in the active frame; one that does not fit gets no buffer, as below.                     |

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> ACTIVE: packet appended
    ACTIVE --> ACTIVE: packet fits
    ACTIVE --> TRANSMITTING: schedIn / packet does not fit
    TRANSMITTING --> IDLE: drvReturnIn
```

When a packet does not fit, the active buffer is sent even if the other one is still in flight, so
both can be `TRANSMITTING` at once. The packet then gets no buffer: `comPacketQueueIn` drops it,
`bufferPacketIn` returns `BUSY`. Before `drvConnected` the active buffer cannot be sent, so a
packet that does not fit gets no buffer the same way, and the full frame waits for the first
`schedIn` after `drvConnected`.

### Concurrency

Packets arrive from the main loop (telemetry, command responses) and from ISRs (events logged by
drivers). `comPacketQueueIn`, `bufferPacketIn`, `schedIn` and `drvReturnIn` therefore touch the
buffers, counters and sequence counts only inside a `Samd21::CriticalSection`. The section covers
appending one packet and, when that closes a frame, the idle fill, header and CRC-16 of that frame:
at most `ComCfg::TmFrameFixedSize` bytes. `schedIn` copies the counters inside the section and
writes telemetry after it, so interrupts are not masked while telemetry is sent. `drvSendOut` is
called inside the section, so the driver's send must not wait for an interrupt.

### Frame counts

There is one master channel and one virtual channel, so the Master Channel and Virtual Channel Frame
Counts are both `U8` and always equal.

## 4. Ports

| Kind         | Name               | Port Type             | Usage                                                         |
| ------------ | ------------------ | --------------------- | ------------------------------------------------------------- |
| `sync input` | `comPacketQueueIn` | `Fw.Com`              | Packet to frame; dropped if no buffer is free                 |
| `sync input` | `bufferPacketIn`   | `Samd21.PacketQueue`  | Packet to frame; copied before return; `BUSY` if no buffer is free |
| `sync input` | `schedIn`          | `Svc.Sched`           | Send the active frame and write telemetry                     |
| `sync input` | `drvConnected`     | `Drv.ByteStreamReady` | Driver ready; enables sending                                 |
| `output`     | `drvSendOut`       | `Fw.BufferSend`       | One TM frame of `ComCfg::TmFrameFixedSize` bytes to the driver |
| `sync input` | `drvReturnIn`      | `Drv.ByteStreamData`  | Driver hands a sent frame back                                |

Standard `timeGetOut` and telemetry ports are also present.

`Samd21.PacketQueue` and `Samd21.PacketQueueStatus` are defined in `Svc/Types/Types.fpp`.

## 5. Telemetry

| Name                | Type  | Update          | Description                                                                         |
| ------------------- | ----- | --------------- | ----------------------------------------------------------------------------------- |
| `DroppedPackets`    | `U32` | Each `schedIn`  | `comPacketQueueIn` packets dropped since boot: no buffer free, or shorter than `FwPacketDescriptorType` |
| `ApidOverflowCount` | `U8`  | Each `schedIn`  | Packets from an APID beyond `MAX_TRACKED_APIDS`, sent with sequence count 0, since boot |

Both are written only after `drvConnected`, and the channels are `update on change`. `bufferPacketIn`
packets refused with `BUSY` are not counted. The component has no commands, events or parameters.

## 6. Configuration

| Constant                         | Location                       | Meaning                                                                |
| -------------------------------- | ------------------------------ | ---------------------------------------------------------------------- |
| `ComCfg::TmFrameFixedSize`       | `ComCfg.fpp`                   | Frame size. Memory cost is twice this.                                 |
| `ComCfg::SpacecraftId`           | `ComCfg.fpp`                   | Spacecraft ID in every frame                                           |
| `FramerConfig::MAX_TRACKED_APIDS` | `samd-config/FramerConfig.hpp` | APIDs with their own sequence count (default 4, at most 255)           |
| `TmFrameLayout::VIRTUAL_CHANNEL_ID` | `Svc/TmFrameLayout/TmFrameLayout.hpp` | Virtual channel of every frame (1). Must match the `ComCfg.FrameContext` `vcId` default; the unit tests check this. |

`FW_COM_BUFFER_MAX_SIZE` must satisfy `TmFrameLayout::fitsInOneFrame()`, or the build fails.
`FramerConfig::FRAMER_TX_BUFFER_SIZE` is used by `Samd21::Framer`, not `TmFramer`.

There is no runtime `configure()`.

## 7. Integration

```fpp
instance framer: Samd21.TmFramer base id BASE_ID

connections Downlink {
    tlm.pktSendOut   -> framer.comPacketQueueIn
    events.PktSend   -> framer.comPacketQueueIn
    fileDownlink.packetOut -> framer.bufferPacketIn

    comDriver.ready         -> framer.drvConnected
    framer.drvSendOut       -> comDriver.$send
    comDriver.sendReturnOut -> framer.drvReturnIn

    rateGroup.RateGroupMemberOut[N] -> framer.schedIn
}
```

- `drvConnected` must be connected, or nothing is ever sent. `Samd21.UsartDriver` signals it from
  `configure()`.
- `schedIn` must be connected, or frames are sent only when they fill.
- `drvSendOut` must go to a driver that returns every buffer on `drvReturnIn`, including on failure,
  and accepts two outstanding buffers. A buffer that is never returned stops the downlink after the
  next frame is sent.
- `bufferPacketIn` callers must keep the packet and offer it again after `BUSY`, for example on
  their next `schedIn`.
- The ground must deframe CCSDS TM frames of the same `ComCfg::TmFrameFixedSize`, spacecraft ID and
  virtual channel.

## 8. Limitations

- A frame the driver fails to send (failure status on `drvReturnIn`) is not retried or counted. Its
  packets are lost.
- Packets received before `drvConnected` are held in one frame. Any that do not fit in it are
  dropped (`comPacketQueueIn`) or refused (`bufferPacketIn`).
- Interrupts are masked while a frame is closed (idle fill and CRC-16 over up to
  `ComCfg::TmFrameFixedSize` bytes), which delays other ISRs by that long.
- Packets on `comPacketQueueIn` are dropped silently apart from `DroppedPackets`. There is no
  event, because an event would be framed by this same component.
- A packet is never split across frames, so up to `MAX_PACKET_SIZE` bytes of a frame may be idle fill
  when a large packet follows a small one.
- One virtual channel only. `Fw.Com` context and `ComCfg.FrameContext` are not used.
- `drvSendOut` is always invoked on port 0.
