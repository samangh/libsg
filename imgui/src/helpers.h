#pragma once

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <vector>

/**
 * Whether any secondary platform window (a window dragged out of the main one, with
 * ImGuiConfigFlags_ViewportsEnable) is showing.
 */
inline bool is_secondary_window_shown() {
    /* Viewports[0] is always the main viewport. Those windows are drawn by this same loop, so it
     * must keep running for them even while the main  window is minimised. */
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
    for (int i = 1; i < platform_io.Viewports.Size; ++i)
    {
        ImGuiViewport* viewport = platform_io.Viewports[i];

        /* no platform window yet - nothing is on screen for this viewport */
        if (!viewport->PlatformWindowCreated)
            continue;

        /* ask the backend rather than reading ImGuiViewportFlags_IsMinimized: that flag is only
         * refreshed by UpdatePlatformWindows(), which the caller skips while it is parked on this
         * function returning false, so a cached flag could never change and the loop would never
         * wake up again. A backend without the query is treated as showing, as parking the loop on
         * a window we cannot ask about risks freezing it. */
        if (platform_io.Platform_GetWindowMinimized && platform_io.Platform_GetWindowMinimized(viewport))
            continue;

        return true;
    }
    return false;
}

/**
 * Holds a secondary window's close request briefly, and drops it if the main window is asked to
 * close too: the taskbar's "Close all windows" (or a dock's Quit) closes every window, and the app
 * may still cancel the quit.
 */
class close_request_hold {
  public:
    /** Call after polling the events, before the frame. */
    void update(bool main_close_requested) {
        const auto now = clock::now();
        if (main_close_requested) {
            m_main_close = now;
            m_held.clear();
        }

        ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
        for (int i = 1; i < platform_io.Viewports.Size; ++i) {
            ImGuiViewport* viewport = platform_io.Viewports[i];
            if (!viewport->PlatformRequestClose)
                continue;
            viewport->PlatformRequestClose = false;
            const bool held = std::ranges::any_of(m_held, [&](const request& r) { return r.id == viewport->ID; });
            if (!held && now - m_main_close > hold)
                m_held.push_back({viewport->ID, now});
        }

        std::erase_if(m_held, [&](const request& r) {
            if (now - r.time < hold)
                return false;
            if (ImGuiViewport* viewport = ImGui::FindViewportByID(r.id))
                viewport->PlatformRequestClose = true;
            return true;
        });
    }

  private:
    using clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds hold{200};

    struct request {
        ImGuiID id;
        clock::time_point time;
    };
    std::vector<request> m_held;
    clock::time_point m_main_close{};
};
