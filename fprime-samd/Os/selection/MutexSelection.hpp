// ======================================================================
// \title fprime-samd/Os/selection/MutexSelection.hpp
// \brief selects the SAMD21 implementation of Os::Mutex
// ======================================================================
#ifndef CONFIG_MUTEXSELECTION_HPP
#define CONFIG_MUTEXSELECTION_HPP

#include <fprime-samd/Os/Mutex.hpp>

namespace Os {
namespace Selected {
using Mutex = Samd21::Mutex;
}  // namespace Selected
}  // namespace Os

#endif  // CONFIG_MUTEXSELECTION_HPP
