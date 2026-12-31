// ======================================================================
// \title  UsartDriverTester.cpp
// \author tumbar
// \brief  cpp file for UsartDriver test harness implementation class
// ======================================================================

#include "fprime-samd/Drv/UsartDriver/test/ut/UsartDriverTester.hpp"
#include "Drv/ByteStreamDriverModel/ByteStreamStatusEnumAc.hpp"
#include "Fw/Test/UnitTest.hpp"
#include "STest/Pick/Pick.hpp"

namespace Samd21 {

// Out-of-line definitions for ODR-used static constexpr members
constexpr U32 UsartDriverTester::DATA_REGISTER_ADDRESS;
constexpr U16 UsartDriverTester::RX_BUFFER_SIZE;
constexpr U16 UsartDriverTester::SMALL_RX_BUFFER_SIZE;

// ----------------------------------------------------------------------
// Construction and destruction
// ----------------------------------------------------------------------

UsartDriverTester::UsartDriverTester()
    : UsartDriverGTestBase("UsartDriverTester", UsartDriverTester::MAX_HISTORY_SIZE),
      component("UsartDriver"),
      m_rx_remaining(RX_BUFFER_SIZE) {
    this->initComponents();
    this->connectPorts();
    UsartHardware::resetStubState();
    this->stub().data_register_address = DATA_REGISTER_ADDRESS;
    for (U32 i = 0; i < sizeof(m_tx_data); i++) {
        m_tx_data[i] = static_cast<U8>(i);
    }
}

UsartDriverTester::~UsartDriverTester() {}

// ----------------------------------------------------------------------
// Overridden output-port handlers
// ----------------------------------------------------------------------

Samd21::Dma::Writeback UsartDriverTester::from_dmaRxRead_handler(FwIndexType portNum) {
    // Record the call in history (the default base handler does this; overriding
    // it here means we must push the entry ourselves).
    this->pushFromPortEntry_dmaRxRead();
    // btctrl, btcnt, srcaddr, dstaddr, descaddr
    // The driver only reads btcnt (remaining beat count).
    return Samd21::Dma::Writeback(0, this->m_rx_remaining, 0, 0, 0);
}

// ----------------------------------------------------------------------
// Helper functions
// ----------------------------------------------------------------------

UsartHardware::StubState& UsartDriverTester::stub() {
    return UsartHardware::getStubState();
}

void UsartDriverTester::resetTest() {
    this->clearHistory();
}

void UsartDriverTester::configureHardware(U16 rxBufferSize) {
    this->component.configure(SercomKind::SERCOM_0, UsartDriver::RxPinOut::PAD3, UsartDriver::TxPinOut::PAD0,
                              UsartDriver::ClockMode::INTERNAL, UsartDriver::CommunicationMode::ASYNC,
                              UsartDriver::BaudRate::BAUD_115200, UsartDriver::DataOrder::LSB_FIRST,
                              UsartDriver::DataBits::BITS_8, UsartDriver::StopBits::ONE, UsartDriver::Parity::NONE, 0,
                              this->m_rx_allocator, rxBufferSize);
}

void UsartDriverTester::configureStandard() {
    this->configureHardware();
    this->component.start();

    // start() queues both RX buffers to the RX DMA channel. The destination
    // address of each queued transfer is the (truncated) base pointer of RX
    // buffer A and B respectively -- capture them so RX tests can assert the
    // forwarded buffer pointers without reaching into private component state.
    ASSERT_GE(this->fromPortHistory_dmaQueueOut->size(), 2U);
    this->m_rx_buffer_addr[0] = this->fromPortHistory_dmaQueueOut->at(0).destAddr;
    this->m_rx_buffer_addr[1] = this->fromPortHistory_dmaQueueOut->at(1).destAddr;
}

U32 UsartDriverTester::rxBufferAddr(U32 index) const {
    return this->m_rx_buffer_addr[index];
}

U32 UsartDriverTester::recvBufferAddr(U32 historyIndex) const {
    const U8* data = this->fromPortHistory_recv->at(historyIndex).buffer.getData();
    return static_cast<U32>(reinterpret_cast<uintptr_t>(data));
}

void UsartDriverTester::setRxRemainingBytes(U16 remaining) {
    this->m_rx_remaining = remaining;
}

void UsartDriverTester::injectDmaReply(UsartDriver_DmaChannel channel,
                                       Samd21::Dma::Status::T status,
                                       U32 remainingBytes) {
    Samd21::Dma::Reply reply(status, remainingBytes);
    this->invoke_to_dmaReplyIn(channel, reply);
}

void UsartDriverTester::sendBuffer(Fw::Buffer& buffer) {
    this->invoke_to_send(0, buffer);
}

// ----------------------------------------------------------------------
// configure()
// ----------------------------------------------------------------------

void UsartDriverTester::testConfigureNominal() {
    REQUIREMENT("SAMD21-UART-001: The UsartDriver shall configure SERCOM peripherals for USART operation");
    this->resetTest();

    this->configureHardware();

    // Hardware was configured exactly once with the requested parameters
    ASSERT_TRUE(this->stub().configured);
    ASSERT_EQ(this->stub().configure_count, 1U);
    ASSERT_EQ(this->stub().sercom, SercomKind::SERCOM_0);
    ASSERT_EQ(this->stub().baud_rate, UsartDriver::BaudRate::BAUD_115200);
    ASSERT_EQ(this->stub().data_order, UsartDriver::DataOrder::LSB_FIRST);

    // configure() must make no port calls: deployments call it before init()
    // (e.g. for early fatal reporting), where direct port calls would dispatch
    // to the wrong instance
    ASSERT_FROM_PORT_HISTORY_SIZE(0);
}

void UsartDriverTester::testConfigureAllParameters() {
    REQUIREMENT(
        "SAMD21-UART-001: The UsartDriver shall configure SERCOM peripherals with configurable baud "
        "rates, data formats, parity, stop bits, bit ordering, communication modes, and clock sources");
    this->resetTest();

    // Non-default combination exercises the parameter plumbing
    this->component.configure(SercomKind::SERCOM_3, UsartDriver::RxPinOut::PAD1, UsartDriver::TxPinOut::PAD2_XCK_PAD3,
                              UsartDriver::ClockMode::EXTERNAL, UsartDriver::CommunicationMode::SYNC,
                              UsartDriver::BaudRate::BAUD_921600, UsartDriver::DataOrder::MSB_FIRST,
                              UsartDriver::DataBits::BITS_9, UsartDriver::StopBits::TWO, UsartDriver::Parity::ODD, 0,
                              this->m_rx_allocator, RX_BUFFER_SIZE);

    ASSERT_EQ(this->stub().sercom, SercomKind::SERCOM_3);
    ASSERT_EQ(this->stub().rx, UsartDriver::RxPinOut::PAD1);
    ASSERT_EQ(this->stub().tx, UsartDriver::TxPinOut::PAD2_XCK_PAD3);
    ASSERT_EQ(this->stub().clock, UsartDriver::ClockMode::EXTERNAL);
    ASSERT_EQ(this->stub().mode, UsartDriver::CommunicationMode::SYNC);
    ASSERT_EQ(this->stub().baud_rate, UsartDriver::BaudRate::BAUD_921600);
    ASSERT_EQ(this->stub().data_order, UsartDriver::DataOrder::MSB_FIRST);
    ASSERT_EQ(this->stub().data_bits, UsartDriver::DataBits::BITS_9);
    ASSERT_EQ(this->stub().stop_bits, UsartDriver::StopBits::TWO);
    ASSERT_EQ(this->stub().parity, UsartDriver::Parity::ODD);
}

void UsartDriverTester::testConfigureTwice() {
    REQUIREMENT("SAMD21-UART-001: The UsartDriver shall configure SERCOM peripherals for USART operation (once)");
    this->resetTest();
    this->configureHardware();

    ASSERT_DEATH_IF_SUPPORTED(this->configureHardware(), "Assert:");
}

void UsartDriverTester::testConfigureRxBufferSize() {
    REQUIREMENT(
        "SAMD21-UART-008: The UsartDriver shall use the RX double buffer and per-buffer size supplied to "
        "configure()");
    this->resetTest();
    this->configureHardware(SMALL_RX_BUFFER_SIZE);
    this->component.start();

    // Buffer A is the start of the supplied memory, buffer B follows it, and each
    // DMA transfer is sized to the per-buffer size
    ASSERT_from_dmaQueueOut_SIZE(2);
    const U32 base = this->fromPortHistory_dmaQueueOut->at(0).destAddr;
    ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(1).destAddr, base + SMALL_RX_BUFFER_SIZE);
    // Only the two small buffers were taken from the allocator
    ASSERT_EQ(this->m_rx_allocator.getUsed(), UsartDriver::rxMemorySize(SMALL_RX_BUFFER_SIZE));
    for (U32 i = 0; i < 2; i++) {
        ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(i).beat_count, SMALL_RX_BUFFER_SIZE);
    }

    // A partial fill level is measured against the configured size
    this->setRxRemainingBytes(SMALL_RX_BUFFER_SIZE - 10);
    this->invoke_to_schedIn(0, 0);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), 10U);
    ASSERT_EQ(this->recvBufferAddr(0), base);

    // Completing buffer A forwards the rest of it and moves on to buffer B
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(2);
    ASSERT_EQ(this->fromPortHistory_recv->at(1).buffer.getSize(), static_cast<FwSizeType>(SMALL_RX_BUFFER_SIZE - 10));
    ASSERT_EQ(this->recvBufferAddr(1), base + 10);

    // The next partial read lands at the start of buffer B
    this->clearHistory();
    this->invoke_to_schedIn(0, 0);  // tick that sees the completion as RX busy: no read
    this->setRxRemainingBytes(SMALL_RX_BUFFER_SIZE - 3);
    this->invoke_to_schedIn(0, 0);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), 3U);
    ASSERT_EQ(this->recvBufferAddr(0), base + SMALL_RX_BUFFER_SIZE);
}

