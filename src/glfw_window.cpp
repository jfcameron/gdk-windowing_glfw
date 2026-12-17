// © Joseph Cameron - MIT License

#include <gdk/windowing/glfw_window.h>

#include <gdk/windowing/exception.h>
#include <gdk/windowing/impl_glfw_session.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

using namespace gdk::windowing;

namespace {
    void destroy_cursor(GLFWcursor *const apCursor) {
        if (apCursor) glfwDestroyCursor(apCursor);
    }

#ifndef __EMSCRIPTEN__
    //! the window each glfw window's framebuffer size callback is for
    [[nodiscard]] std::unordered_map<GLFWwindow *, glfw_window *> &sized_windows() {
        static std::unordered_map<GLFWwindow *, glfw_window *> instance;

        return instance;
    }
#endif

    [[nodiscard]] glfw_window::window_pointer_type create_glfw_window(const std::string_view aName,
        const window_size_type aWindowSize, const vsync_mode aVsync, const glfw_window::graphics_api aGraphics) {
        auto pSession = glfw_detail::acquire_session();

        const std::string name(aName);
        const bool opengl = aGraphics == glfw_window::graphics_api::opengl;

        glfw_detail::clear_error();

        glfwWindowHint(GLFW_CLIENT_API, opengl ? GLFW_OPENGL_API : GLFW_NO_API);

        GLFWwindow *const pRaw = glfwCreateWindow(aWindowSize.first, aWindowSize.second, name.c_str(),
            nullptr, opengl ? pSession->share_root() : nullptr);

        glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);

        if (!pRaw)
            throw exception(std::string("gdk::windowing::glfw/glfwCreateWindow failed. Can the environment provide ")
                .append(opengl ? "an OpenGL context" : "a window").append("? glfw said: ")
                .append(glfw_detail::take_error().value_or("nothing")));

        if (opengl) pSession->joined(pRaw);

        glfw_window::window_pointer_type pWindow(pRaw, [pSession](GLFWwindow *const apWindow) {
            pSession->left(apWindow);

            glfwDestroyWindow(apWindow);
        });

        if (opengl) {
            glfwMakeContextCurrent(pRaw);

            switch (aVsync) {
                case vsync_mode::off: glfwSwapInterval(0); break;
                case vsync_mode::on: glfwSwapInterval(1); break;

                case vsync_mode::adaptive: {
                    glfwSwapInterval(-1);

                    if (glfw_detail::take_error()) glfwSwapInterval(1);
                } break;
            }
        }

#ifndef __EMSCRIPTEN__
        if (glfwRawMouseMotionSupported()) glfwSetInputMode(pRaw, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
#endif

        glfw_detail::clear_error();

        return pWindow;
    }

#ifndef __EMSCRIPTEN__
    /// \brief the monitor most of the window is on, as glfw says only which it fills
    [[nodiscard]] GLFWmonitor *monitor_holding(GLFWwindow *const apWindow) {
        int x = 0, y = 0, width = 0, height = 0;

        glfwGetWindowPos(apWindow, &x, &y);
        glfwGetWindowSize(apWindow, &width, &height);

        int monitorCount = 0;

        GLFWmonitor **const ppMonitors = glfwGetMonitors(&monitorCount);

        GLFWmonitor *pBest = glfwGetPrimaryMonitor();
        int mostShared = 0;

        for (int i = 0; i < monitorCount; ++i) {
            const GLFWvidmode *const pMode = glfwGetVideoMode(ppMonitors[i]);

            if (!pMode) continue;

            int left = 0, top = 0;

            glfwGetMonitorPos(ppMonitors[i], &left, &top);

            const auto sharedWidth = std::min(x + width, left + pMode->width) - std::max(x, left);
            const auto sharedHeight = std::min(y + height, top + pMode->height) - std::max(y, top);

            if (sharedWidth > 0 && sharedHeight > 0 && sharedWidth * sharedHeight > mostShared) {
                mostShared = sharedWidth * sharedHeight;
                pBest = ppMonitors[i];
            }
        }

        return pBest;
    }
#endif
}

std::shared_ptr<glfw_window> glfw_window::make(const std::string_view aName,
    const window_size_type aWindowSize, const vsync_mode aVsync, const graphics_api aGraphics) {
    return std::shared_ptr<glfw_window>(new glfw_window(aName, aWindowSize, aVsync, aGraphics));
}

glfw_window::glfw_window(const std::string_view aName, const window_size_type aWindowSize,
    const vsync_mode aVsync, const graphics_api aGraphics)
: m_pGLFWWindow(create_glfw_window(aName, aWindowSize, aVsync, aGraphics))
, m_pGLFWCursor(nullptr, destroy_cursor)
, m_Name(aName)
, m_Graphics(aGraphics)
{
#ifndef __EMSCRIPTEN__
    GLFWwindow *const pWindow = m_pGLFWWindow.get();

    glfwGetFramebufferSize(pWindow, &m_Size.first, &m_Size.second);

    sized_windows()[pWindow] = this;

    glfwSetFramebufferSizeCallback(pWindow, on_framebuffer_size);
#endif
}

glfw_window::~glfw_window() {
#ifndef __EMSCRIPTEN__
    GLFWwindow *const pWindow = m_pGLFWWindow.get();

    sized_windows().erase(pWindow);

    if (const auto current = glfwSetFramebufferSizeCallback(pWindow, nullptr); current != on_framebuffer_size)
        glfwSetFramebufferSizeCallback(pWindow, current);
#endif
}

