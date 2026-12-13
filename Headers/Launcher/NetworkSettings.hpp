#pragma once

#include <mutex>
#include <string>
#include <utility>

#include <cpr/cpr.h>

namespace LauncherNetwork {
    struct ProxyConfiguration {
        bool enabled = false;
        std::string url;
    };

    inline std::mutex proxyConfigurationMutex;
    inline ProxyConfiguration proxyConfiguration;

    inline void SetProxyConfiguration(const bool enabled, std::string url) {
        std::lock_guard lock(proxyConfigurationMutex);
        proxyConfiguration.enabled = enabled;
        proxyConfiguration.url = std::move(url);
    }

    inline void ApplyProxy(cpr::Session& session) {
        std::lock_guard lock(proxyConfigurationMutex);
        if (!proxyConfiguration.enabled || proxyConfiguration.url.empty()) return;
        session.SetProxies(cpr::Proxies{
            {"http", proxyConfiguration.url},
            {"https", proxyConfiguration.url}
        });
    }
}
