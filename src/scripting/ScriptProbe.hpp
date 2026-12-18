#ifndef PETROLENGINE_SCRIPTPROBE_HPP
#define PETROLENGINE_SCRIPTPROBE_HPP

#include <functional>

namespace scripting {

    // A probe fired by an external watchdog when the main thread stalls. The script
    // backend installs its traceback hook through the probe; the installer is supplied
    // by the host so the script module does not depend on a concrete diagnostics system.
    using ScriptProbe = std::function<void()>;
    using ScriptProbeInstaller = std::function<void(ScriptProbe)>;

}

#endif // PETROLENGINE_SCRIPTPROBE_HPP
