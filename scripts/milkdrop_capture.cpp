// Offline Windows developer tool. Draws only to an invisible GL surface.
// See milkdrop_motion.md for the data format and classification.
#include "scripts/milkdrop_motion.h"
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <projectM-4/projectM.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
static constexpr int width = 160, height = 96;
static constexpr int tilesX = y2k::milkdrop::motion::columns, tilesY = y2k::milkdrop::motion::rows;
static_assert (width % tilesX == 0 && height % tilesY == 0);
using Byte = unsigned char;

static void require (bool ok, const std::string& message)
{
    if (!ok) throw std::runtime_error (message);
}

struct GlSurface
{
    HWND window = CreateWindowW (L"STATIC", L"MilkDrop measurements", WS_POPUP,
                                 0, 0, width, height, nullptr, nullptr, nullptr, nullptr);
    HDC dc = window ? GetDC (window) : nullptr;
    HGLRC context = nullptr;
    HMODULE dll = nullptr;
    void (APIENTRY *bindFramebuffer) (GLenum, GLuint) = nullptr;

    GlSurface()
    {
        require (window && dc, "Cannot create hidden GL surface");
        PIXELFORMATDESCRIPTOR fmt {};
        fmt.nSize = sizeof fmt;
        fmt.nVersion = 1;
        fmt.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        fmt.cColorBits = 32;
        fmt.cAlphaBits = 8;
        fmt.cDepthBits = 24;
        require (SetPixelFormat (dc, ChoosePixelFormat (dc, &fmt), &fmt), "Cannot set pixel format");
        context = wglCreateContext (dc);
        require (context && wglMakeCurrent (dc, context), "Cannot activate OpenGL");
        auto bin = fs::absolute ("third_party/projectm/bin");
        auto glew = LoadLibraryW ((bin / "glew32.dll").c_str());
        require (glew != nullptr, "Run from the repo root");
        auto* experimental = reinterpret_cast<GLboolean*> (GetProcAddress (glew, "glewExperimental"));
        auto init = reinterpret_cast<GLenum (*)()> (GetProcAddress (glew, "glewInit"));
        require (experimental && init, "Cannot load GLEW functions");
        *experimental = GL_TRUE;
        require (init() == 0, "GLEW init failed");
        bindFramebuffer = reinterpret_cast<decltype (bindFramebuffer)> (wglGetProcAddress ("glBindFramebuffer"));
        dll = LoadLibraryW ((bin / "projectM-4.dll").c_str());
        require (dll && bindFramebuffer, "Cannot load projectM/GL");
        glViewport (0, 0, width, height);
        glClearColor (0, 0, 0, 1);
        std::cout << glGetString (GL_RENDERER) << " " << glGetString (GL_VERSION) << std::endl;
    }
    ~GlSurface()
    {
        wglMakeCurrent (nullptr, nullptr);
        wglDeleteContext (context);
        ReleaseDC (window, dc);
        DestroyWindow (window);
    }
};

struct Renderer : GlSurface
{
    template<typename Fn> Fn api (const char* name)
    {
        const auto fn = GetProcAddress (dll, name);
        require (fn != nullptr, name);
        return reinterpret_cast<Fn> (fn);
    }

#define PM_FUNCTION(name) decltype (&projectm_##name) name = api<decltype (&projectm_##name)> ("projectm_" #name)
    PM_FUNCTION (create);
    PM_FUNCTION (destroy);
    PM_FUNCTION (set_texture_search_paths);
    PM_FUNCTION (set_window_size);
    PM_FUNCTION (set_mesh_size);
    PM_FUNCTION (set_fps);
    PM_FUNCTION (set_preset_duration);
    PM_FUNCTION (set_preset_switch_failed_event_callback);
    PM_FUNCTION (load_preset_data);
    PM_FUNCTION (pcm_add_float);
    PM_FUNCTION (opengl_render_frame);
#undef PM_FUNCTION

    static constexpr GLenum pack = 0x88EB; // GL_PIXEL_PACK_BUFFER
    void (APIENTRY *gen) (GLsizei, GLuint*) = reinterpret_cast<decltype (gen)> (wglGetProcAddress ("glGenBuffers"));
    void (APIENTRY *del) (GLsizei, const GLuint*) = reinterpret_cast<decltype (del)> (wglGetProcAddress ("glDeleteBuffers"));
    void (APIENTRY *bind) (GLenum, GLuint) = reinterpret_cast<decltype (bind)> (wglGetProcAddress ("glBindBuffer"));
    void (APIENTRY *allocate) (GLenum, ptrdiff_t, const void*, GLenum) =
        reinterpret_cast<decltype (allocate)> (wglGetProcAddress ("glBufferData"));
    void (APIENTRY *read) (GLenum, ptrdiff_t, ptrdiff_t, void*) =
        reinterpret_cast<decltype (read)> (wglGetProcAddress ("glGetBufferSubData"));
};