void UsartDriverTester::testConfigureAllocatorTooSmall() {
    REQUIREMENT("SAMD21-UART-008: The UsartDriver shall assert if the allocator cannot supply the RX buffers");
    this->resetTest();
    // One byte per buffer more than m_rx_allocator holds
    ASSERT_DEATH_IF_SUPPORTED(this->configureHardware(RX_BUFFER_SIZE + 1), "Assert:");
}

void UsartDriverTester::testConfigureZeroRxBufferSize() {
    REQUIREMENT("SAMD21-UART-008: The UsartDriver shall require a non-zero RX buffer size");
    this->resetTest();
    ASSERT_DEATH_IF_SUPPORTED(this->configureHardware(0), "Assert:");
}

void UsartDriverTester::testCleanup() {
    REQUIREMENT("SAMD21-UART-008: The UsartDriver shall return its RX buffers to the allocator on cleanup()");
    this->resetTest();

    // Before configure() there is nothing to return
    this->component.cleanup();
    ASSERT_EQ(this->m_rx_allocator.getUsed(), 0U);

    this->configureStandard();
    ASSERT_EQ(this->m_rx_allocator.getUsed(), UsartDriver::rxMemorySize(RX_BUFFER_SIZE));

    // The single allocation is returned, so the arena resets; a second cleanup() is a no-op
    this->component.cleanup();
    ASSERT_EQ(this->m_rx_allocator.getUsed(), 0U);
    this->component.cleanup();
    ASSERT_EQ(this->m_rx_allocator.getUsed(), 0U);
}

