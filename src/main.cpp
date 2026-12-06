// BluePug: a Bluetooth app made of pugs and liquid glass.
//
// main() owns the window, the OpenGL context and the frame loop. It renders
// only when something changes or moves, so an idle BluePug lets the GPU (and
// the battery) rest while it keeps listening to the Bluetooth stack.

#include "App.h"
#include "Platform.h"
#include "gfx/Glass.h"
#include "ui/Anim.h"
#include "ui/Fonts.h"
#include "ui/Pug.h"
#include "ui/Theme.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "imgui_internal.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Options
{
    AppOptions  app;
    int         width = 1120, height = 760;
    float       scale = 0.0f;        // 0 = from the monitor
    std::string screenshot;          // --screenshot FILE (after --shot-delay seconds)
    double      shotDelay = 2.5;
    std::string script;              // --script "1 scan; 3 pair Keys; 8 shot a.png; 9 quit"
    std::string exportIcons;         // --export-icons DIR (for tools/make_icons.py)
    bool        help = false, version = false;
};

struct ScriptStep
{
    double      at = 0.0;
    std::string action, arg;
};

std::string Trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return std::string();
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::vector<ScriptStep> ParseScript(const std::string& text)
{
    std::vector<ScriptStep> out;
    size_t pos = 0;
    while (pos <= text.size())
    {
        size_t end = text.find(';', pos);
        if (end == std::string::npos)
            end = text.size();
        std::string step = Trim(text.substr(pos, end - pos));
        pos = end + 1;
        if (step.empty())
            continue;
        ScriptStep s;
        char* rest = nullptr;
        s.at = std::strtod(step.c_str(), &rest);
        std::string tail = Trim(rest ? rest : "");
        size_t sp = tail.find(' ');
        s.action = tail.substr(0, sp);
        s.arg = sp == std::string::npos ? std::string() : Trim(tail.substr(sp + 1));
        if (!s.action.empty())
            out.push_back(s);
    }
    std::stable_sort(out.begin(), out.end(), [](const ScriptStep& a, const ScriptStep& b) { return a.at < b.at; });
    return out;
}

void Usage()
{
    std::printf(
        "BluePug %s - a Bluetooth app made of pugs\n\n"
        "Usage: bluepug [options]\n"
        "  --demo               simulated Bluetooth devices (nothing is sent over the air)\n"
        "  --reset              show the first-run screens again (\"Privet Mops!\" + language)\n"
        "  --mute               no sounds and no speech\n"
        "  --lang CODE          use a language, e.g. ru, en, de\n"
        "  --theme N            pug coat: 0 fawn, 1 black, 2 apricot, 3 silver\n"
        "  --screen NAME        start on hello, language, devices, doctor or settings\n"
        "  --config DIR         where settings.ini lives\n"
        "  --size WxH           window size\n"
        "  --scale S            UI scale (default: from the monitor)\n"
        "  --screenshot FILE    save a PNG after --shot-delay seconds and quit\n"
        "  --shot-delay SEC     default 2.5\n"
        "  --script STEPS       timed steps, e.g. \"1 scan; 4 pair Keys; 9 shot a.png; 9.5 quit\"\n"
        "  --version, --help\n",
        BLUEPUG_VERSION);
}

