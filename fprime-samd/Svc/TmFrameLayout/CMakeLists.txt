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

# Header-only: frame layout shared by Samd21::TmFramer and Samd21::SyncTmFramer
register_fprime_library(
    HEADERS
        "${CMAKE_CURRENT_LIST_DIR}/TmFrameLayout.hpp"
    DEPENDS
        Svc_Ccsds_Types
        Svc_Ccsds_Utils
    INTERFACE
)
