#ifndef OSGRENDERTESTS_SOFTWARECONTEXT_H
#define OSGRENDERTESTS_SOFTWARECONTEXT_H

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <osg/GL>

#include <cstdlib>
#include <stdexcept>
#include <string>

// Off-screen OpenGL compatibility context on Mesa's llvmpipe, needs neither a GPU nor a display server
class SoftwareContext
{
public:
    SoftwareContext(int width, int height)
    {
        setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
        setenv("GALLIUM_DRIVER", "llvmpipe", 1);

        const auto getPlatformDisplay
            = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
        require(getPlatformDisplay != nullptr, "eglGetPlatformDisplayEXT");
        _display = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        require(eglInitialize(_display, nullptr, nullptr), "eglInitialize");
        require(eglBindAPI(EGL_OPENGL_API), "eglBindAPI");

        const EGLint configAttributes[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE };
        EGLConfig config;
        EGLint numConfigs = 0;
        require(eglChooseConfig(_display, configAttributes, &config, 1, &numConfigs) && numConfigs == 1,
            "eglChooseConfig");

        const EGLint surfaceAttributes[] = { EGL_WIDTH, width, EGL_HEIGHT, height, EGL_NONE };
        _surface = eglCreatePbufferSurface(_display, config, surfaceAttributes);
        require(_surface != EGL_NO_SURFACE, "eglCreatePbufferSurface");
        _context = eglCreateContext(_display, config, EGL_NO_CONTEXT, nullptr);
        require(_context != EGL_NO_CONTEXT, "eglCreateContext");
        require(eglMakeCurrent(_display, _surface, _surface, _context), "eglMakeCurrent");
        require(getRenderer().find("llvmpipe") != std::string::npos, "llvmpipe, got " + getRenderer());
    }

    ~SoftwareContext()
    {
        eglMakeCurrent(_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(_display, _context);
        eglDestroySurface(_display, _surface);
        eglTerminate(_display);
    }

    SoftwareContext(const SoftwareContext&) = delete;
    SoftwareContext& operator=(const SoftwareContext&) = delete;

    std::string getRenderer() const { return reinterpret_cast<const char*>(glGetString(GL_RENDERER)); }

private:
    static void require(bool ok, const std::string& what)
    {
        if (!ok)
            throw std::runtime_error("No software OpenGL context: " + what);
    }

    EGLDisplay _display = EGL_NO_DISPLAY;
    EGLSurface _surface = EGL_NO_SURFACE;
    EGLContext _context = EGL_NO_CONTEXT;
};

#endif
