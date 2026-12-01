// ======================================================================
// \title fprime-samd/Os/selection/ConsoleSelection.hpp
// \brief selects the SAMD21 implementation of Os::Console
// ======================================================================
#ifndef CONFIG_CONSOLESELECTION_HPP
#define CONFIG_CONSOLESELECTION_HPP

#include <fprime-samd/Os/Console.hpp>

namespace Os {
namespace Selected {
using Console = Samd21::StreamConsole;
}  // namespace Selected
}  // namespace Os

#endif  // CONFIG_CONSOLESELECTION_HPP
