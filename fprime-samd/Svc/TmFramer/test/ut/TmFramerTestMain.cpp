// ======================================================================
// \title  TmFramerTestMain.cpp
// \brief  cpp file for TmFramer component test main function
// ======================================================================

#include "STest/Random/Random.hpp"
#include "STest/testing.hpp"
#include "TmFramerTester.hpp"

// The Links tests use links 0 and 1. They are skipped, before the tester touches any
// per-link array, when the configuration has fewer links (the library default is 1).
#define REQUIRE_TWO_LINKS()                                                                                      \
    if (Samd21::TmFramer::NUM_LINKS < 2) {                                                                       \
        GTEST_SKIP() << "needs Samd21.TmFramerConfig.NUM_LINKS >= 2 (configured " << Samd21::TmFramer::NUM_LINKS \
                     << ")";                                                                                     \
    }

TEST(Nominal, NominalFraming) {
    Samd21::TmFramerTester tester;
    tester.testNominalFraming();
}

TEST(Nominal, MultiPacketAccumulation) {
    Samd21::TmFramerTester tester;
    tester.testMultiPacketAccumulation();
}

TEST(Nominal, DeadZoneAvoidance) {
    Samd21::TmFramerTester tester;
    tester.testDeadZoneAvoidance();
}

TEST(Nominal, BufferOverflow) {
    Samd21::TmFramerTester tester;
    tester.testBufferOverflow();
}

TEST(Nominal, DoubleBufferLifecycle) {
    Samd21::TmFramerTester tester;
    tester.testDoubleBufferLifecycle();
}

TEST(OffNominal, Backpressure) {
    Samd21::TmFramerTester tester;
    tester.testBackpressure();
}

TEST(Nominal, SchedInFlush) {
    Samd21::TmFramerTester tester;
    tester.testSchedInFlush();
}

TEST(Nominal, PerApidSequenceCounts) {
    Samd21::TmFramerTester tester;
    tester.testPerApidSequenceCounts();
}

TEST(Nominal, FrameCountWrapAround) {
    Samd21::TmFramerTester tester;
    tester.testFrameCountWrapAround();
}

TEST(OffNominal, UnexpectedBufferReturn) {
    Samd21::TmFramerTester tester;
    tester.testUnexpectedBufferReturn();
}

TEST(OffNominal, ApidTrackingOverflow) {
    Samd21::TmFramerTester tester;
    tester.testApidTrackingOverflow();
}

TEST(Nominal, BufferPacketMatchesComPacket) {
    Samd21::TmFramerTester tester;
    tester.testBufferPacketMatchesComPacket();
}

TEST(Nominal, BufferPacketFillsFrame) {
    Samd21::TmFramerTester tester;
    tester.testBufferPacketFillsFrame();
}

TEST(OffNominal, BufferPacketTooLarge) {
    Samd21::TmFramerTester tester;
    tester.testBufferPacketTooLarge();
}

TEST(OffNominal, BufferPacketDeadZone) {
    Samd21::TmFramerTester tester;
    tester.testBufferPacketDeadZone();
}

TEST(OffNominal, BufferPacketBackpressure) {
    Samd21::TmFramerTester tester;
    tester.testBufferPacketBackpressure();
}

TEST(OffNominal, ComPacketTooShort) {
    Samd21::TmFramerTester tester;
    tester.testComPacketTooShort();
}

TEST(OffNominal, BufferPacketTooShort) {
    Samd21::TmFramerTester tester;
    tester.testBufferPacketTooShort();
}

TEST(OffNominal, FullFrameBeforeConnected) {
    Samd21::TmFramerTester tester(false);
    tester.testFullFrameBeforeConnected();
}

TEST(Links, PerLinkRouting) {
    REQUIRE_TWO_LINKS();
    Samd21::TmFramerTester tester;
    tester.testPerLinkRouting();
}

TEST(Links, LinkChangeClosesFrame) {
    REQUIRE_TWO_LINKS();
    Samd21::TmFramerTester tester;
    tester.testLinkChangeClosesFrame();
}

TEST(Links, PerLinkCounts) {
    REQUIRE_TWO_LINKS();
    Samd21::TmFramerTester tester;
    tester.testPerLinkCounts();
}

TEST(Links, HoldUntilPermitted) {
    REQUIRE_TWO_LINKS();
    Samd21::TmFramerTester tester;
    tester.testHoldUntilPermitted();
}

TEST(Links, HeldLinkCannotBlockOthers) {
    REQUIRE_TWO_LINKS();
    Samd21::TmFramerTester tester;
    tester.testHeldLinkCannotBlockOthers();
}

TEST(Links, HeldFramesKeepOrder) {
    REQUIRE_TWO_LINKS();
    Samd21::TmFramerTester tester;
    tester.testHeldFramesKeepOrder();
}

TEST(Links, UnconnectedLinkHolds) {
    REQUIRE_TWO_LINKS();
    Samd21::TmFramerTester tester(false);
    tester.testUnconnectedLinkHolds();
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    STest::Random::seed();
    return RUN_ALL_TESTS();
}
