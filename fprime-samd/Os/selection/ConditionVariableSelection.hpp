// ======================================================================
// \title fprime-samd/Os/selection/ConditionVariableSelection.hpp
// \brief selects the SAMD21 implementation of Os::ConditionVariable
// ======================================================================
#ifndef CONFIG_CONDITIONVARIABLESELECTION_HPP
#define CONFIG_CONDITIONVARIABLESELECTION_HPP

#include <fprime-samd/Os/ConditionVariable.hpp>

namespace Os {
namespace Selected {
using ConditionVariable = Stub::Mutex::StubConditionVariable;
}  // namespace Selected
}  // namespace Os

#endif  // CONFIG_CONDITIONVARIABLESELECTION_HPP
