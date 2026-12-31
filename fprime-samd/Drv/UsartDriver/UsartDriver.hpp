// ======================================================================
// \title  UsartDriver.hpp
// \author tumbar
// \brief  hpp file for UsartDriver component implementation class
// ======================================================================

#ifndef Samd21_UsartDriver_HPP
#define Samd21_UsartDriver_HPP

#include "Fw/DataStructures/FifoQueue.hpp"
#include "Fw/Types/MemAllocator.hpp"
#include "fprime-samd/Drv/Types/SercomKindEnumAc.hpp"
#include "fprime-samd/Drv/Types/ThinBuffer.hpp"
#include "fprime-samd/Drv/UsartDriver/UsartDriverComponentAc.hpp"
#include "samd-config/UsartDriverConfig.hpp"

namespace Samd21 {

class UsartDriver final : public UsartDriverComponentBase {
  public:
    // ----------------------------------------------------------------------
    // Component construction and destruction
    // ----------------------------------------------------------------------

    //! Construct UsartDriver object
    UsartDriver(const char* const compName  //!< The component name
    );

    //! Destroy UsartDriver object
    ~UsartDriver();

    // ----------------------------------------------------------------------
    // Component configuration
    // ----------------------------------------------------------------------

    enum class ClockMode : U8 {
        EXTERNAL = 0x0,  //!< Drive baud on the external XCK pad
        INTERNAL = 0x1,  //!< Drive the baud off a prescaled GCLK0
    };

    enum class CommunicationMode : U8 {
        ASYNC = 0x0,  //!< Asynchronous UART with TX/RX
        SYNC = 0x1,   //!< Synchronous UART with TX/RX, RTS/CTS
    };

    // These bits define the receive data (RxD) pin configuration.
    enum class RxPinOut : U8 {
        PAD0 = 0,  //!< SERCOM PAD[0] is used for data reception
        PAD1 = 1,  //!< SERCOM PAD[1] is used for data reception
        PAD2 = 2,  //!< SERCOM PAD[2] is used for data reception
        PAD3 = 3,  //!< SERCOM PAD[3] is used for data reception
    };

    enum class TxPinOut : U8 {
        PAD0 = 0,                    //!< TX: SERCOM PAD[0], XCK: SERCOM PAD[1]
        PAD2_XCK_PAD3 = 1,           //!< TX: SERCOM PAD[2], XCK: SERCOM PAD[3]
        PAD0_RTS_PAD2_CTS_PAD3 = 2,  //!< TX: SERCOM PAD[0], RTS: SERCOM PAD[2], CTS: SERCOM PAD[3]
    };

    enum class DataOrder : U8 {
        MSB_FIRST = 0x0,  //!< MSB is transmitted first
        LSB_FIRST = 0x1,  //!< LSB is transmitted first
    };

    enum class Parity : U8 {
        NONE,
        EVEN,
        ODD,
    };

    enum class StopBits : U8 {
        ONE = 0x0,
        TWO = 0x1,
    };

    enum class DataBits : U8 {
        BITS_8 = 0x0,
        BITS_9 = 0x1,
        BITS_5 = 0x5,
        BITS_6 = 0x6,
        BITS_7 = 0x7,
    };

    enum class BaudRate : U32 {
        BAUD_9600 = 9600,
        BAUD_19200 = 19200,
        BAUD_38400 = 38400,
        BAUD_57600 = 57600,
        BAUD_115200 = 115200,  //!< Modern default
        BAUD_230400 = 230400,
        BAUD_460800 = 460800,
        BAUD_921600 = 921600,
    };

    //! Bytes of RX memory configure() allocates for a given per-buffer size: the
    //! driver double-buffers RX, so two buffers of bufferSize bytes each. Use it
    //! to size the allocator handed to configure().
    static constexpr FwSizeType rxMemorySize(U16 bufferSize) { return 2 * static_cast<FwSizeType>(bufferSize); }

    //! Configure and enable the SERCOM USART peripheral.
    //!
    //! Makes no port calls, so it may be called before init() and connectComponents()
    //! (e.g. to bring a UART up early for fatal reporting through sendSync).
    //! sendSync is usable once this returns. Call start() later to begin
    //! reception and signal ready.
    //!
    //! The RX double buffer, rxMemorySize(rxBufferSize) bytes, is requested from
    //! allocator: buffer A is the first rxBufferSize bytes, buffer B the next
    //! rxBufferSize. Asserts if the allocator cannot supply all of it. Release it
    //! with cleanup().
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
                   FwEnumStoreType allocationId,  //!< Identifier passed to the Fw::MemAllocator
                   Fw::MemAllocator& allocator,   //!< Allocator supplying the RX double buffer
                   U16 rxBufferSize               //!< Size of each of the two RX buffers in bytes (> 0)
    );

    //! Return the RX double buffer to the allocator given to configure().
    //!
    //! Call only after RX DMA has stopped: teardown, or a unit test. A no-op if
    //! configure() was never called.
    void cleanup();

    //! Arm the RX DMA and signal ready downstream.
    //!
    //! Calls output ports, so the component must be initialized and connected
    //! first: call it from the startTasks phase. With FW_DIRECT_PORT_CALLS the
    //! port target is selected by instance ID, which is only valid after init().
    void start();

