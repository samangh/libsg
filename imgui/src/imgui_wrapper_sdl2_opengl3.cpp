#if defined(LIBSG_IMGUI_OPENGL)

#include "helpers.h"
#include "sg/debug.h"
#include "sg/imgui/imgui_wrapper_sdl2_opengl3.h"

#include <backends/imgui_impl_sdl2.h>
#include <backends/imgui_impl_opengl3.h>

#if defined(IMGUI_IMPL_OPENGL_ES2)
#include <SDL_opengles2.h>
#else
#include <SDL_opengl.h>
#endif

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN 1
    #endif
    #ifndef VC_EXTRALEAN
        #define VC_EXTRALEAN 1
    #endif
    #include <windows.h> // SetProcessDPIAware()
#endif

#include <stdexcept>

/* To see what has been manually added for libsg, please see search for "ADDED BY libsg" */

namespace sg::imgui {

struct ImGuiWrapper_Sdl2_OpenGl3::impl {
    SDL_Window * windowHandle = nullptr;

    /* SDL can't report a maximised window's restored rectangle, so remember the last one seen */
    WindowPlacement placement;
};

ImGuiWrapper_Sdl2_OpenGl3::ImGuiWrapper_Sdl2_OpenGl3(Callbacks callbacks, ConfigFlags configFlags)
    : IImGuiWrapper(std::move(callbacks), configFlags) {}

void ImGuiWrapper_Sdl2_OpenGl3::start(const std::string &title)
{
    // Setup SDL
#ifdef _WIN32
    ::SetProcessDPIAware();
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_GAMECONTROLLER) != 0)
    {
        /******************
         * ADDED BY libsg *
         ******************/
        SG_THROW(std::runtime_error, SDL_GetError());
        /******************/
    }

    // Select GL version + let the backend select a GLSL version
    const char* glsl_version = nullptr;
#if defined(IMGUI_IMPL_OPENGL_ES2)
    // GL ES 2.0 + GLSL 100 (WebGL 1.0)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#elif defined(IMGUI_IMPL_OPENGL_ES3)
    // GL ES 3.0 + GLSL 300 es (WebGL 2.0)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#elif defined(__APPLE__)
    // GL 3.2 Core + generally GLSL 150
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG); // Always required on Mac
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
#else
    // GL 3.0 + generally GLSL 130
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif

    // From 2.0.18: Enable native IME.
#ifdef SDL_HINT_IME_SHOW_UI
    SDL_SetHint(SDL_HINT_IME_SHOW_UI, "1");
