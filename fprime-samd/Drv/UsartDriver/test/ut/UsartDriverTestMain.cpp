// ======================================================================
// \title  UsartDriverTestMain.cpp
// \author tumbar
// \brief  cpp file for UsartDriver component test main function
// ======================================================================

#include "Fw/Test/UnitTest.hpp"
#include "STest/Random/Random.hpp"
#include "fprime-samd/Drv/UsartDriver/test/ut/UsartDriverTester.hpp"

// ----------------------------------------------------------------------
// configure()
// ----------------------------------------------------------------------

TEST(Configure, Nominal) {
    COMMENT("configure() programs the SERCOM once and makes no port calls");
    Samd21::UsartDriverTester tester;
    tester.testConfigureNominal();
}

TEST(Configure, AllParameters) {
    COMMENT("configure() forwards every format parameter to the HAL");
    Samd21::UsartDriverTester tester;
    tester.testConfigureAllParameters();
}

TEST(Configure, Twice) {
    COMMENT("a second configure() asserts");
    Samd21::UsartDriverTester tester;
    tester.testConfigureTwice();
}

TEST(Configure, RxBufferSize) {
    COMMENT("configure() uses the supplied RX memory and per-buffer size");
    Samd21::UsartDriverTester tester;
    tester.testConfigureRxBufferSize();
}

TEST(Configure, AllocatorTooSmall) {
    COMMENT("configure() asserts when the allocator cannot supply both RX buffers");
    Samd21::UsartDriverTester tester;
    tester.testConfigureAllocatorTooSmall();
}

TEST(Configure, ZeroRxBufferSize) {
    COMMENT("configure() asserts on a zero RX buffer size");
    Samd21::UsartDriverTester tester;
    tester.testConfigureZeroRxBufferSize();
}

TEST(Configure, Cleanup) {
    COMMENT("cleanup() returns the RX buffers to the allocator, and is a no-op otherwise");
    Samd21::UsartDriverTester tester;
    tester.testCleanup();
}

// ----------------------------------------------------------------------
// start()
// ----------------------------------------------------------------------

TEST(Start, Nominal) {
    COMMENT("start() announces readiness without reprogramming the SERCOM");
    Samd21::UsartDriverTester tester;
    tester.testStartNominal();
}

TEST(Start, QueuesRxBuffers) {
    COMMENT("start() primes both RX buffers into the RX DMA channel");
    Samd21::UsartDriverTester tester;
    tester.testStartQueuesRxBuffers();
}

TEST(Start, BeforeConfigure) {
    COMMENT("start() before configure() asserts");
    Samd21::UsartDriverTester tester;
    tester.testStartBeforeConfigure();
}

TEST(Start, Twice) {
    COMMENT("a second start() asserts rather than re-queueing the RX buffers");
    Samd21::UsartDriverTester tester;
    tester.testStartTwice();
}

TEST(Start, SchedInBeforeStart) {
    COMMENT("schedIn between configure() and start() does not read the empty RX DMA channel");
    Samd21::UsartDriverTester tester;
    tester.testSchedInBeforeStart();
}

TEST(Start, SendSyncBeforeStart) {
    COMMENT("sendSync works after configure() alone, for early fatal reporting");
    Samd21::UsartDriverTester tester;
    tester.testSendSyncBeforeStart();
}

// ----------------------------------------------------------------------
// send() / TX path
// ----------------------------------------------------------------------

TEST(Send, Nominal) {
    COMMENT("send() enqueues a TX DMA transaction with correct descriptors");
    Samd21::UsartDriverTester tester;
    tester.testSendNominal();
}

TEST(Send, QueueFull) {
    COMMENT("send() returns SEND_RETRY once the TX queue is full");
    Samd21::UsartDriverTester tester;
    tester.testSendQueueFull();
}

TEST(Send, Completion) {
    COMMENT("TX DMA completion returns the buffer OP_OK via activeIn");
    Samd21::UsartDriverTester tester;
    tester.testSendCompletion();
}

TEST(Send, ChannelError) {
    COMMENT("TX DMA bus error asserts (invalid buffer pointer handed to DMA)");
    Samd21::UsartDriverTester tester;
    tester.testSendChannelError();
}

