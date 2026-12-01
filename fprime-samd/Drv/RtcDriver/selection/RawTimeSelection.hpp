// ======================================================================
// \title fprime-samd/Drv/RtcDriver/selection/RawTimeSelection.hpp
// \brief selects the SAMD21 implementation of Os::RawTime
// ======================================================================
#ifndef CONFIG_RAWTIMESELECTION_HPP
#define CONFIG_RAWTIMESELECTION_HPP

#include <fprime-samd/Drv/RtcDriver/RawTime.hpp>

namespace Os {
namespace Selected {
using RawTime = Samd21::RawTime;
}  // namespace Selected
}  // namespace Os

#endif  // CONFIG_RAWTIMESELECTION_HPP
