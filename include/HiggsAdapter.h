#pragma once

#include "PCH.h"

#include "ActiveBookDetector.h"

namespace immersive_reading
{
    class ActiveBookDetector;
    class VrInput;
}

namespace HiggsPluginAPI
{
    struct IHiggsInterface001;
}

namespace immersive_reading::higgs
{
    bool Initialize(SKSE::PluginHandle pluginHandle,
        const SKSE::MessagingInterface* messagingInterface,
        ActiveBookDetector& detector,
        VrInput* vrInput);

    HiggsPluginAPI::IHiggsInterface001* GetInterface();
    ActiveBookDetector* GetActiveBookDetector();

    using PostVrikCallback = std::function<void()>;
    void RegisterPostVrikPostHiggsCallback(PostVrikCallback callback);
}