// ----------------------------------------------------------------------
// sendSync()
// ----------------------------------------------------------------------

TEST(SendSync, Nominal) {
    COMMENT("sendSync() transmits synchronously through the HAL with no DMA");
    Samd21::UsartDriverTester tester;
    tester.testSendSyncNominal();
}

// ----------------------------------------------------------------------
// RX path
// ----------------------------------------------------------------------

TEST(Rx, SchedInNoData) {
    COMMENT("schedIn with no new bytes forwards nothing downstream");
    Samd21::UsartDriverTester tester;
    tester.testSchedInNoData();
}

TEST(Rx, SchedInPartial) {
    COMMENT("schedIn forwards newly-received bytes and emits RxPartial");
    Samd21::UsartDriverTester tester;
    tester.testSchedInPartial();
}

TEST(Rx, SchedInRxOverflow) {
    COMMENT("schedIn detects a SERCOM RX overflow and counts it in telemetry");
    Samd21::UsartDriverTester tester;
    tester.testSchedInRxOverflow();
}

TEST(Rx, MultiplePartials) {
    COMMENT("successive partials advance the processed offset");
    Samd21::UsartDriverTester tester;
    tester.testRxMultiplePartials();
}

TEST(Rx, BufferDone) {
    COMMENT("a completed RX buffer forwards the full buffer and emits RxFull");
    Samd21::UsartDriverTester tester;
    tester.testRxBufferDone();
}

TEST(Rx, BufferFlip) {
    COMMENT("the active RX buffer flips A->B->A on completion");
    Samd21::UsartDriverTester tester;
    tester.testRxBufferFlip();
}

TEST(Rx, RecvReturnIn) {
    COMMENT("recvReturnIn is a no-op; buffers remain owned by the DMA");
    Samd21::UsartDriverTester tester;
    tester.testRecvReturnIn();
}

TEST(Rx, ChannelError) {
    COMMENT("RX DMA bus error asserts (invalid buffer pointer handed to DMA)");
    Samd21::UsartDriverTester tester;
    tester.testRxChannelError();
}

// ----------------------------------------------------------------------
// Unconfigured behavior
// ----------------------------------------------------------------------

TEST(Rx, SchedInSkipsWhileRxBusy) {
    Samd21::UsartDriverTester tester;
    tester.testSchedInSkipsWhileRxBusy();
}

TEST(Rx, PartialThenDone) {
    Samd21::UsartDriverTester tester;
    tester.testRxPartialThenDone();
}

TEST(Rx, PartialRacesDone) {
    Samd21::UsartDriverTester tester;
    tester.testRxPartialRacesDone();
}

TEST(Rx, PartialAfterDone) {
    Samd21::UsartDriverTester tester;
    tester.testRxPartialAfterDone();
}

TEST(Rx, BurstCompletions) {
    Samd21::UsartDriverTester tester;
    tester.testRxBurstCompletions();
}

TEST(Rx, OverrunOneLap) {
    Samd21::UsartDriverTester tester;
    tester.testRxOverrunOneLap();
}

TEST(Send, BurstCompletions) {
    Samd21::UsartDriverTester tester;
    tester.testTxBurstCompletions();
}

TEST(Send, NullBuffers) {
    Samd21::UsartDriverTester tester;
    tester.testNullBuffers();
}

TEST(Unconfigured, SchedIn) {
    COMMENT("schedIn before configure() is a safe no-op");
    Samd21::UsartDriverTester tester;
    tester.testSchedInUnconfigured();
}

TEST(Unconfigured, ActiveIn) {
    COMMENT("activeIn before configure() is a safe no-op");
    Samd21::UsartDriverTester tester;
    tester.testActiveInUnconfigured();
}

// ----------------------------------------------------------------------
// Trigger-source mapping
// ----------------------------------------------------------------------

TEST(TriggerSource, Mapping) {
    COMMENT("each SERCOM maps to its matching RX DMA trigger source");
    Samd21::UsartDriverTester tester;
    tester.testTriggerSourceMapping();
}

int main(int argc, char** argv) {
    STest::Random::seed();
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