// Numeric test vectors only. Exercise bass, mid and high-band responses with
// irregular changes of input energy. No playback or audio device is involved.
static std::vector<float> stimulus (int frames, int fps, bool transients)
{
    std::vector<float> data (frames * (48000 / fps) * 2);
    std::mt19937 gen (91421);
    auto unit = [&] { return float (gen() >> 8) / 16777216.f; };
    float slow = 0, mid = 0, lowGain = 0, midGain = 0, highGain = 0;
    int untilChange = 0;
    for (size_t i = 0; i < data.size(); i += 2)
    {
        if (--untilChange <= 0)
        {
            lowGain = .035f + .20f * unit();
            midGain = .016f + .09f * unit();
            highGain = .006f + .05f * unit();
            untilChange = 5200 + int (unit() * 10500);
        }
        slow = .983f * slow + .2f * (2 * unit() - 1);
        mid = .85f * mid + .53f * (2 * unit() - 1);
        const float scale = transients ? (untilChange < 2200 ? 2.5f : .035f) : 1.f;
        for (int c = 0; c < 2; ++c)
        {
            const auto sample = slow * lowGain + mid * midGain + highGain * (2 * unit() - 1);
            data[i + c] = std::clamp (sample * scale, -1.f, 1.f);
        }
    }
    return data;
}

struct Preset
{
    GLuint buffer {};
    projectm_handle handle {};
    std::string error;
    std::string key;
    std::vector<Byte> metrics;

