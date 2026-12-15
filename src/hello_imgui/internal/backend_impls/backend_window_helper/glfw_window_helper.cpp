#ifdef HELLOIMGUI_USE_GLFW3
#include "glfw_window_helper.h"
#include "window_geometry_helper.h"
#include "GLFW/glfw3.h"


namespace HelloImGui { namespace BackendApi
{
    std::function<void()> gRenderCallbackDuringResize_Glfw;

    static void FramebufferSizeCallback(GLFWwindow*, int width, int height)
    {
        // Not used, since WindowSizeCallback is called right after.
    }
    static void WindowSizeCallback(GLFWwindow* window, int width, int height)
    {
        // See https://github.com/pthom/hello_imgui/issues/112
        // This may trigger a reentrant call to
        //    AbstractRunner::CreateFramesAndRender()
        // By default, this is disabled.
        // See pref AppWindowParams.repaintDuringResize_GotchaReentrantRepaint
        if (gRenderCallbackDuringResize_Glfw)
            gRenderCallbackDuringResize_Glfw();
    }

    // Use the same list of native monitors for the work areas and the fullscreen target.
    // Handles are borrowed from GLFW and only used during this enumeration or window creation.
    static std::vector<ScreenBounds> MonitorWorkAreas(GLFWmonitor* const* monitors, int count)
    {
        std::vector<ScreenBounds> areas;
        for (int index = 0; index < count; ++index)
        {
            ScreenBounds bounds;
            glfwGetMonitorWorkarea(
                monitors[index], &bounds.position[0], &bounds.position[1], &bounds.size[0], &bounds.size[1]);
#ifdef _WIN32
            // Account for the difference in GLFW and SDL window positions.
            bounds.position[1] += 12;
            bounds.size[1] -= 12;
#endif
            areas.push_back(bounds);
        }
        return areas;
    }

    WindowPointer GlfwWindowHelper::CreateWindow(AppWindowParams &appWindowParams, const BackendOptions& backendOptions,
                                                 std::function<void()> renderCallbackDuringResize)
    {
        gRenderCallbackDuringResize_Glfw = renderCallbackDuringResize;

        auto& geometry = appWindowParams.windowGeometry;
        auto& windowSize = geometry.size;
        auto& windowPosition = geometry.position;
        GLFWmonitor* monitor = nullptr;

        // A windowed GLFW window needs no physical monitor. A sleeping Mac can report zero
        // displays even though the window server and the rendering context are available.
        int count = 0;
        auto** monitors = glfwGetMonitors(&count);
        const auto areas = MonitorWorkAreas(monitors, count);
        const ScreenBounds* workArea = nullptr;
        if (!areas.empty())
        {
            if (static_cast<size_t>(geometry.monitorIdx) >= areas.size())
            {
                geometry.monitorIdx = 0;
            }
            const auto selection = SearchForMonitor(areas, appWindowParams);
            workArea = &areas[selection.monitorIdx];
            if (selection.newPosition)
            {
                windowPosition = *selection.newPosition;
            }

            if (!geometry.sizeAuto)
            {
                ForDim2(dim)
                {
                    if (windowSize[dim] > workArea->size[dim])
                    {
                        windowSize[dim] = workArea->size[dim];
                    }
                }
            }
        }
        else
        {
            geometry.fullScreenMode = FullScreenMode::NoFullScreen;
        }

        if (geometry.fullScreenMode == FullScreenMode::FullMonitorWorkArea)
        {
            windowSize = workArea->size;
            windowPosition = workArea->position;
        }
        else if (geometry.fullScreenMode != FullScreenMode::NoFullScreen)
        {
            monitor = monitors[geometry.monitorIdx];
            if (monitor && geometry.fullScreenMode == FullScreenMode::FullScreenDesktopResolution)
            {
                const auto* mode = glfwGetVideoMode(monitor);
                if (mode)
                {
                    glfwWindowHint(GLFW_RED_BITS, mode->redBits);
                    glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
                    glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
                    glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
                    windowSize = {mode->width, mode->height};
                }
                else
                {
                    monitor = nullptr;
                }
            }
            if (!monitor)
            {
                geometry.fullScreenMode = FullScreenMode::NoFullScreen;
            }
        }

        // info.backend3DMode: not handled here

        // Note: This is RenderingCallbacks_Impl_Hint_WindowingBackend
        if (backendOptions.rendererBackendType != RendererBackendType::OpenGL3)
        {
            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        }

        glfwWindowHint(GLFW_DECORATED, appWindowParams.borderless ? GLFW_FALSE : GLFW_TRUE);
        glfwWindowHint(GLFW_RESIZABLE, appWindowParams.resizable ? GLFW_TRUE : GLFW_FALSE);
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);

        // GLFW_SCALE_TO_MONITOR is set to false: we set manually the window size in screen coordinates,
        // then AbstractRunner::MakeWindowSizeRelativeTo96Ppi_IfRequired() may resize the window at the second frame
        // (depending on the monitor on which it is placed)
        glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_FALSE);

