#include "bt/Bluetooth.h"

namespace bt {

#if defined(BLUEPUG_HAS_BLUEZ) && BLUEPUG_HAS_BLUEZ
std::unique_ptr<Backend> CreateBlueZBackend();
#endif
#if defined(BLUEPUG_HAS_WINRT) && BLUEPUG_HAS_WINRT
std::unique_ptr<Backend> CreateWinRTBackend();
#endif

std::unique_ptr<Backend> CreatePlatformBackend()
{
#if defined(BLUEPUG_HAS_BLUEZ) && BLUEPUG_HAS_BLUEZ
    return CreateBlueZBackend();
#elif defined(BLUEPUG_HAS_WINRT) && BLUEPUG_HAS_WINRT
    return CreateWinRTBackend();
#else
    return nullptr;
#endif
}

const char* PlatformBackendName()
{
#if defined(BLUEPUG_HAS_BLUEZ) && BLUEPUG_HAS_BLUEZ
    return "BlueZ";
#elif defined(BLUEPUG_HAS_WINRT) && BLUEPUG_HAS_WINRT
    return "WinRT";
#else
    return nullptr;
#endif
}

} // namespace bt
