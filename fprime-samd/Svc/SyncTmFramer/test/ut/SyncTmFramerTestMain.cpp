// ======================================================================
// \title  SyncTmFramerTestMain.cpp
// \brief  cpp file for SyncTmFramer component test main function
// ======================================================================

#include "STest/Random/Random.hpp"
#include "fprime-samd/Svc/SyncTmFramer/test/ut/SyncTmFramerTester.hpp"

TEST(Nominal, testFrameLayout) {
    Samd21::SyncTmFramerTester tester;
    tester.testFrameLayout();
}

TEST(Nominal, testPacketSizes) {
    Samd21::SyncTmFramerTester tester;
    tester.testPacketSizes();
}

TEST(Nominal, testGroundDeframes) {
    Samd21::SyncTmFramerTester tester;
    tester.testGroundDeframes();
}

TEST(Nominal, testCounts) {
    Samd21::SyncTmFramerTester tester;
    tester.testCounts();
}

TEST(Nominal, testDrvConnectedNoOp) {
    Samd21::SyncTmFramerTester tester;
    tester.testDrvConnectedNoOp();
}

TEST(OffNominal, testRejectedSizes) {
    Samd21::SyncTmFramerTester tester;
    tester.testRejectedSizes();
}

TEST(OffNominal, testDriverErrorIgnored) {
    Samd21::SyncTmFramerTester tester;
    tester.testDriverErrorIgnored();
}

TEST(OffNominal, testUnconnected) {
    Samd21::SyncTmFramerTester tester;
    tester.testUnconnected();
}

int main(int argc, char** argv) {
    // Seed random number generator for STest
    STest::Random::seed();

    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