// ----------------------------------------------------------------------
// start()
// ----------------------------------------------------------------------

void UsartDriverTester::testStartNominal() {
    REQUIREMENT("SAMD21-UART-001: The UsartDriver shall configure SERCOM peripherals for USART operation");
    this->resetTest();
    this->configureHardware();
    ASSERT_from_ready_SIZE(0);

    this->component.start();

    // ready_out() fires once started, and start() does not touch the hardware
    ASSERT_from_ready_SIZE(1);
    ASSERT_EQ(this->stub().configure_count, 1U);
}

void UsartDriverTester::testStartQueuesRxBuffers() {
    REQUIREMENT("SAMD21-UART-002: The UsartDriver shall use DMA for both transmission and reception");
    REQUIREMENT("SAMD21-UART-003: The UsartDriver shall implement double-buffering for continuous RX");
    this->resetTest();

    this->configureStandard();

    // Both RX buffers should be queued to the RX DMA channel, plus the
    // circular-mode configuration signal.
    ASSERT_from_dmaQueueOut_SIZE(2);
    ASSERT_from_dmaRxCircular_SIZE(1);

    // Both queued transfers target the RX DMA: source is the DATA register,
    // destination increments into the RX buffer.
    for (U32 i = 0; i < 2; i++) {
        ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(i).trigger, Samd21::Dma::TriggerSource::SERCOM0_RX);
        ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(i).sourceAddr, DATA_REGISTER_ADDRESS);
        ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(i).beat_count, RX_BUFFER_SIZE);
        ASSERT_TRUE(this->fromPortHistory_dmaQueueOut->at(i).incrementDestination);
        ASSERT_FALSE(this->fromPortHistory_dmaQueueOut->at(i).incrementSource);
    }
}

void UsartDriverTester::testStartBeforeConfigure() {
    REQUIREMENT("SAMD21-UART-001: The UsartDriver shall configure SERCOM peripherals for USART operation");
    // start() needs the SERCOM selected by configure() to build the RX DMA descriptors
    this->resetTest();

    ASSERT_DEATH_IF_SUPPORTED(this->component.start(), "Assert:");
}

void UsartDriverTester::testStartTwice() {
    REQUIREMENT("SAMD21-UART-003: The UsartDriver shall implement double-buffering for continuous RX");
    // A second start() would queue the RX buffers into the DMA chain again
    this->resetTest();
    this->configureStandard();

    ASSERT_DEATH_IF_SUPPORTED(this->component.start(), "Assert:");
}

void UsartDriverTester::testSchedInBeforeStart() {
    REQUIREMENT(
        "SAMD21-UART-004: The UsartDriver shall poll the in-progress RX transfer on each rate group tick "
        "(a tick between configure() and start() is a no-op)");
    // Before start() the RX DMA channel holds no buffers. Reading it would
    // report a full buffer and forward garbage downstream.
    this->resetTest();
    this->configureHardware();

    this->setRxRemainingBytes(0);
    this->invoke_to_schedIn(0, 0);
    EXPECT_FALSE(this->invoke_to_activeIn(0, 0));

    ASSERT_from_dmaRxRead_SIZE(0);
    ASSERT_from_recv_SIZE(0);
}