    void sample (Renderer& pm, const float* input, int samples, bool capture)
    {
        if (!error.empty()) return;
        pm.pcm_add_float (handle, input, samples, PROJECTM_STEREO);
        pm.bindFramebuffer (0x8D40, 0);
        glClear (GL_COLOR_BUFFER_BIT);
        pm.opengl_render_frame (handle);
        if (!capture) return;
        while (glGetError() != GL_NO_ERROR) {}
        pm.bindFramebuffer (0x8CA8, 0);
        glReadBuffer (GL_BACK);
        pm.bind (pm.pack, buffer);
        glReadPixels (0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        pm.bind (pm.pack, 0);
        require (glGetError() == GL_NO_ERROR, "Frame read error");
    }

    void collect (Renderer& pm)
    {
        if (!error.empty()) return;
        std::array<Byte, width * height * 4> image;
        pm.bind (pm.pack, buffer);
        pm.read (pm.pack, 0, image.size(), image.data());
        pm.bind (pm.pack, 0);
        require (glGetError() == GL_NO_ERROR, "Frame transfer error");
        for (int y = 0; y < height; y += height / tilesY)
            for (int x = 0; x < width; x += width / tilesX)
            {
                unsigned r = 0, g = 0, b = 0, white = 0;
                for (int dy = 0; dy < height / tilesY; ++dy)
                {
                    auto* p = image.data() + ((y + dy) * width + x) * 4;
                    for (int dx = 0; dx < width / tilesX; ++dx, p += 4)
                    {
                        r += p[0]; g += p[1]; b += p[2];
                        white += (p[0] >= 178 && p[1] >= 178 && p[2] >= 178);
                    }
                }
                constexpr auto area = width / tilesX * (height / tilesY);
                for (auto v : {r, g, b, white * 255}) metrics.push_back (Byte ((v + area / 2) / area));
            }
    }
};

static std::string keyFor (const fs::path& path)
{
    const auto name = path.filename().u8string();
    return name.substr (0, name.find ('_'));
}

int main (int argc, char** argv) try
{
    require (argc >= 6, "usage: capture outDir groupSize fps seconds meshWidth [--transients] [prefix ...]");
    const fs::path out = argv[1];
    const int group = std::stoi (argv[2]), fps = std::stoi (argv[3]), seconds = std::stoi (argv[4]);
    const int mesh = std::stoi (argv[5]);
    require (group > 0 && group <= 64 && fps >= 12 && fps <= 120 && seconds > 0 && seconds <= 120
             && mesh >= 8 && mesh <= 256, "Invalid settings");
    const bool transients = argc > 6 && std::string (argv[6]) == "--transients";
    const auto keys = argv + (transients ? 7 : 6);
    const int frames = fps * (seconds + 1), samples = 48000 / fps;
    const auto pcm = stimulus (frames, fps, transients);
    fs::create_directories (out);
    std::vector<fs::path> paths;
    for (auto& p : fs::directory_iterator ("assets/milkdrop_presets"))
    {
        if (p.path().extension() != ".milk") continue;
        const auto key = keyFor (p.path());
        if (keys != argv + argc && std::find (keys, argv + argc, key) == argv + argc) continue;
        if (!fs::exists (out / (key + ".bin"))) paths.push_back (p.path());
    }
    std::sort (paths.begin(), paths.end());
    Renderer pm;
    require (pm.gen && pm.del && pm.bind && pm.allocate && pm.read, "Pixel buffer functions missing");
    const auto texturePath = fs::absolute ("assets/milkdrop_textures").u8string();
    const char* tex = texturePath.c_str();
    const auto start = Clock::now();
    for (size_t i = 0; i < paths.size(); i += group)
    {
        std::vector<Preset> batch (std::min<size_t> (group, paths.size() - i));
        for (size_t j = 0; j < batch.size(); ++j)
        {
            auto& p = batch[j];
            auto& path = paths[i + j];
            p.key = keyFor (path);
            pm.gen (1, &p.buffer);
            pm.bind (pm.pack, p.buffer);
            pm.allocate (pm.pack, width * height * 4, nullptr, 0x88E1); // GL_STREAM_READ
            pm.bind (pm.pack, 0);
            p.handle = pm.create();
            require (p.handle != nullptr, "Cannot create projectM");
            pm.set_preset_switch_failed_event_callback (p.handle, [] (const char*, const char* msg, void* target)
            {
                static_cast<Preset*> (target)->error = msg && *msg ? msg : "load failed";
            }, &p);
            pm.set_window_size (p.handle, width, height);
            pm.set_mesh_size (p.handle, mesh, mesh * 5 / 8);
            pm.set_fps (p.handle, fps);
            pm.set_texture_search_paths (p.handle, &tex, 1);
            pm.set_preset_duration (p.handle, 3600);
            std::ifstream stream (path, std::ios::binary);
            std::string code ((std::istreambuf_iterator<char> (stream)), {});
            require (!code.empty(), path.u8string());
            pm.load_preset_data (p.handle, code.c_str(), false);
            p.metrics.reserve (seconds * fps * tilesX * tilesY * 4);
        }
        auto epoch = Clock::now();
        double worst = 0;
        const bool anyLoaded = std::any_of (batch.begin(), batch.end(), [] (const Preset& p) { return p.error.empty(); });
        for (int f = 0; anyLoaded && f < frames; ++f)
        {
            auto t = Clock::now();
            for (auto& p : batch) p.sample (pm, pcm.data() + f * 2 * samples, samples, f >= fps);
            if (f >= fps) for (auto& p : batch) p.collect (pm);
            const double took = std::chrono::duration<double> (Clock::now() - t).count();
            if (f >= fps) worst = std::max (worst, took);
            std::this_thread::sleep_until (t + std::chrono::duration<double> (1. / fps));
        }
        auto elapsed = [] (Clock::time_point t) { return std::chrono::duration<double> (Clock::now() - t).count(); };
        const double renderTime = elapsed (epoch);
        for (auto& p : batch)
        {
            pm.destroy (p.handle);
            pm.del (1, &p.buffer);
            if (!p.error.empty())
            {
                std::cerr << p.key << " " << p.error << std::endl;
                std::ofstream (out / (p.key + ".failed")) << p.error << '\n';
                continue;
            }
            std::ofstream (out / (p.key + ".fps")) << frames / renderTime << '\n';
            std::ofstream stream (out / (p.key + ".bin"), std::ios::binary);
            stream.write (reinterpret_cast<const char*> (p.metrics.data()), p.metrics.size());
            require (stream.good(), "Write failed");
        }
        std::cout << batch.front().key << ".." << batch.back().key << " " << i + batch.size() << "/" << paths.size()
                  << " fps=" << (anyLoaded ? frames / renderTime : 0.) << " worst=" << worst << " elapsed=" << elapsed (start) << std::endl;
    }
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << std::endl;
    return 1;
}
