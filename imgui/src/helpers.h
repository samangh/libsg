#pragma once

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>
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
 * Keeps secondary windows open when a "close all" is cancelled.
 *
 * The taskbar's "Close all windows" asks every window to close at once. The main window's close
 * goes to the app, which may cancel it (e.g. "Save changes?" -> Cancel), but ImGui closes the
 * secondary windows straight away, so they are lost anyway.
 *
 * So a secondary window's close is held for a moment, and dropped if the main window is asked to
 * close within that time. A secondary window closed on its own closes after the short delay.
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

        /* a close request this near the main window's is part of a close-all: drop it */
        const bool close_all = m_main_close.has_value() && (now - m_main_close.value() <= hold);

        ImVector<ImGuiViewport*>& viewports = ImGui::GetPlatformIO().Viewports;
        for (int i = 1; i < viewports.Size; ++i) {
            ImGuiViewport* viewport = viewports[i];
            if (!std::exchange(viewport->PlatformRequestClose, false) || close_all)
                continue;
            if (m_held.empty())
                m_release = now + hold;
            if (std::ranges::find(m_held, viewport->ID) == m_held.end())
                m_held.push_back(viewport->ID);
        }

        /* nothing cancelled them: hand them back to ImGui, all together */
        if (!m_held.empty() && now >= m_release) {
            for (ImGuiID id : m_held)
                if (ImGuiViewport* viewport = ImGui::FindViewportByID(id))
                    viewport->PlatformRequestClose = true;
            m_held.clear();
        }
    }

  private:
    using clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds hold{200};

    std::vector<ImGuiID> m_held;
    clock::time_point m_release;
    std::optional<clock::time_point> m_main_close;
};
