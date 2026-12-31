"""Add the core FS include directory for Arduino-ESP32 3.3.13's USB library.

The 3.3.13 USB library ships a USB-host MSC transport (`USBMSCFS.h`) that includes
`FS.h`. Its `library.properties` declares `depends=FS`, but PlatformIO's dependency
finder does not propagate the core FS include path to the USB library compile, so
the framework's own `USBHostMSC.cpp`/`USBMSCFS.cpp` fail to find the header. Add the
include path explicitly; the library itself stays unmodified.
"""

Import("env")
import os

framework_dir = env.PioPlatform().get_package_dir("framework-arduinoespressif32")
env.Append(CPPPATH=[os.path.join(framework_dir, "libraries", "FS", "src")])