void UsartDriverTester::testSendSyncBeforeStart() {
    REQUIREMENT(
        "SAMD21-UART-006: The UsartDriver shall provide synchronous blocking transmission for early boot "
        "diagnostics (usable once configure() returns, before start())");
    this->resetTest();
    this->configureHardware();

    U8 data[] = {0xCA, 0xFE};
    Fw::Buffer buffer(data, sizeof(data));
    Drv::ByteStreamStatus status = this->invoke_to_sendSync(0, buffer);

    ASSERT_EQ(status, Drv::ByteStreamStatus::OP_OK);
    ASSERT_EQ(this->stub().send_sync_count, 1U);
    ASSERT_EQ(this->stub().send_sync_sercom, SercomKind::SERCOM_0);
    ASSERT_EQ(this->stub().send_sync_size, sizeof(data));

    // The fatal path must not depend on any other component
    ASSERT_FROM_PORT_HISTORY_SIZE(0);
}

// ----------------------------------------------------------------------
// send() / TX path
// ----------------------------------------------------------------------

void UsartDriverTester::testSendNominal() {
    REQUIREMENT("SAMD21-UART-002: The UsartDriver shall use DMA for both transmission and reception");
    REQUIREMENT("SAMD21-UART-005: The UsartDriver shall queue TX requests with asynchronous completion");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    Fw::Buffer buffer(this->m_tx_data, 16);
    this->sendBuffer(buffer);

    // A single TX DMA transaction is submitted with the correct parameters
    ASSERT_from_dmaQueueOut_SIZE(1);
    ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(0).trigger, Samd21::Dma::TriggerSource::SERCOM0_TX);
    ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(0).destAddr, DATA_REGISTER_ADDRESS);
    ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(0).beat_count, 16U);
    ASSERT_TRUE(this->fromPortHistory_dmaQueueOut->at(0).incrementSource);
    ASSERT_FALSE(this->fromPortHistory_dmaQueueOut->at(0).incrementDestination);

    // No completion yet, so the buffer has not been returned
    ASSERT_from_sendReturnOut_SIZE(0);
}

void UsartDriverTester::testSendQueueFull() {
    REQUIREMENT(
        "SAMD21-UART-005: The UsartDriver shall queue TX requests with asynchronous completion (a full "
        "queue returns SEND_RETRY)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Fill the TX queue (depth USART_TX_BUFFER_N) without completing any
    for (U32 i = 0; i < UsartDriverConfig::USART_TX_BUFFER_N; i++) {
        Fw::Buffer buffer(this->m_tx_data, 8);
        this->sendBuffer(buffer);
    }
    ASSERT_from_dmaQueueOut_SIZE(UsartDriverConfig::USART_TX_BUFFER_N);
    ASSERT_from_sendReturnOut_SIZE(0);

    // One more send must be rejected immediately with SEND_RETRY
    Fw::Buffer overflow(this->m_tx_data, 8);
    this->sendBuffer(overflow);

    ASSERT_from_dmaQueueOut_SIZE(UsartDriverConfig::USART_TX_BUFFER_N);  // no new DMA request
    ASSERT_from_sendReturnOut_SIZE(1);
    ASSERT_EQ(this->fromPortHistory_sendReturnOut->at(0).status, Drv::ByteStreamStatus::SEND_RETRY);
}

void UsartDriverTester::testSendCompletion() {
    REQUIREMENT(
        "SAMD21-UART-005: The UsartDriver shall queue TX requests with asynchronous completion (the "
        "buffer is returned OP_OK from the main context)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    Fw::Buffer buffer(this->m_tx_data, 16);
    this->sendBuffer(buffer);

    // DMA signals completion in ISR context
    this->injectDmaReply(UsartDriver_DmaChannel::TX, Samd21::Dma::Status::OK, 0);

    // Signal is deferred; nothing returned until activeIn processes the queue
    ASSERT_from_sendReturnOut_SIZE(0);

    // One TX completion signal is queued, so activeIn does work and returns true
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    ASSERT_from_sendReturnOut_SIZE(1);
    ASSERT_EQ(this->fromPortHistory_sendReturnOut->at(0).status, Drv::ByteStreamStatus::OP_OK);
    ASSERT_EQ(this->fromPortHistory_sendReturnOut->at(0).buffer.getData(), this->m_tx_data);
}

void UsartDriverTester::testSendChannelError() {
    REQUIREMENT(
        "SAMD21-UART-002: The UsartDriver shall use DMA for transmission (an unrecoverable TX DMA bus "
        "error asserts)");
    // TX DMA bus errors are unrecoverable (invalid buffer pointer) and assert immediately
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Queue a TX buffer
    Fw::Buffer b0(this->m_tx_data, 8);
    this->sendBuffer(b0);

    // A DMA bus error indicates the driver handed the DMA an invalid buffer
    // pointer. This is an unrecoverable programming error, so the ISR asserts
    // immediately rather than deferring the failure to the signal queue.
    ASSERT_DEATH_IF_SUPPORTED(this->injectDmaReply(UsartDriver_DmaChannel::TX, Samd21::Dma::Status::BUS_ERROR, 8),
                              "Assert:");
}

// ----------------------------------------------------------------------
// sendSync()
// ----------------------------------------------------------------------

void UsartDriverTester::testSendSyncNominal() {
    REQUIREMENT(
        "SAMD21-UART-006: The UsartDriver shall provide synchronous blocking transmission for early boot "
        "diagnostics");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    U8 data[] = {0xDE, 0xAD, 0xBE, 0xEF};
    Fw::Buffer buffer(data, sizeof(data));

    Drv::ByteStreamStatus status = this->invoke_to_sendSync(0, buffer);

    ASSERT_EQ(status, Drv::ByteStreamStatus::OP_OK);
    ASSERT_EQ(this->stub().send_sync_count, 1U);
    ASSERT_EQ(this->stub().send_sync_sercom, SercomKind::SERCOM_0);
    ASSERT_EQ(this->stub().send_sync_size, sizeof(data));
    for (U32 i = 0; i < sizeof(data); i++) {
        ASSERT_EQ(this->stub().send_sync_data[i], data[i]);
    }

    // Sync path uses no DMA
    ASSERT_from_dmaQueueOut_SIZE(0);
}

// ----------------------------------------------------------------------
// RX path
// ----------------------------------------------------------------------

void UsartDriverTester::testSchedInNoData() {
    REQUIREMENT(
        "SAMD21-UART-004: The UsartDriver shall poll the in-progress RX transfer on each rate group tick "
        "(no new bytes yields no signal and no recv)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Full buffer remaining => zero bytes received
    this->setRxRemainingBytes(RX_BUFFER_SIZE);
    this->invoke_to_schedIn(0, 0);

    // schedIn only reads the DMA writeback; without new data nothing is recorded
    ASSERT_from_dmaRxRead_SIZE(1);

    // No downstream data and nothing pending, so activeIn does no work and
    // returns false.
    EXPECT_FALSE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(0);
}

void UsartDriverTester::testSchedInPartial() {
    REQUIREMENT(
        "SAMD21-UART-004: The UsartDriver shall poll the in-progress RX transfer on each rate group tick "
        "to extract partial RX frames");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // 10 bytes received into buffer A (remaining = SIZE - 10)
    const U16 received = 10;
    this->setRxRemainingBytes(RX_BUFFER_SIZE - received);
    this->invoke_to_schedIn(0, 0);
    // schedIn recorded a partial read, so activeIn forwards it and returns true
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    // The 10 fresh bytes are forwarded downstream from buffer A offset 0
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(0));
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), received);
    ASSERT_EQ(this->fromPortHistory_recv->at(0).status, Drv::ByteStreamStatus::OP_OK);
}