        auto* window = glfwCreateWindow(
            windowSize[0], windowSize[1], appWindowParams.windowTitle.c_str(), monitor, nullptr);
        if (window == nullptr)
        {
            BACKEND_THROW("BackendGlfw::CreateWindow / glfwCreateWindow failed");
        }

        if (geometry.windowSizeState == WindowSizeState::Minimized)
        {
            glfwIconifyWindow(window);
        }
        else if (geometry.windowSizeState == WindowSizeState::Maximized)
        {
            glfwMaximizeWindow(window);
        }

        const auto positionMode = geometry.positionMode;
        if (positionMode == WindowPositionMode::FromCoords ||
            geometry.fullScreenMode == FullScreenMode::FullMonitorWorkArea)
        {
            glfwSetWindowPos(window, windowPosition[0], windowPosition[1]);
            // We need to set the size again in case we changed monitor.
            glfwSetWindowSize(window, windowSize[0], windowSize[1]);
        }
        else if (workArea && positionMode == WindowPositionMode::MonitorCenter &&
                 geometry.fullScreenMode == FullScreenMode::NoFullScreen)
        {
            const auto centeredPosition = workArea->WinPositionCentered(windowSize);
            glfwSetWindowPos(window, centeredPosition[0], centeredPosition[1]);
            glfwSetWindowSize(window, windowSize[0], windowSize[1]);
        }

        glfwGetWindowSize(window, &windowSize[0], &windowSize[1]);
        glfwGetWindowPos(window, &windowPosition[0], &windowPosition[1]);

        glfwSetWindowSizeCallback(window, WindowSizeCallback);
        glfwSetFramebufferSizeCallback(window, FramebufferSizeCallback);
        // printf("Final window size: %ix%i\n", windowSize[0], windowSize[1]);
        // printf("Final window position: %ix%i\n", windowPosition[0], windowPosition[1]);

        return (void *)(window);
    }

    std::vector<ScreenBounds> GlfwWindowHelper::GetMonitorsWorkAreas()
    {
        int count = 0;
        auto** monitors = glfwGetMonitors(&count);
        return MonitorWorkAreas(monitors, count);
    }

    bool GlfwWindowHelper::IsWindowIconified(WindowPointer window)
    {
        auto glfwWindow = (GLFWwindow *)(window);
        bool iconified = glfwGetWindowAttrib(glfwWindow, GLFW_ICONIFIED) != 0;
        bool hidden = (glfwGetWindowAttrib(glfwWindow, GLFW_VISIBLE) == 0);
        return (iconified || hidden);
    }

    void GlfwWindowHelper::RaiseWindow(WindowPointer window)
    {
        auto glfwWindow = (GLFWwindow *)(window);
        glfwShowWindow(glfwWindow);
        glfwFocusWindow(glfwWindow);
        glfwRequestWindowAttention(glfwWindow);
    }

    ScreenBounds GlfwWindowHelper::GetWindowBounds(WindowPointer window)
    {
        ScreenBounds windowBounds;
        auto glfwWindow = (GLFWwindow *)(window);
        glfwGetWindowPos(glfwWindow, &windowBounds.position[0], &windowBounds.position[1]);
        glfwGetWindowSize(glfwWindow, &windowBounds.size[0], &windowBounds.size[1]);
        return windowBounds;
    }

    void GlfwWindowHelper::SetWindowBounds(WindowPointer window, ScreenBounds windowBounds)
    {
        auto glfwWindow = (GLFWwindow *)(window);
        glfwSetWindowPos(glfwWindow, windowBounds.position[0], windowBounds.position[1]);
        glfwSetWindowSize(glfwWindow, windowBounds.size[0], windowBounds.size[1]);
    }

    void GlfwWindowHelper::WaitForEventTimeout(double timeout_seconds)
    {
        glfwWaitEventsTimeout(timeout_seconds);
    }

    ImVec2 _GetWindowContentScale(HelloImGui::BackendApi::WindowPointer window)
    {
        float x_scale, y_scale;
        glfwGetWindowContentScale((GLFWwindow *) window, &x_scale, &y_scale);
        return ImVec2(x_scale, y_scale);
    }

    float GlfwWindowHelper::GetWindowSizeDpiScaleFactor(WindowPointer window)
    {
#ifdef __APPLE__
        return 1.f;
#else
        ImVec2 scale = _GetWindowContentScale(window);
        return scale.x;
#endif
    }

    void GlfwWindowHelper::HideWindow(WindowPointer window)
    {
        glfwHideWindow((GLFWwindow *) window);
    }
    void GlfwWindowHelper::ShowWindow(WindowPointer window)
    {
        glfwShowWindow((GLFWwindow *) window);
    }
    bool GlfwWindowHelper::IsWindowHidden(WindowPointer window)
    {
        int visible = glfwGetWindowAttrib((GLFWwindow *) window, GLFW_VISIBLE);
        return (visible == 0);
    }

//    void truc(WindowPointer window)
//    {
//        glfwCur
//
//    }

}} // namespace HelloImGui { namespace BackendApi
#endif // #ifdef HELLOIMGUI_USE_GLFW3