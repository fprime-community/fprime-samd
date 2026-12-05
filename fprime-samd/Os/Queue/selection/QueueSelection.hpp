// ======================================================================
// \title fprime-samd/Os/Queue/selection/QueueSelection.hpp
// \brief selects the SAMD21 statically allocated FIFO implementation of Os::Queue
// ======================================================================
#ifndef CONFIG_QUEUESELECTION_HPP
#define CONFIG_QUEUESELECTION_HPP

#include <fprime-samd/Os/Queue/Queue.hpp>

namespace Os {
namespace Selected {
using Queue = Samd21::Queue;
}  // namespace Selected
}  // namespace Os

#endif  // CONFIG_QUEUESELECTION_HPP