void UsartDriverTester::testSchedInRxOverflow() {
    REQUIREMENT(
        "SAMD21-UART-004: The UsartDriver shall detect a SERCOM RX hardware overflow on each rate group "
        "tick and count it in the rxOverflows telemetry channel");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Simulate a SERCOM RX overflow flagged by the hardware.
    this->stub().rx_overflow = true;
    this->setRxRemainingBytes(RX_BUFFER_SIZE);
    this->invoke_to_schedIn(0, 0);

    ASSERT_EQ(this->stub().rx_overflow_check_count, 1U);
    ASSERT_TLM_rxOverflows_SIZE(1);
    ASSERT_TLM_rxOverflows(0, 1U);
}

void UsartDriverTester::testSchedInSkipsWhileRxBusy() {
    REQUIREMENT(
        "SAMD21-UART-004: The UsartDriver shall poll the in-progress RX transfer on rate group ticks while RX "
        "is idle (a tick after a full-buffer completion skips the read)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // A buffer completed since the last tick: RX is streaming, so the partial read
    // (which suspends the RX DMA channel) is skipped
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 7);
    this->invoke_to_schedIn(0, 0);
    ASSERT_from_dmaRxRead_SIZE(0);

    // The full buffer is still delivered by its completion
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), RX_BUFFER_SIZE);

    // No completion since the previous tick: RX is idle again and the tail is read
    this->invoke_to_schedIn(0, 0);
    ASSERT_from_dmaRxRead_SIZE(1);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(2);
    ASSERT_EQ(this->recvBufferAddr(1), this->rxBufferAddr(1));
    ASSERT_EQ(this->fromPortHistory_recv->at(1).buffer.getSize(), 7U);
}

void UsartDriverTester::testRxPartialThenDone() {
    REQUIREMENT(
        "SAMD21-UART-003: The UsartDriver shall implement double-buffering for continuous RX (a partial read "
        "and the completion of the same buffer forward each byte exactly once)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Partial read of buffer A, then A completes before activeIn runs
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 20);
    this->invoke_to_schedIn(0, 0);
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);

    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    // The partial goes first, then the rest of A; together exactly one buffer
    ASSERT_from_recv_SIZE(2);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(0));
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), 20U);
    ASSERT_EQ(this->recvBufferAddr(1), this->rxBufferAddr(0) + 20);
    ASSERT_EQ(this->fromPortHistory_recv->at(1).buffer.getSize(), RX_BUFFER_SIZE - 20);
}

