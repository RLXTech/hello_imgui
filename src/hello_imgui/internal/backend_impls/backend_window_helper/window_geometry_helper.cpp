#include "window_geometry_helper.h"
#include "hello_imgui/internal/hello_imgui_ini_settings.h"

#include <vector>
#include <string>
#include <cassert>


namespace HelloImGui
{
    WindowGeometryHelper::WindowGeometryHelper(WindowGeometry &geometry, bool restoreLast, std::string windowGeometryIniFilename) :
        mGeometry(geometry), mRestoreLast(restoreLast), mWindowGeometryIniFilename(std::move(windowGeometryIniFilename))
        {}

    bool WindowGeometryHelper::HasInitialWindowSizeInfo() const
    {
        if (
            (mGeometry.windowSizeState == WindowSizeState::Maximized)
            || (mGeometry.fullScreenMode != FullScreenMode::NoFullScreen))
        {
            return true;
        }
        if (!mGeometry.sizeAuto)
            return true;
        if (mRestoreLast && HelloImGuiIniSettings::LoadLastRunWindowBounds(mWindowGeometryIniFilename).has_value())
            return true;

        return false;
    }

    ScreenBounds WindowGeometryHelper::AppWindowBoundsInitial(const std::vector<ScreenBounds>& allMonitorsWorkAreas)
    {
        // A sleeping desktop may temporarily expose no monitors. Keep saved windowed geometry
        // available and let the backend place the window until a work area is known.
        if (!allMonitorsWorkAreas.empty() &&
            static_cast<size_t>(mGeometry.monitorIdx) >= allMonitorsWorkAreas.size())
        {
            fprintf(stderr, "HelloImGui: could not use non existent monitor #%i!\n", mGeometry.monitorIdx);
            mGeometry.monitorIdx = 0;
        }

        if (!allMonitorsWorkAreas.empty() && mGeometry.windowSizeState == WindowSizeState::Maximized)
        {
            return allMonitorsWorkAreas[mGeometry.monitorIdx];
        }

        // Pass the requested size to the backend if it has to change the resolution.
        if (mGeometry.fullScreenMode != FullScreenMode::NoFullScreen)
        {
            return {DefaultScreenPosition, mGeometry.size};
        }

        std::optional<ScreenBounds> windowBoundsLastRun;
        if (mRestoreLast)
        {
            windowBoundsLastRun = HelloImGuiIniSettings::LoadLastRunWindowBounds(mWindowGeometryIniFilename);
        }

        // Auto-size measures widgets after creating a small initial window.
        const ScreenSize initialSize = mGeometry.sizeAuto ? ScreenSize{150, 150} : mGeometry.size;
        const auto windowSize = windowBoundsLastRun ? windowBoundsLastRun->size : initialSize;
        if (mGeometry.positionMode == WindowPositionMode::FromCoords)
        {
            return {mGeometry.position, windowSize};
        }
        if (windowBoundsLastRun)
        {
            return *windowBoundsLastRun;
        }
        if (allMonitorsWorkAreas.empty())
        {
            return {DefaultScreenPosition, windowSize};
        }
        return {allMonitorsWorkAreas[mGeometry.monitorIdx].WinPositionCentered(windowSize), windowSize};
    }

    SearchForMonitorResult SearchForMonitor(
        const std::vector<ScreenBounds>& monitorsWorkAreas, const AppWindowParams& appWindowParams)
    {
        SearchForMonitorResult r;

        const auto& geometry = appWindowParams.windowGeometry;

        bool isAnyFullScreen = (geometry.fullScreenMode != HelloImGui::FullScreenMode::NoFullScreen);

        //
        // Search for corresponding monitor
        // - Will set r.monitorIdx
        // - May set r.newPosition if out of bounds
        //
        if (isAnyFullScreen || (geometry.positionMode != WindowPositionMode::FromCoords))
        {
            r.monitorIdx = geometry.monitorIdx;
            assert((r.monitorIdx >= 0) && (r.monitorIdx < monitorsWorkAreas.size()));
        }
        else
        {
            // If position from coords, search for screen containing the window position
            int foundMonitorIdx = -1;
            assert(!monitorsWorkAreas.empty());
            auto& wantedPosition = geometry.position;
            for (size_t monitorIdx = 0; monitorIdx < monitorsWorkAreas.size(); ++monitorIdx)
            {
                auto workArea = monitorsWorkAreas[monitorIdx];
                if (workArea.Contains(wantedPosition))
                    foundMonitorIdx = (int)monitorIdx;
            }

            // If the given position is not on any screen, move the window to the primary screen
            if (foundMonitorIdx < 0)
            {
                auto workArea = monitorsWorkAreas[0];
                r.newPosition = workArea.position;
                foundMonitorIdx = 0;
            }

            r.monitorIdx = foundMonitorIdx;
        }

        return r;
    }