bool ParseArgs(int argc, char** argv, Options& o)
{
    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        auto next = [&](std::string& v) {
            if (i + 1 >= argc)
                return false;
            v = argv[++i];
            return true;
        };
        std::string v;
        if (a == "--demo") o.app.demo = true;
        else if (a == "--reset") o.app.reset = true;
        else if (a == "--mute") o.app.mute = true;
        else if (a == "--help" || a == "-h") o.help = true;
        else if (a == "--version") o.version = true;
        else if (a == "--lang" && next(v)) o.app.lang = v;
        else if (a == "--theme" && next(v)) o.app.theme = std::atoi(v.c_str());
        else if (a == "--screen" && next(v)) o.app.screen = v;
        else if (a == "--config" && next(v)) o.app.configDir = v;
        else if (a == "--scale" && next(v)) o.scale = (float)std::atof(v.c_str());
        else if (a == "--screenshot" && next(v)) o.screenshot = v;
        else if (a == "--shot-delay" && next(v)) o.shotDelay = std::atof(v.c_str());
        else if (a == "--script" && next(v)) o.script = v;
        else if (a == "--export-icons" && next(v)) o.exportIcons = v;
        else if (a == "--size" && next(v))
        {
            int w = 0, h = 0;
            if (std::sscanf(v.c_str(), "%dx%d", &w, &h) == 2 && w > 200 && h > 200)
            {
                o.width = w;
                o.height = h;
            }
        }
        else if (a.rfind("-psn_", 0) == 0) {}   // macOS Finder adds this
        else
        {
            std::fprintf(stderr, "bluepug: unknown option '%s' (try --help)\n", a.c_str());
            return false;
        }
    }
    return true;
}

void GlfwError(int code, const char* desc)
{
    std::fprintf(stderr, "[BluePug] GLFW error %d: %s\n", code, desc);
}

// UI scale: what the monitor asks for, minus what the framebuffer already
// scales by itself (macOS Retina, Wayland).
float UiScaleFor(GLFWwindow* w, float forced)
{
    if (forced > 0.0f)
        return std::clamp(forced, 0.5f, 4.0f);
    float xs = 1.0f, ys = 1.0f;
    glfwGetWindowContentScale(w, &xs, &ys);
    int ww = 0, wh = 0, fw = 0, fh = 0;
    glfwGetWindowSize(w, &ww, &wh);
    glfwGetFramebufferSize(w, &fw, &fh);
    float fb = ww > 0 ? (float)fw / (float)ww : 1.0f;
    return std::clamp(xs / std::max(1.0f, fb), 0.75f, 3.0f);
}

bool SavePng(const std::string& path, int w, int h)
{
    std::vector<unsigned char> px((size_t)w * (size_t)h * 4);
    if (!glass::ReadFramebuffer(w, h, px.data()))
        return false;
    for (size_t i = 3; i < px.size(); i += 4)
        px[i] = 255;
    return stbi_write_png(path.c_str(), w, h, 4, px.data(), w * 4) != 0;
}

// The app icon is a pug too: drawn with the UI renderer on a Bluetooth blue
// disc. Used for the window icon, and by --export-icons for the .ico / .icns.
bool RenderPugIcon(int size, std::vector<unsigned char>& rgba)
{
    ImDrawList dl(ImGui::GetDrawListSharedData());
    dl._ResetForNewFrame();
    dl._SetPixelDensity(1.0f);   // without it curves get no points and nothing is anti-aliased
    dl.PushClipRect(ImVec2(0, 0), ImVec2((float)size, (float)size));
    dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
    float s = (float)size;
    ImVec2 c(s * 0.5f, s * 0.5f);
    dl.AddCircleFilled(c, s * 0.48f, IM_COL32(26, 122, 255, 255), 96);
    dl.AddCircleFilled(ImVec2(c.x - s * 0.12f, c.y - s * 0.16f), s * 0.20f, IM_COL32(255, 255, 255, 40), 64);
    ui::PugParams p;
    p.colors = ui::PugColorsFor(ui::PugTheme::Fawn);
    p.mood = ui::PugMood::Happy;
    p.tongue = 0.8f;
    p.shadow = false;
    ui::DrawPug(&dl, ImVec2(c.x, c.y + s * 0.03f), s * 0.80f, p);
    rgba.assign((size_t)size * (size_t)size * 4, 0);
    if (!glass::RenderDrawListToRGBA(&dl, size, size, rgba.data()))
        return false;
    // The GL blending leaves premultiplied colours; icons want straight alpha.
    for (size_t i = 0; i < rgba.size(); i += 4)
    {
        unsigned a = rgba[i + 3];
        if (a == 0 || a == 255)
            continue;
        for (int k = 0; k < 3; k++)
            rgba[i + k] = (unsigned char)std::min(255u, (rgba[i + k] * 255u + a / 2) / a);
    }
    return true;
}