void UsartDriverTester::testRxPartialRacesDone() {
    REQUIREMENT(
        "SAMD21-UART-003: The UsartDriver shall implement double-buffering for continuous RX (a partial read "
        "that sees the next buffer is not applied to the completed one)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Drain 100 bytes of A
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 100);
    this->invoke_to_schedIn(0, 0);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    this->clearHistory();

    // A completed in hardware, but the completion interrupt is still pending when
    // schedIn reads the fill level: the read reports B's level (5) while the
    // completion count still names A. Nothing new for A, so nothing is recorded.
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 5);
    this->invoke_to_schedIn(0, 0);
    EXPECT_FALSE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(0);

    // The completion then arrives: the remainder of A is forwarded once
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(0) + 100);
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), RX_BUFFER_SIZE - 100);
}

void UsartDriverTester::testRxPartialAfterDone() {
    REQUIREMENT(
        "SAMD21-UART-003: The UsartDriver shall implement double-buffering for continuous RX (a partial read "
        "taken after a completion applies to the next buffer)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Drain all of A by partial reads, so its completion has nothing left to forward
    this->setRxRemainingBytes(0);
    this->invoke_to_schedIn(0, 0);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(1);
    this->clearHistory();

    // A completes, a tick is skipped as RX busy, then B's partial is read before
    // activeIn retires A: the partial carries B's completion count
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    this->invoke_to_schedIn(0, 0);
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 6);
    this->invoke_to_schedIn(0, 0);

    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    // A had no remainder, so only B's 6 bytes are forwarded, from the start of B
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(1));
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), 6U);
}

void UsartDriverTester::testRxBurstCompletions() {
    REQUIREMENT(
        "SAMD21-UART-007: The UsartDriver shall continue operating when RX data arrives faster than it is "
        "drained, discarding unread data and counting it in telemetry");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Many more completions than any queue depth arrive before activeIn runs.
    // The ISR only counts, so this must not assert.
    const U32 completions = 100;
    for (U32 i = 0; i < completions; i++) {
        this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    }

    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    // Only the last completed buffer is intact; the rest were overwritten by the DMA.
    // Buffer number 99 lives in m_rx[1].
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(1));
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), RX_BUFFER_SIZE);

    // Nothing left to do
    EXPECT_FALSE(this->invoke_to_activeIn(0, 0));

    // The dropped buffers are reported
    this->setRxRemainingBytes(RX_BUFFER_SIZE);
    this->invoke_to_schedIn(0, 0);
    ASSERT_TLM_rxOverruns_SIZE(1);
    ASSERT_TLM_rxOverruns(0, completions - 1);

    // Reception carries on in the right buffer: number 100 lives in m_rx[0]
    this->clearHistory();
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 3);
    this->invoke_to_schedIn(0, 0);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(0));
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), 3U);
}

void UsartDriverTester::testRxOverrunOneLap() {
    REQUIREMENT(
        "SAMD21-UART-007: The UsartDriver shall continue operating when RX data arrives faster than it is "
        "drained, discarding unread data and counting it in telemetry");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // A partial of A was read, then A and B both complete before activeIn runs:
    // the DMA is back in A, so A (and the stale partial of it) are lost; B is intact.
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 10);
    this->invoke_to_schedIn(0, 0);
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);

    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(1));
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), RX_BUFFER_SIZE);
}

void UsartDriverTester::testTxBurstCompletions() {
    REQUIREMENT(
        "SAMD21-UART-005: The UsartDriver shall queue TX requests with asynchronous completion (every queued "
        "buffer is returned in order)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Fill the TX queue and complete every transfer before activeIn runs
    for (U32 i = 0; i < UsartDriverConfig::USART_TX_BUFFER_N; i++) {
        Fw::Buffer buffer(this->m_tx_data + i, 1);
        this->sendBuffer(buffer);
    }
    for (U32 i = 0; i < UsartDriverConfig::USART_TX_BUFFER_N; i++) {
        this->injectDmaReply(UsartDriver_DmaChannel::TX, Samd21::Dma::Status::OK, 0);
    }

    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));
    ASSERT_from_sendReturnOut_SIZE(UsartDriverConfig::USART_TX_BUFFER_N);
    for (U32 i = 0; i < UsartDriverConfig::USART_TX_BUFFER_N; i++) {
        ASSERT_EQ(this->fromPortHistory_sendReturnOut->at(i).buffer.getData(), this->m_tx_data + i);
        ASSERT_EQ(this->fromPortHistory_sendReturnOut->at(i).status, Drv::ByteStreamStatus::OP_OK);
    }

    // A completion with no matching send is a programming error
    this->injectDmaReply(UsartDriver_DmaChannel::TX, Samd21::Dma::Status::OK, 0);
    ASSERT_DEATH_IF_SUPPORTED(this->invoke_to_activeIn(0, 0), "Assert:");
}