    ///////////////////////////////


    void WindowGeometryHelper::TrySetWindowSize(
        BackendApi::IBackendWindowHelper *backendWindowHelper, BackendApi::WindowPointer window, ImVec2 userWidgetsSize,
        std::function<void()> fnBeforeChangingWindowBounds)
    {
        int widgetsMargin = 6;

        auto screenSize = GetCurrentMonitorWorkArea(backendWindowHelper, window).size;

        auto computedSize = ScreenSize {
            std::min((int)userWidgetsSize.x + widgetsMargin, screenSize[0]),
            std::min((int)userWidgetsSize.y + widgetsMargin, screenSize[1])
        };

        auto windowBounds = backendWindowHelper->GetWindowBounds(window);
        windowBounds.size = computedSize;

        fnBeforeChangingWindowBounds();
        backendWindowHelper->SetWindowBounds(window, windowBounds);
    }

    // A work area is only meaningful for its own monitor list. Resolve it from one snapshot
    // so that removing a screen cannot leave an index pointing into another list.
    static std::optional<ScreenBounds> FindMonitorWorkArea(const WindowGeometry& geometry,
                                                           const std::vector<ScreenBounds>& areas,
                                                           const ScreenPosition& position)
    {
        if (areas.empty())
        {
            return std::nullopt;
        }
        if (geometry.fullScreenMode != FullScreenMode::NoFullScreen &&
            static_cast<size_t>(geometry.monitorIdx) < areas.size())
        {
            return areas[geometry.monitorIdx];
        }

        const ScreenBounds* closest = &areas.front();
        int minDistance = closest->DistanceFromPixel(position);
        for (const auto& area : areas)
        {
            if (area.Contains(position))
            {
                return area;
            }
            const int distance = area.DistanceFromPixel(position);
            if (distance < minDistance)
            {
                closest = &area;
                minDistance = distance;
            }
        }
        return *closest;
    }

    ScreenBounds WindowGeometryHelper::GetCurrentMonitorWorkArea(
        BackendApi::IBackendWindowHelper* backendWindowHelper, BackendApi::WindowPointer window)
    {
        const auto bounds = backendWindowHelper->GetWindowBounds(window);
        return FindMonitorWorkArea(mGeometry, backendWindowHelper->GetMonitorsWorkAreas(), bounds.position)
            .value_or(bounds);
    }

    void WindowGeometryHelper::EnsureWindowFitsMonitor(
        BackendApi::IBackendWindowHelper *backendWindowHelper, BackendApi::WindowPointer window,
        std::function<void()> fnBeforeChangingWindowBounds)
    {
        const auto currentWindowBounds = backendWindowHelper->GetWindowBounds(window);
        const auto area = FindMonitorWorkArea(
            mGeometry, backendWindowHelper->GetMonitorsWorkAreas(), currentWindowBounds.position);
        if (!area)
        {
            return;
        }
        auto currentMonitorWorkArea = *area;

#ifdef _WIN32
        currentMonitorWorkArea.position[1] += 35;  // Because windows are unmovable if their top edge if out of screen
        currentMonitorWorkArea.size[1] -= 35;  // Because the windows start bar is huge and not handled by glfwGetMonitorWorkarea
#endif

        auto currentWindowBoundsNew = currentMonitorWorkArea.EnsureWindowFitsThisMonitor(currentWindowBounds);
        if ( !(currentWindowBoundsNew == currentWindowBounds))
        {
            fnBeforeChangingWindowBounds();
            backendWindowHelper->SetWindowBounds(window, currentWindowBoundsNew);
        }
    }

    void WindowGeometryHelper::CenterWindowOnMonitor(
        BackendApi::IBackendWindowHelper* backendWindowHelper, BackendApi::WindowPointer window,
        std::function<void()> fnBeforeChangingWindowBounds)
    {
        ScreenBounds windowBounds = backendWindowHelper->GetWindowBounds(window);
        ScreenBounds currentMonitorWorkArea = GetCurrentMonitorWorkArea(backendWindowHelper, window);
        ScreenPosition newWindowPosition = currentMonitorWorkArea.WinPositionCentered(windowBounds.size);
        windowBounds.position = newWindowPosition;
        fnBeforeChangingWindowBounds();
        backendWindowHelper->SetWindowBounds(window, windowBounds);
    }
}
