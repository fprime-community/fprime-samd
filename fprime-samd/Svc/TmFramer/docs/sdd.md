# Samd21::TmFramer

Packs downlink packets as CCSDS Space Packets into fixed-length CCSDS TM Transfer Frames and sends
them to one or more drivers (links) from two static buffers.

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

**Links.** One `TmFramer` can serve `Samd21.TmFramerConfig.NUM_LINKS` downlinks (default 1).
- **Port arrays:** every packet and driver port is an array of that size. The input port index a packet arrives on is its link.
- **Sharing:**
  - A frame holds packets for one link only.
  - Each link keeps its own frame and sequence counts.
  - The two frame buffers are shared.
- **Permission:** a link can be held: its `linkPermit` port answers whether it may send now. A held link's frame waits in its buffer until permitted, and a held link may use only one buffer, so it can never block another link.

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
| SAMD21-TMFRAMER-020 | TmFramer shall send each packet received on `comPacketQueueIn[n]` or `bufferPacketIn[n]` in a frame on `drvSendOut[n]` that holds only link `n`'s packets. | Unit Test |
| SAMD21-TMFRAMER-021 | TmFramer shall close the open frame before adding a packet for a different link. | Unit Test |
| SAMD21-TMFRAMER-022 | TmFramer shall keep separate Master and Virtual Channel Frame Counts and per-APID sequence counts for each link. | Unit Test |
| SAMD21-TMFRAMER-023 | TmFramer shall not send a frame for a link whose `linkPermit` is connected and answers false; it shall send it on the first `schedIn` or packet after the link answers true. An unconnected `linkPermit` index shall always permit. | Unit Test |
| SAMD21-TMFRAMER-024 | TmFramer shall let a link that may not send (unpermitted, or `drvConnected` not received) use at most one frame buffer, refusing further packets for it (dropped and counted on `comPacketQueueIn`, `BUSY` on `bufferPacketIn`), so another link can always get the other buffer. | Unit Test |
| SAMD21-TMFRAMER-025 | TmFramer shall send each link's frames in the order they were closed. | Unit Test |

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

Each of the two buffers is in one of four states. A buffer records the link its frame is for.

| State          | Meaning                                                                 |
| -------------- | ----------------------------------------------------------------------- |
| `IDLE`         | Free for a new frame                                                    |
| `ACTIVE`       | The open frame, being filled. At most one buffer is `ACTIVE`.           |
| `HELD`         | Closed (idle fill, counts and CRC written), waiting for its link to be allowed to send |
| `TRANSMITTING` | Owned by the driver until `drvReturnIn`                                 |

A link **may send** when its `drvConnected` has been received and its `linkPermit` (if connected)
answers true. There is no "active buffer" index: the open frame is the buffer in `ACTIVE`, and a
new frame takes whichever buffer is `IDLE`. A held frame breaks strict alternation between the
two buffers, so the next free buffer is not always "the other one".

| Event              | Effect                                                                                                                                  |
| ------------------ | --------------------------------------------------------------------------------------------------------------------------------------- |
| `comPacketQueueIn[n]` | Held frames whose link may now send go out first. Packet appended to the open frame if it is link `n`'s and the packet fits; otherwise the open frame is closed and a new one started. Dropped and counted if no buffer is free for it. |
| `bufferPacketIn[n]`   | Same as `comPacketQueueIn`, but returns `QUEUED`, or `BUSY` with nothing copied if no buffer is free for it.                                   |
| `schedIn`          | Held frames whose link may now send go out. Then the open frame is closed and sent if its link may send and no frame is `TRANSMITTING`. Telemetry written once any link's driver has connected. |
| `drvReturnIn[n]`      | Matching buffer back to `IDLE`, empty. Asserts if the buffer was sent to another link. The status is not checked.                                                                       |
| `drvConnected[n]`     | Link `n` may send from now on (subject to its `linkPermit`).                     |

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> ACTIVE: packet appended
    ACTIVE --> ACTIVE: packet fits
    ACTIVE --> TRANSMITTING: closed, link may send
    ACTIVE --> HELD: closed, link may not send
    HELD --> TRANSMITTING: link may send (schedIn or next packet)
    TRANSMITTING --> IDLE: drvReturnIn
