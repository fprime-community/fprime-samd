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
        "${CMAKE_CURRENT_LIST_DIR}/TmFramer.fpp"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/TmFramer.cpp"
  DEPENDS
      Svc_Ccsds_Types
      Svc_Ccsds_Utils
      fprime-samd_Drv_Types
      fprime-samd_Svc_TmFrameLayout
      fprime-samd_Svc_Types
      config-fprime-samd
)

### Unit Tests ###
register_fprime_ut(
    AUTOCODER_INPUTS
        "${CMAKE_CURRENT_LIST_DIR}/TmFramer.fpp"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/test/ut/TmFramerTestMain.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/test/ut/TmFramerTester.cpp"
    DEPENDS
        STest
        Svc_Ccsds_Types
        Svc_Ccsds_Utils
        fprime-samd_Drv_Types
        fprime-samd_Svc_TmFrameLayout
        fprime-samd_Svc_Types
    UT_AUTO_HELPERS
)