void SetPugIcon(GLFWwindow* window)
{
#if defined(__APPLE__)
    (void)window;   // macOS takes the icon from the app bundle
#else
    const int sizes[] = { 32, 48, 64, 128 };
    std::vector<std::vector<unsigned char>> pixels;
    std::vector<GLFWimage> images;
    for (int size : sizes)
    {
        std::vector<unsigned char> buf;
        if (!RenderPugIcon(size, buf))
            return;
        pixels.push_back(std::move(buf));
    }
    for (size_t i = 0; i < pixels.size(); i++)
    {
        GLFWimage img;
        img.width = sizes[i];
        img.height = sizes[i];
        img.pixels = pixels[i].data();
        images.push_back(img);
    }
    glfwSetWindowIcon(window, (int)images.size(), images.data());
#endif
}

// --export-icons DIR: icon_16.png ... icon_1024.png for tools/make_icons.py.
bool ExportIcons(const std::string& dir)
{
    const int sizes[] = { 16, 20, 24, 32, 40, 48, 64, 128, 256, 512, 1024 };
    for (int size : sizes)
    {
        std::vector<unsigned char> buf;
        std::string path = dir + "/icon_" + std::to_string(size) + ".png";
        if (!RenderPugIcon(size, buf) || !stbi_write_png(path.c_str(), size, size, 4, buf.data(), size * 4))
        {
            std::fprintf(stderr, "[BluePug] could not write %s\n", path.c_str());
            return false;
        }
        std::printf("[BluePug] icon saved: %s\n", path.c_str());
    }
    return true;
}

struct Loop
{
    GLFWwindow* window = nullptr;
    App*        app = nullptr;
    float       scale = 1.0f;
    float       forcedScale = 0.0f;
    bool        scaleDirty = false;
    double      lastTime = 0.0;
    int         frames = 0;
    bool        iconSet = false;
    std::vector<ScriptStep> script;
    size_t      scriptPos = 0;
    double      scriptStart = 0.0;
    std::string pendingShot;
    std::string exportIcons;
    int         exitCode = 0;
    bool        quitAfterFrame = false;

    void Frame()
    {
        if (scaleDirty)
        {
            scaleDirty = false;
            scale = UiScaleFor(window, forcedScale);
            ui::ApplyImGuiStyle(scale);
        }
        ui::fonts::ProcessRequests();   // e.g. a CJK font for 日本語 (outside of the frame)

        double now = glfwGetTime();
        float dt = (float)std::clamp(now - lastTime, 1.0 / 1000.0, 1.0 / 10.0);
        lastTime = now;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ui::AnimNewFrame(dt);

        while (scriptPos < script.size() && now - scriptStart >= script[scriptPos].at)
        {
            const ScriptStep& s = script[scriptPos++];
            if (s.action == "shot")
                pendingShot = s.arg.empty() ? std::string("bluepug.png") : s.arg;
            else if (s.action == "quit")
                quitAfterFrame = true;
            else if (s.action == "size")
            {
                int w = 0, h = 0;
                if (std::sscanf(s.arg.c_str(), "%dx%d", &w, &h) == 2)
                    glfwSetWindowSize(window, w, h);
            }
            else
                app->RunScriptStep(s.action, s.arg);
        }

        app->Frame();
        ImGui::Render();

        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        glass::RenderBackdrop(fbW, fbH, app->WallpaperTime(), scale * (ImGui::GetDrawData()->FramebufferScale.x), ui::P().backdrop);
        glass::BeginDraw(ImGui::GetDrawData());
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        if (!pendingShot.empty())
        {
            if (SavePng(pendingShot, fbW, fbH))
                std::printf("[BluePug] screenshot saved: %s (%dx%d)\n", pendingShot.c_str(), fbW, fbH);
            else
                std::fprintf(stderr, "[BluePug] could not save %s\n", pendingShot.c_str());
            pendingShot.clear();
        }
        glfwSwapBuffers(window);
        frames++;

        if (!iconSet && frames >= 2)
        {
            iconSet = true;
            SetPugIcon(window);
            if (!exportIcons.empty())
            {
                if (!ExportIcons(exportIcons))
                    exitCode = 1;
                quitAfterFrame = true;
            }
        }
    }
};