void UsartDriverTester::testNullBuffers() {
    REQUIREMENT(
        "SAMD21-UART-005: The UsartDriver shall queue TX requests with asynchronous completion (a null buffer "
        "is rejected)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    Fw::Buffer nullBuffer(nullptr, 4);
    ASSERT_DEATH_IF_SUPPORTED(this->invoke_to_send(0, nullBuffer), "Assert:");
    ASSERT_DEATH_IF_SUPPORTED(this->invoke_to_sendSync(0, nullBuffer), "Assert:");

    // An empty sync send is allowed
    Fw::Buffer empty(nullptr, 0);
    ASSERT_EQ(this->invoke_to_sendSync(0, empty), Drv::ByteStreamStatus::OP_OK);
}

void UsartDriverTester::testRxMultiplePartials() {
    REQUIREMENT(
        "SAMD21-UART-004: The UsartDriver shall poll the in-progress RX transfer on each rate group tick "
        "(repeated partials advance the buffer offset)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // First tick: 10 bytes
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 10);
    this->invoke_to_schedIn(0, 0);
    // A partial read was recorded, so activeIn forwards it and returns true
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    // Second tick: total 25 bytes => 15 new bytes at offset 10
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 25);
    this->invoke_to_schedIn(0, 0);
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    ASSERT_from_recv_SIZE(2);
    ASSERT_EQ(this->recvBufferAddr(1), this->rxBufferAddr(0) + 10);
    ASSERT_EQ(this->fromPortHistory_recv->at(1).buffer.getSize(), 15U);
}

void UsartDriverTester::testRxBufferDone() {
    REQUIREMENT(
        "SAMD21-UART-003: The UsartDriver shall implement double-buffering for continuous RX (a full "
        "buffer drains its remainder)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // RX DMA reports the buffer completely filled (0 remaining)
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    // The ISR counted a completed buffer, so activeIn drains it and returns true
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    // Entire buffer A is forwarded downstream
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(0));
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), RX_BUFFER_SIZE);
}

void UsartDriverTester::testRxBufferFlip() {
    REQUIREMENT(
        "SAMD21-UART-003: The UsartDriver shall implement double-buffering for continuous RX (the active "
        "buffer flips A->B->A on completion)");
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // Complete buffer A -> active flips to B
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    // The ISR counted a completed buffer, so activeIn drains it and returns true
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    // A partial on buffer B should now index into m_rx[1]
    this->setRxRemainingBytes(RX_BUFFER_SIZE - 4);
    this->invoke_to_schedIn(0, 0);  // first tick sees the completion: RX busy, skip the read
    this->invoke_to_schedIn(0, 0);  // RX idle since the last tick: read the partial
    // The second schedIn tick recorded a partial read, so activeIn returns true
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    ASSERT_from_recv_SIZE(2);
    ASSERT_EQ(this->recvBufferAddr(1), this->rxBufferAddr(1));
    ASSERT_EQ(this->fromPortHistory_recv->at(1).buffer.getSize(), 4U);

    // Complete buffer B -> active flips back to A
    this->clearHistory();
    this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::OK, 0);
    // The ISR counted a completed buffer, so activeIn drains it and returns true
    EXPECT_TRUE(this->invoke_to_activeIn(0, 0));

    // Remainder of B after the 4 already-processed bytes is forwarded
    ASSERT_from_recv_SIZE(1);
    ASSERT_EQ(this->recvBufferAddr(0), this->rxBufferAddr(1) + 4);
    ASSERT_EQ(this->fromPortHistory_recv->at(0).buffer.getSize(), RX_BUFFER_SIZE - 4);
}

void UsartDriverTester::testRecvReturnIn() {
    REQUIREMENT(
        "SAMD21-UART-003: The UsartDriver shall implement double-buffering for continuous RX (returned "
        "buffers stay in the DMA chain)");
    // recvReturnIn is a no-op; buffers stay in the DMA chain
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    Fw::Buffer buffer(this->m_tx_data, sizeof(this->m_tx_data));
    this->invoke_to_recvReturnIn(0, buffer);

    // No observable side effects
    ASSERT_from_dmaQueueOut_SIZE(0);
    ASSERT_from_recv_SIZE(0);
}

// ----------------------------------------------------------------------
// Unconfigured behavior
// ----------------------------------------------------------------------

void UsartDriverTester::testSchedInUnconfigured() {
    REQUIREMENT(
        "SAMD21-UART-004: The UsartDriver shall poll the in-progress RX transfer on each rate group tick "
        "(a tick before configure() is a no-op)");
    // schedIn before configure() is a safe no-op
    this->resetTest();

    this->invoke_to_schedIn(0, 0);

    // Never touched the DMA
    ASSERT_from_dmaRxRead_SIZE(0);
    ASSERT_from_recv_SIZE(0);
}