#endif

    // Create window with graphics context
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    float main_scale = ImGui_ImplSDL2_GetContentScaleForDisplay(0);
    SDL_WindowFlags window_flags = (SDL_WindowFlags)(SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    /******************
     * ADDED BY libsg *
     ******************/
    // modified to include title
    SDL_Window* window = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, (int)(1280 * main_scale), (int)(800 * main_scale), window_flags);
    m_pimpl->windowHandle = window;
    /******************/
    if (window == nullptr)
    {
        /******************
         * ADDED BY libsg *
         ******************/
        SG_THROW(std::runtime_error, SDL_GetError());
        /******************/
    }

    SDL_GLContext gl_context = SDL_GL_CreateContext(window);
    if (gl_context == nullptr)
    {
        /******************
         * ADDED BY libsg *
         ******************/
        SG_THROW(std::runtime_error, SDL_GetError());
        /******************/
    }

    SDL_GL_MakeCurrent(window, gl_context);
    SDL_GL_SetSwapInterval(1); // Enable vsync

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls
    //io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;         // Enable Docking
    //io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;       // Enable Multi-Viewport / Platform Windows
    //io.ConfigViewportsNoAutoMerge = true;
    //io.ConfigViewportsNoTaskBarIcon = true;

    /******************
     * ADDED BY libsg *
     ******************/
    //Also docking/viewports disabled from above

    setup_io(io);
    /******************/

    // Setup Dear ImGui style
    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    //ImGui::StyleColorsLight();
    //style.FontSizeBase = 16.0f;           // Default to 13.0f when unspecified, which allows crisp legacy font for non-4K screens.
    style.FrameRounding = 3.0f;
    style.GrabRounding = 3.0f;

    // Setup scaling
    style.ScaleAllSizes(main_scale);        // Bake a fixed style scale. (until we have a solution for dynamic style scaling, changing this requires resetting Style + calling this again)
    style.FontScaleDpi = main_scale;        // Set initial font scale. (in docking branch: using io.ConfigDpiScaleFonts=true automatically overrides this for every window depending on the current monitor)
    io.ConfigDpiScaleFonts = true;          // [Experimental] Automatically overwrite style.FontScaleDpi in Begin() when Monitor DPI changes. This will scale fonts but _NOT_ scale sizes/padding for now.
    io.ConfigDpiScaleViewports = true;      // [Experimental] Scale Dear ImGui and Platform Windows when Monitor DPI changes.

    // When viewports are enabled we tweak WindowRounding/WindowBg so platform windows can look identical to regular ones.
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    {
        style.WindowRounding = 0.0f;
        style.Colors[ImGuiCol_WindowBg].w = 1.0f;
    }

    // Setup Platform/Renderer backends
    ImGui_ImplSDL2_InitForOpenGL(window, gl_context);
    ImGui_ImplOpenGL3_Init(glsl_version);

    // Load Fonts
    // - If fonts are not explicitly loaded, Dear ImGui will select an embedded font: either AddFontDefaultVector() or AddFontDefaultBitmap().
    //   This selection is based on (style.FontSizeBase * style.FontScaleMain * style.FontScaleDpi) reaching a threshold.
    // - You can load multiple fonts and use ImGui::PushFont()/PopFont() to select them.
    // - If a file cannot be loaded, AddFont functions will return a nullptr. Please handle those errors in your code (e.g. use an assertion, display an error and quit).
    // - Read 'docs/FONTS.md' for more instructions and details.
    // - Use '#define IMGUI_ENABLE_FREETYPE' in your imconfig file to use FreeType for higher quality font rendering.
    // - Remember that in C/C++ if you want to include a backslash \ in a string literal you need to write a double backslash \\ !
    // - Our Emscripten build process allows embedding fonts to be accessible at runtime from the "fonts/" folder. See Makefile.emscripten for details.
    //io.Fonts->AddFontDefaultVector();
    //io.Fonts->AddFontDefaultBitmap();
    //io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\segoeui.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/DroidSans.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/Roboto-Medium.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/Cousine-Regular.ttf");
    //ImFont* font = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\ArialUni.ttf");
    //IM_ASSERT(font != nullptr);

    // Our state
    ImVec4 clear_color = ImVec4(0.45f, 0.55f, 0.60f, 1.00f);

    /******************
     * ADDED BY libsg *
     ******************/
    initialise();
    close_request_hold close_hold;
    /*****************/

    // Main loop
    bool done = false;
    #ifdef __EMSCRIPTEN__
    // For an Emscripten build we are disabling file-system access, so let's not attempt to do a fopen() of the imgui.ini file.
    // You may manually call LoadIniSettingsFromMemory() to load settings from your own storage.
    io.IniFilename = nullptr;
    EMSCRIPTEN_MAINLOOP_BEGIN