  private:
    // ----------------------------------------------------------------------
    // Handler implementations for typed input ports
    // ----------------------------------------------------------------------

    //! Service the UART driver on the rate group tick:
    //! 1. Count SERCOM RX hardware overflows.
    //! 2. While RX is idle, read the in-progress DMA RX fill level for activeIn to drain.
    //! 3. Write telemetry.
    void schedIn_handler(FwIndexType portNum, U32 context) override;

    //! Handler implementation for dmaReplyIn
    //!
    //! A signal from the DMAC that a request has finished.
    //! This signal comes inside an ISR!
    void dmaReplyIn_handler(FwIndexType portNum,  //!< The port number
                            const Samd21::Dma::Reply& reply) override;

    //! Handler implementation for recvReturnIn
    //!
    //! Port receiving back ownership of data sent out on $recv port
    void recvReturnIn_handler(FwIndexType portNum,  //!< The port number
                              Fw::Buffer& fwBuffer  //!< The buffer
                              ) override;

    //! Handler implementation for send
    //!
    //! Invoke this port to send data out the driver (asynchronous)
    //! Status and ownership of the buffer are returned through the sendReturnOut callback
    //! send buffer to the DMAC synchronously
    void send_handler(FwIndexType portNum,  //!< The port number
                      Fw::Buffer& fwBuffer  //!< The buffer
                      ) override;

    //! Handler for input port activeIn
    //!
    //! Returns true iff any TX or RX work was done this tick (so the cycler
    //! should re-invoke us); false if idle (not configured or nothing pending).
    bool activeIn_handler(FwIndexType portNum,  //!< The port number
                          U32 context           //!< The call order
                          ) override;

    //! Handler for input port sendSync
    Drv::ByteStreamStatus sendSync_handler(FwIndexType portNum,    //!< The port number
                                           Fw::Buffer& sendBuffer  //!< Data to send
                                           ) override;

    // ----------------------------------------------------------------------
    // Helper functions
    // ----------------------------------------------------------------------

    //! Which RX buffer the DMA is filling
    enum class RxDmaBufferID : U8 {
        A,
        B,
        INVALID,
    };

    //! Handle a reply on the TX DMA channel
    void dmaReplyTxIsr(const Samd21::Dma::Reply& reply);

    //! Handle a reply on the RX DMA channel
    void dmaReplyRxIsr(const Samd21::Dma::Reply& reply);

    //! Send a buffer to the RX DMA channel
    void dmaQueueRxSend(const ThinBuffer& buffer);

    //! Forward the bytes of the active RX buffer between m_active_processed and
    //! `filled` downstream, then advance m_active_processed to `filled`.
    //! \return true if any bytes were forwarded
    bool forwardRx(U16 filled);

    //! Retire `count` completed RX buffers: flip the active buffer once per buffer
    //! and restart at offset 0
    void advanceRx(U32 count);

    // ----------------------------------------------------------------------
    // Member variables
    // ----------------------------------------------------------------------

    //! SERCOM peripheral this driver controls
    SercomKind m_sercom;

    //! Fifo tracking the queue of TX DMA transactions.
    //! DMA replies should come back in the same order
    Fw::FifoQueue<ThinBuffer, UsartDriverConfig::USART_TX_BUFFER_N> m_tx_queue;

    //! Rx buffers (A and B) for receiving data over the DMA, supplied by configure()
    U8* m_rx_data[2];

    //! Size of each Rx buffer in bytes, supplied by configure()
    U16 m_rx_buffer_size;

    //! Allocator the Rx buffers came from, and the id they were allocated under
    Fw::MemAllocator* m_rx_allocator;
    FwEnumStoreType m_rx_allocation_id;

    RxDmaBufferID m_active_rx;

    //! Tracks whether configure() has been called or not
    bool m_configured;

    //! Tracks whether start() has been called (RX DMA armed) or not
    bool m_started;

    //! Bytes of the active RX buffer already forwarded downstream
    U16 m_active_processed;

    // The DMA ISRs only increment completion counters; activeIn (main context)
    // compares them with its own consumed counts. Unlike a queue of signals this
    // cannot overflow however far the main loop falls behind, and the RX lag tells
    // how many buffers the DMA completed since the driver last caught up. The
    // counters wrap; only their unsigned difference is used.

    //! TX DMA transfers completed (ISR context)
    volatile U32 m_tx_done_count;

    //! TX buffers returned to the sender (main context)
    U32 m_tx_returned_count;

    //! RX buffers filled by the DMA (ISR context)
    volatile U32 m_rx_done_count;

    //! RX buffers retired by activeIn (main context)
    U32 m_rx_consumed_count;

    //! m_rx_done_count seen by the previous schedIn tick (high-RX watchdog)
    U32 m_last_sched_rx_done;

    //! A schedIn partial read is waiting for activeIn
    bool m_partial_pending;

    //! m_rx_done_count at the partial read: the read is only valid for that buffer
    U32 m_partial_rx_done;

    //! Fill level (bytes) of the active RX buffer at the partial read
    U16 m_partial_filled;

    //! SERCOM STATUS.BUFOVF events (silent hardware RX drops)
    U32 m_rxOverflows;

    //! RX buffers dropped because the DMA lapped them before activeIn drained them
    U32 m_rxOverruns;

    U32 m_rxBytes;
    U32 m_txBytes;
};

}  // namespace Samd21

#endif