#ifndef __EMSCRIPTEN__
void glfw_window::on_framebuffer_size(GLFWwindow *const apWindow, const int aWidth, const int aHeight) {
    const auto found = sized_windows().find(apWindow);

    if (found != sized_windows().end()) found->second->m_Size = {aWidth, aHeight};
}
#endif

void glfw_window::poll_events() {
    glfw_detail::clear_error();

    glfwPollEvents();

    glfw_detail::throw_error_if_any("poll_events");
}

void glfw_window::swap_buffers() {
    if (m_Graphics == graphics_api::opengl) glfwSwapBuffers(m_pGLFWWindow.get());
}

glfw_window::graphics_api glfw_window::graphics() const { return m_Graphics; }

glfw_window::window_pointer_type glfw_window::ptr_to_implementation() const { return m_pGLFWWindow; }

window_size_type glfw_window::window_size() const {
#ifdef __EMSCRIPTEN__
    int width = 0, height = 0;

    glfwGetFramebufferSize(m_pGLFWWindow.get(), &width, &height);

    return {width, height};
#else
    return m_Size;
#endif
}

window_aspect_ratio_type glfw_window::aspect_ratio() const { return aspect_ratio_of(window_size()); }

std::string_view glfw_window::name() const { return m_Name; }

bool glfw_window::should_close() const { return glfwWindowShouldClose(m_pGLFWWindow.get()); }

void glfw_window::close() { glfwSetWindowShouldClose(m_pGLFWWindow.get(), GLFW_TRUE); }

void glfw_window::keep_open() { glfwSetWindowShouldClose(m_pGLFWWindow.get(), GLFW_FALSE); }

void glfw_window::set_icons(const icon_image_collection_type &aIconImages) {
    require_complete(aIconImages);

    if (aIconImages.empty()) {
        glfwSetWindowIcon(m_pGLFWWindow.get(), 0, nullptr);

        return;
    }

    std::vector<GLFWimage> glfwImages;

    glfwImages.reserve(aIconImages.size());

    for (const auto &iconImage : aIconImages) {
        GLFWimage image;
        image.width = static_cast<int>(iconImage.width_pixels);
        image.height = static_cast<int>(iconImage.height_pixels);
        image.pixels = const_cast<unsigned char *>(
            reinterpret_cast<const unsigned char *>(iconImage.data_rgba32.data()));

        glfwImages.push_back(image);
    }

    glfwSetWindowIcon(m_pGLFWWindow.get(), static_cast<int>(glfwImages.size()), glfwImages.data());
}

// emscripten's glfw aborts on glfwSetWindowMonitor, so on the web a window stays as it is
void glfw_window::set_fullscreen([[maybe_unused]] const bool aFullscreen) {
#ifndef __EMSCRIPTEN__
    GLFWwindow *const pWindow = m_pGLFWWindow.get();

    if (aFullscreen == fullscreen()) return;

    if (!aFullscreen) {
        glfwSetWindowMonitor(pWindow, nullptr, m_Windowed.x, m_Windowed.y, m_Windowed.width, m_Windowed.height,
            GLFW_DONT_CARE);

        return;
    }

    GLFWmonitor *const pMonitor = monitor_holding(pWindow);
    const GLFWvidmode *const pMode = pMonitor ? glfwGetVideoMode(pMonitor) : nullptr;

    if (!pMode) return;

    glfwGetWindowPos(pWindow, &m_Windowed.x, &m_Windowed.y);
    glfwGetWindowSize(pWindow, &m_Windowed.width, &m_Windowed.height);

    // minimised on losing focus is for a window that took over the display, and this one didn't
    glfwSetWindowAttrib(pWindow, GLFW_AUTO_ICONIFY, GLFW_FALSE);

    glfwSetWindowMonitor(pWindow, pMonitor, 0, 0, pMode->width, pMode->height, pMode->refreshRate);
#endif
}

bool glfw_window::fullscreen() const { return glfwGetWindowMonitor(m_pGLFWWindow.get()) != nullptr; }

void glfw_window::set_cursor(const cursor_image_type &aRGBA32) {
    GLFWimage image;
    image.width = 16;
    image.height = 16;
    image.pixels = const_cast<unsigned char *>(aRGBA32.data());

    m_pGLFWCursor = cursor_pointer_type(glfwCreateCursor(&image, 0, 0), destroy_cursor);

    glfwSetCursor(m_pGLFWWindow.get(), m_pGLFWCursor.get());
}

void glfw_window::set_cursor(const standard_cursor_graphic aCursor) {
    int shape = GLFW_ARROW_CURSOR;

    switch (aCursor) {
        case standard_cursor_graphic::arrow: shape = GLFW_ARROW_CURSOR; break;
        case standard_cursor_graphic::ibeam: shape = GLFW_IBEAM_CURSOR; break;
        case standard_cursor_graphic::crosshair: shape = GLFW_CROSSHAIR_CURSOR; break;
        case standard_cursor_graphic::hand: shape = GLFW_HAND_CURSOR; break;
        case standard_cursor_graphic::horizontal_resizer: shape = GLFW_HRESIZE_CURSOR; break;
        case standard_cursor_graphic::vertical_resizer: shape = GLFW_VRESIZE_CURSOR; break;
    }

    m_pGLFWCursor = cursor_pointer_type(glfwCreateStandardCursor(shape), destroy_cursor);

    glfwSetCursor(m_pGLFWWindow.get(), m_pGLFWCursor.get());
}