#else
    while (!done)
        #endif
    {
        // Poll and handle events (inputs, window resize, etc.)
        // You can read the io.WantCaptureMouse, io.WantCaptureKeyboard flags to tell if dear imgui wants to use your inputs.
        // - When io.WantCaptureMouse is true, do not dispatch mouse input data to your main application, or clear/overwrite your copy of the mouse data.
        // - When io.WantCaptureKeyboard is true, do not dispatch keyboard input data to your main application, or clear/overwrite your copy of the keyboard data.
        // Generally you may always pass all inputs to dear imgui, and hide them from your application based on those two flags.
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT)
                done = true;
            if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE && event.window.windowID == SDL_GetWindowID(window))
                done = true;
        }
        /*******************
         * ADDED           *
         *******************/
        m_pimpl->placement = windowPlacement();

        /* snapshot of the close request: tick() and draw() make clear it (in order to show a close
         * confirmation dialog, for example) */
        const bool close_requested = done;
        close_hold.update(close_requested);

        /* skip the frame only when nothing at all can be shown - a hidden or
         * minimised main window must not freeze windows dragged out of it (see
         * is_secondary_window_shown()). Never on a close request, so the app can
         * hold it off. */
        const bool main_hidden = SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN);
        const bool skip_frame = main_hidden && !is_secondary_window_shown() && !close_requested;

        tick(done, !skip_frame);

        if (skip_frame)
        {
            SDL_Delay(10);
            continue;
        }
        /*****************/

        // Start the Dear ImGui frame
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        /******************
         * ADDED BY libsg *
         ******************/
        draw(done);

        /* if the application reset 'done', then make the window visible */
        if (close_requested && !done)
        {
            /* read again: the application may have changed the window in tick()/draw() */
            const auto flags        = SDL_GetWindowFlags(window);
            const auto out_of_sight = flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN);
            const auto unfocused    = !(flags & SDL_WINDOW_INPUT_FOCUS);

            /* Must call SDL_RestoreWindow() before SDL_ShowWindow(), as otherwise SDL_ShowWindow()
             * clears the minimised flag, after which SDL_RestoreWindow() returns having done
             * nothing.
             *
             * The minimised guard matters: SDL_RestoreWindow() would shrink a maximised window. */
            if (flags & SDL_WINDOW_MINIMIZED)
                SDL_RestoreWindow(window);
            if (flags & SDL_WINDOW_HIDDEN)
                SDL_ShowWindow(window);

            /* The window may be visible, but covered by another app. Bring it to the front. */
            SDL_RaiseWindow(window);

    #if SDL_VERSION_ATLEAST(2, 0, 16)
            /* a window manager may refuse to raise a window it did not see the user
             * ask for - GNOME does, as focus-stealing prevention - so ask for
             * attention as well: otherwise the close appears to do nothing at all
             * and the question waits unseen. The flashing stops by itself once the
             * window has focus.
             *
             * Unfocused counts as well as out of sight: a window that is up but covered by
             * another application is just as unseen, and that is the raise most likely to be
             * refused. */
            if (out_of_sight || unfocused)
                SDL_FlashWindow(window, SDL_FLASH_UNTIL_FOCUSED);
    #endif

        }
        /*****************/

        // Rendering
        ImGui::Render();
        /******************
         * ADDED BY libsg *
         ******************/
        /* while the main window is hidden nothing presents it (see the swap
         * below), so skip its draw work - ImGui::Render() itself must still run, as it ends the
         * frame and produces the draw data the secondary windows are rendered from. */
        if (!main_hidden)
        {
            glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
            glClearColor(clear_color.x * clear_color.w, clear_color.y * clear_color.w, clear_color.z * clear_color.w, clear_color.w);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        }
        /*****************/

        // Update and Render additional Platform Windows
        // (Platform functions may change the current OpenGL context, so we save/restore it to make it easier to paste this code elsewhere.
        //  For this specific demo app we could also call SDL_GL_MakeCurrent(window, gl_context) directly)
        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
        {
            SDL_Window* backup_current_window = SDL_GL_GetCurrentWindow();
            SDL_GLContext backup_current_context = SDL_GL_GetCurrentContext();
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
            SDL_GL_MakeCurrent(backup_current_window, backup_current_context);
        }

        /*******************
         * ADDED BY ROBERT *
         *******************/
        /* The main window's vsync swap is what paces this loop - secondary windows
         * swap without vsync - so while it is hidden, wait abit instead of
         * swapping, or the loop would spin flat out. */
        if (main_hidden)
            SDL_Delay(16);
        else
            SDL_GL_SwapWindow(window);
        /******************/
    }
    #ifdef __EMSCRIPTEN__
    EMSCRIPTEN_MAINLOOP_END;
    #endif

    /******************
     * ADDED BY libsg *
     ******************/
    cleanup();
    /*****************/

    // Cleanup
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    SDL_GL_DeleteContext(gl_context);
    SDL_DestroyWindow(window);
    SDL_Quit();

    /*******************
     * ADDED           *
     *******************/
    m_pimpl->windowHandle = nullptr;
}

void ImGuiWrapper_Sdl2_OpenGl3::changeWindowTitle(const std::string& title) {
    SDL_SetWindowTitle(m_pimpl->windowHandle, title.c_str());
}

IImGuiWrapper::WindowPlacement ImGuiWrapper_Sdl2_OpenGl3::windowPlacement() const {
    SDL_Window* window = m_pimpl->windowHandle;
    if (!window)
        return {};

    WindowPlacement placement = m_pimpl->placement;
    const Uint32 flags        = SDL_GetWindowFlags(window);
    if (flags & SDL_WINDOW_MINIMIZED)
        return placement;

    placement.maximised = flags & SDL_WINDOW_MAXIMIZED;
    if (!placement.maximised) {
        SDL_GetWindowPosition(window, &placement.x, &placement.y);
        SDL_GetWindowSize(window, &placement.width, &placement.height);
    }
    return placement;
}

void ImGuiWrapper_Sdl2_OpenGl3::setWindowPlacement(const WindowPlacement& placement) {
    SDL_Window* window = m_pimpl->windowHandle;
    if (!window)
        return;

    const SDL_Rect rect{placement.x, placement.y, placement.width, placement.height};
    bool on_display = false;
    for (int i = 0; i < SDL_GetNumVideoDisplays() && !on_display; ++i) {
        SDL_Rect display;
        on_display = SDL_GetDisplayBounds(i, &display) == 0 && SDL_HasIntersection(&rect, &display);
    }
    if (!on_display)
        return;

    m_pimpl->placement = placement;
    SDL_RestoreWindow(window); // the rectangle is that of the restored window
    SDL_SetWindowPosition(window, placement.x, placement.y);
    SDL_SetWindowSize(window, placement.width, placement.height);
    if (placement.maximised)
        SDL_MaximizeWindow(window);
}

/* that the destructor must be in the implementation, as the destructor needs to know the size
 * of impl */
ImGuiWrapper_Sdl2_OpenGl3::~ImGuiWrapper_Sdl2_OpenGl3() =default;

} // namespace sg::imgui

#endif