void UsartDriverTester::testActiveInUnconfigured() {
    REQUIREMENT(
        "SAMD21-UART-005: The UsartDriver shall queue TX requests with asynchronous completion (an "
        "activeIn tick before configure() delivers nothing)");
    // activeIn before configure() is a safe no-op; not configured, so it
    // does no work and must return false.
    this->resetTest();

    EXPECT_FALSE(this->invoke_to_activeIn(0, 0));

    ASSERT_from_sendReturnOut_SIZE(0);
    ASSERT_from_recv_SIZE(0);
}

// ----------------------------------------------------------------------
// Trigger-source mapping
// ----------------------------------------------------------------------

void UsartDriverTester::testTriggerSourceMapping() {
    REQUIREMENT(
        "SAMD21-UART-002: The UsartDriver shall use DMA for both transmission and reception (the correct "
        "DMA trigger is selected per SERCOM)");
    // Configure a fresh component on each SERCOM and confirm both the RX trigger
    // (requested during start()) and the TX trigger (requested during a
    // send()) match the SERCOM.
    const SercomKind::T sercoms[] = {SercomKind::SERCOM_0, SercomKind::SERCOM_1, SercomKind::SERCOM_2,
                                     SercomKind::SERCOM_3, SercomKind::SERCOM_4, SercomKind::SERCOM_5};
    const Samd21::Dma::TriggerSource::T expected_rx[] = {
        Samd21::Dma::TriggerSource::SERCOM0_RX, Samd21::Dma::TriggerSource::SERCOM1_RX,
        Samd21::Dma::TriggerSource::SERCOM2_RX, Samd21::Dma::TriggerSource::SERCOM3_RX,
        Samd21::Dma::TriggerSource::SERCOM4_RX, Samd21::Dma::TriggerSource::SERCOM5_RX};
    const Samd21::Dma::TriggerSource::T expected_tx[] = {
        Samd21::Dma::TriggerSource::SERCOM0_TX, Samd21::Dma::TriggerSource::SERCOM1_TX,
        Samd21::Dma::TriggerSource::SERCOM2_TX, Samd21::Dma::TriggerSource::SERCOM3_TX,
        Samd21::Dma::TriggerSource::SERCOM4_TX, Samd21::Dma::TriggerSource::SERCOM5_TX};

    for (U32 i = 0; i < 6; i++) {
        this->clearHistory();
        // Build a dedicated component + harness wiring for this SERCOM.
        UsartDriver comp("UsartDriverTrig");
        comp.init(0);
        // Wire the ports we need to observe (both RX and TX DMA channels share
        // the dmaQueueOut array port).
        comp.set_dmaQueueOut_OutputPort(UsartDriver_DmaChannel::RX,
                                        this->get_from_dmaQueueOut(UsartDriver_DmaChannel::RX));
        comp.set_dmaQueueOut_OutputPort(UsartDriver_DmaChannel::TX,
                                        this->get_from_dmaQueueOut(UsartDriver_DmaChannel::TX));
        comp.set_dmaRxCircular_OutputPort(0, this->get_from_dmaRxCircular(0));

        comp.configure(sercoms[i], UsartDriver::RxPinOut::PAD3, UsartDriver::TxPinOut::PAD0,
                       UsartDriver::ClockMode::INTERNAL, UsartDriver::CommunicationMode::ASYNC,
                       UsartDriver::BaudRate::BAUD_115200, UsartDriver::DataOrder::LSB_FIRST,
                       UsartDriver::DataBits::BITS_8, UsartDriver::StopBits::ONE, UsartDriver::Parity::NONE, 0,
                       this->m_rx_allocator, RX_BUFFER_SIZE);
        comp.start();

        // start() queues both RX buffers with the SERCOM's RX trigger
        ASSERT_from_dmaQueueOut_SIZE(2);
        ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(0).trigger, expected_rx[i]);
        ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(1).trigger, expected_rx[i]);

        // A send() requests a TX DMA transfer with the SERCOM's TX trigger
        Fw::Buffer buffer(this->m_tx_data, 4);
        comp.get_send_InputPort(0)->invoke(buffer);
        ASSERT_from_dmaQueueOut_SIZE(3);
        ASSERT_EQ(this->fromPortHistory_dmaQueueOut->at(2).trigger, expected_tx[i]);

        // Return the RX buffers so the next SERCOM's driver can take them
        comp.cleanup();
    }
}

void UsartDriverTester::testRxChannelError() {
    REQUIREMENT(
        "SAMD21-UART-002: The UsartDriver shall use DMA for reception (an unrecoverable RX DMA bus error "
        "asserts)");
    // RX DMA bus errors are unrecoverable (invalid buffer pointer) and assert immediately
    this->resetTest();
    this->configureStandard();
    this->clearHistory();

    // A DMA bus error on the RX channel means the DMA was pointed at an invalid
    // buffer address -- an unrecoverable programming error. The ISR asserts
    // immediately rather than attempting to recover the RX channel.
    ASSERT_DEATH_IF_SUPPORTED(this->injectDmaReply(UsartDriver_DmaChannel::RX, Samd21::Dma::Status::BUS_ERROR, 4),
                              "Assert:");
}

}  // namespace Samd21