void OnRefresh(GLFWwindow* w)
{
    // Keeps drawing while the window is being resized (Windows blocks the
    // main loop during a resize).
    if (Loop* loop = static_cast<Loop*>(glfwGetWindowUserPointer(w)))
    {
        loop->app->Poll(glfwGetTime());
        loop->Frame();
    }
}

void OnContentScale(GLFWwindow* w, float, float)
{
    if (Loop* loop = static_cast<Loop*>(glfwGetWindowUserPointer(w)))
        loop->scaleDirty = true;
}

} // namespace

int main(int argc, char** argv)
{
    Options opts;
    if (!ParseArgs(argc, argv, opts))
        return 2;
    if (opts.help)
    {
        Usage();
        return 0;
    }
    if (opts.version)
    {
        std::printf("BluePug %s\n", BLUEPUG_VERSION);
        return 0;
    }
    if (!opts.screenshot.empty())
        opts.script += "; " + std::to_string(opts.shotDelay) + " shot " + opts.screenshot + "; " + std::to_string(opts.shotDelay + 0.05) + " quit";

    glfwSetErrorCallback(GlfwError);
    if (!glfwInit())
    {
        platform::ShowFatalError("BluePug", "Could not open a window (no display?).");
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if defined(__APPLE__)
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_COCOA_RETINA_FRAMEBUFFER, GLFW_TRUE);
#endif
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* window = glfwCreateWindow(opts.width, opts.height, "BluePug", nullptr, nullptr);
    if (!window)
    {
        platform::ShowFatalError("BluePug", "Could not create an OpenGL 3.3 window. Please update your graphics driver.");
        glfwTerminate();
        return 1;
    }
    glfwSetWindowSizeLimits(window, 640, 520, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    if (!gladLoadGL(glfwGetProcAddress))
    {
        platform::ShowFatalError("BluePug", "Could not load OpenGL.");
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330 core");
    if (!ui::fonts::Load())
        std::fprintf(stderr, "[BluePug] fonts missing, using Dear ImGui's default font\n");

    Loop loop;
    loop.window = window;
    loop.forcedScale = opts.scale;
    loop.scale = UiScaleFor(window, opts.scale);
    ui::ApplyImGuiStyle(loop.scale);
    glass::Init();

    App app;
    loop.app = &app;
    if (!app.Init(window, opts.app))
        return 1;
    loop.script = ParseScript(opts.script);
    loop.exportIcons = opts.exportIcons;
    loop.scriptStart = loop.lastTime = glfwGetTime();
    glfwSetWindowUserPointer(window, &loop);
    glfwSetWindowRefreshCallback(window, OnRefresh);
    glfwSetWindowContentScaleCallback(window, OnContentScale);
    glfwShowWindow(window);

    double lastRender = -1.0;
    int lastFbW = 0, lastFbH = 0;
    while (!glfwWindowShouldClose(window) && !app.QuitRequested() && !loop.quitAfterFrame)
    {
        bool scripted = loop.scriptPos < loop.script.size();
        bool animate = app.WantsFrames() || scripted || ui::AnimationsActive();
        bool focused = glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0;
        if (animate)
            glfwPollEvents();
        else
            glfwWaitEventsTimeout(focused ? 1.0 / 30.0 : 0.25);

        double now = glfwGetTime();
        bool changed = app.Poll(now);   // the Bluetooth stack is polled even when nothing is drawn
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED))
            continue;
        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        bool resized = fbW != lastFbW || fbH != lastFbH;
        lastFbW = fbW;
        lastFbH = fbH;
        bool input = !ImGui::GetCurrentContext()->InputEventsQueue.empty();
        // Nothing moved, nothing happened: let the GPU rest.
        if (!animate && !changed && !input && !resized && now - lastRender < 1.0)
            continue;
        loop.Frame();
        lastRender = now;
    }

    app.Shutdown();
    glass::Shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return loop.exitCode;
}
