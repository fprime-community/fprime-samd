####
# fprime-samd/Os/Queue/CMakeLists.txt:
#
# Statically allocated FIFO Os::Queue. Not restricted to the Samd21 platform so the unit tests can run natively
# (fprime-samd_Drv_Types supplies a stub CriticalSection there).
####
register_fprime_module(
      Os_Queue_Samd21_Implementation
    SOURCES
      "${CMAKE_CURRENT_LIST_DIR}/Queue.cpp"
    HEADERS
      "${CMAKE_CURRENT_LIST_DIR}/Queue.hpp"
    DEPENDS
      Fw_Types
      fprime-samd_Drv_Types
      fprime-samd_Svc_StaticMallocator
      config-fprime-samd
)
# Choosing the implementation places selection/QueueSelection.hpp at config/QueueSelection.hpp, which selects it at
# compile time
register_fprime_implementation(
    Os_Queue_Samd21
  IMPLEMENTS
    Os_Queue
  INTERFACE
  CONFIGURATION_HEADERS
    "${CMAKE_CURRENT_LIST_DIR}/selection/QueueSelection.hpp"
)
# Choosing the implementation links the module holding its code
target_link_libraries(Os_Queue_Samd21 INTERFACE Os_Queue_Samd21_Implementation)
# Deployments recurse FPRIME_DEPENDENCIES to find their modules: the generator expression above is not one
append_list_property(Os_Queue_Samd21_Implementation TARGET Os_Queue_Samd21 PROPERTY FPRIME_DEPENDENCIES)

register_fprime_ut(
    Samd21QueueTest
  SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/test/ut/Samd21QueueTests.cpp"
  DEPENDS
    Fw_Types
    config-fprime-samd
    Os_Queue_Samd21_Implementation
)