```

**Closing a frame.** The open frame is closed when a packet does not fit in it, when a packet for
another link arrives, or by `schedIn`.
- **When the link may send:** a frame closed by a packet goes out at once, even if the other buffer is still in flight, so both can be `TRANSMITTING` and the driver queues the second. On a single link this keeps the UART busy back to back.
- **When the link may not send:** the frame becomes `HELD`.
- **On `schedIn`:** an open frame is sent only when nothing is in flight. A partly full frame waiting in the driver's queue would not reach the wire any sooner, and waiting lets it collect more packets.
- **For a link that may not send:** `schedIn` leaves its open frame open, so later packets for that link join it and the held frame carries as much data as it can.

**One buffer per held link.** A link that may not send may use only one buffer, either `ACTIVE` or `HELD`.
- **Starting a second one is refused:** a packet that would close its full frame to start a second, or start a new frame while one of its frames is `HELD`, gets no buffer. `comPacketQueueIn` drops it and `bufferPacketIn` returns `BUSY`.
- **Why:** the other buffer stays free, so a held link can never block another link.
- **Before `drvConnected`:** this is also the behavior. The full frame waits, and goes out on the first `schedIn` after `drvConnected`.

**Order.** Held frames are released before anything newer is added or sent, so each link's frames
leave in the order they were closed.

### Concurrency

Packets arrive from the main loop (telemetry, command responses) and from ISRs (events logged by
drivers). `comPacketQueueIn`, `bufferPacketIn`, `schedIn` and `drvReturnIn` therefore touch the
buffers, counters and sequence counts only inside a `Samd21::CriticalSection`. The section covers
appending one packet and, when that closes a frame, the idle fill, header and CRC-16 of that frame:
at most `ComCfg::TmFrameFixedSize` bytes. `schedIn` copies the counters inside the section and
writes telemetry after it, so interrupts are not masked while telemetry is sent. `drvSendOut` is
called inside the section, so the driver's send must not wait for an interrupt.

`linkPermit` is also called inside the section, possibly from an ISR path. Its handler must only
read state already in memory (a flag or a count) and must not call other ports.

### Frame counts

Each link is its own master channel with one virtual channel, so a link's Master Channel and
Virtual Channel Frame Counts are both `U8` and always equal. Each link also has its own per-APID
sequence count table. A ground station on one link therefore sees gap-free counts, whatever the
other links send.

## 4. Ports

| Kind         | Name               | Port Type             | Usage                                                         |
| ------------ | ------------------ | --------------------- | ------------------------------------------------------------- |
| `sync input` | `comPacketQueueIn` `[NUM_LINKS]` | `Fw.Com`              | Packet for link `n`; dropped if no buffer is free for it      |
| `sync input` | `bufferPacketIn` `[NUM_LINKS]`   | `Samd21.PacketQueue`  | Packet for link `n`; copied before return; `BUSY` if no buffer is free for it |
| `sync input` | `schedIn`          | `Svc.Sched`           | Send held and open frames whose link may send; write telemetry |
| `sync input` | `drvConnected` `[NUM_LINKS]`     | `Drv.ByteStreamReady` | Link `n`'s driver ready; enables sending on it              |
| `output`     | `drvSendOut` `[NUM_LINKS]`       | `Fw.BufferSend`       | One TM frame of `ComCfg::TmFrameFixedSize` bytes to link `n`'s driver |
| `sync input` | `drvReturnIn` `[NUM_LINKS]`      | `Drv.ByteStreamData`  | Link `n`'s driver hands a sent frame back                   |
| `output`     | `linkPermit` `[NUM_LINKS]`       | `Samd21.LinkPermit`   | Optional. Whether link `n` may send now; unconnected = always |

Standard `timeGetOut` and telemetry ports are also present.

`Samd21.PacketQueue`, `Samd21.PacketQueueStatus` and `Samd21.LinkPermit` are defined in
`Svc/Types/Types.fpp`.

## 5. Telemetry

| Name                | Type  | Update          | Description                                                                         |
| ------------------- | ----- | --------------- | ----------------------------------------------------------------------------------- |
| `DroppedPackets`    | `U32` | Each `schedIn`  | `comPacketQueueIn` packets dropped since boot, all links: no buffer free, or shorter than `FwPacketDescriptorType` |
| `ApidOverflowCount` | `U8`  | Each `schedIn`  | Packets from an APID beyond `MAX_TRACKED_APIDS` on their link, sent with sequence count 0, since boot, all links |

Both are written only after any link's `drvConnected`, and the channels are `update on change`.
`bufferPacketIn` packets refused with `BUSY` are not counted. The component has no commands, events
or parameters.

## 6. Configuration

| Constant                         | Location                       | Meaning                                                                |
| -------------------------------- | ------------------------------ | ---------------------------------------------------------------------- |
| `ComCfg::TmFrameFixedSize`       | `ComCfg.fpp`                   | Frame size. Memory cost is twice this.                                 |
| `Samd21.TmFramerConfig.NUM_LINKS` | `samd-config/Samd21TmFramerConfig.fpp` | Downlinks served; size of every per-link port array (default 1, at most 255). Each link adds a sequence count table and frame counts. |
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

With `NUM_LINKS` above 1, connect each link's ports at the same index and choose the link with
the input port index:

```fpp
connections Downlink {
    router.droneOut -> framer.comPacketQueueIn[0]
    router.arkeOut  -> framer.comPacketQueueIn[1]

    droneDriver.ready -> framer.drvConnected[0]
    framer.drvSendOut[0] -> droneDriver.$send
    droneDriver.sendReturnOut -> framer.drvReturnIn[0]
    arkeDriver.ready -> framer.drvConnected[1]
    framer.drvSendOut[1] -> arkeDriver.$send
    arkeDriver.sendReturnOut -> framer.drvReturnIn[1]

    framer.linkPermit[1] -> arkeManager.permit
}
```

An unindexed connection lands on index 0.

- `drvConnected` must be connected for every link used, or that link never sends.
  `Samd21.UsartDriver` signals it from `configure()`.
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
- Packets for a link that may not send (before `drvConnected`, or unpermitted) are held in one
  frame. Any that do not fit in it are dropped (`comPacketQueueIn`) or refused (`bufferPacketIn`).
- A held frame keeps a buffer, so while one link is held the other links have one buffer left and
  are no longer double-buffered.
- Every link shares one frame size, spacecraft ID and virtual channel.
- Interrupts are masked while a frame is closed (idle fill and CRC-16 over up to
  `ComCfg::TmFrameFixedSize` bytes), which delays other ISRs by that long.
- Packets on `comPacketQueueIn` are dropped silently apart from `DroppedPackets`. There is no
  event, because an event would be framed by this same component.
- A packet is never split across frames, so up to `MAX_PACKET_SIZE` bytes of a frame may be idle fill
  when a large packet follows a small one.
- One virtual channel only. `Fw.Com` context and `ComCfg.FrameContext` are not used.
