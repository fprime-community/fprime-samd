####
# F Prime CMakeLists.txt:
#
# SOURCES: list of source files (to be compiled)
# AUTOCODER_INPUTS: list of files to be passed to the autocoders
# DEPENDS: list of libraries that this module depends on
#
# More information in the F´ CMake API documentation:
# https://fprime.jpl.nasa.gov/latest/docs/reference/api/cmake/API/
#
####

register_fprime_library(
    AUTOCODER_INPUTS
        "${CMAKE_CURRENT_LIST_DIR}/SyncTmFramer.fpp"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/SyncTmFramer.cpp"
    DEPENDS
        Svc_Ccsds_Types
        Svc_Ccsds_Utils
        Utils_Hash
        fprime-samd_Svc_TmFrameLayout
)

### Unit Tests ###
register_fprime_ut(
    AUTOCODER_INPUTS
        "${CMAKE_CURRENT_LIST_DIR}/SyncTmFramer.fpp"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/test/ut/SyncTmFramerTestMain.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/test/ut/SyncTmFramerTester.cpp"
    DEPENDS
        STest
        Svc_Ccsds_Types
        Svc_Ccsds_Utils
        Utils_Hash
        fprime-samd_Svc_TmFrameLayout
    UT_AUTO_HELPERS
)
