// avshost - tiny AviSynth script runner used to smoke-test the plugins.
//
// It loads avisynth.dll, imports a script and force-renders a few frames so
// that AviSynth itself evaluates the filter graph (and so that built-in
// functions such as Compare() write their logs).  Numeric verification is
// deliberately left to AviSynth (Compare/Subtract), not to this tool.

#include <windows.h>
#include <winver.h>

#pragma comment(lib, "version.lib")

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "avisynth.h"

// The host application has to publish the AviSynth linkage table before any
// inline VideoInfo/VideoFrame accessor is usable.
const AVS_Linkage* AVS_linkage = nullptr;

namespace {

typedef IScriptEnvironment* (AVSC_CC* CreateEnvFn)(int);

IScriptEnvironment* createEnvironment(const char* dllPath) {
    HMODULE lib = LoadLibraryA(dllPath);
    if (!lib) {
        fprintf(stderr, "avshost: cannot load %s (error %lu)\n", dllPath, GetLastError());
        return nullptr;
    }
    CreateEnvFn createEnv = reinterpret_cast<CreateEnvFn>(
        reinterpret_cast<void*>(GetProcAddress(lib, "CreateScriptEnvironment")));
    if (!createEnv) {
        fprintf(stderr, "avshost: %s has no CreateScriptEnvironment\n", dllPath);
        return nullptr;
    }
    return createEnv(AVISYNTH_INTERFACE_VERSION);
}

void printFileVersion(const char* path) {
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeA(path, &handle);
    if (size == 0) return;
    std::string buffer(size, '\0');
    if (!GetFileVersionInfoA(path, handle, size, &buffer[0])) return;
    void* block = nullptr;
    UINT blockSize = 0;
    if (!VerQueryValueA(&buffer[0], "\\", &block, &blockSize) || blockSize < sizeof(VS_FIXEDFILEINFO)) return;
    const VS_FIXEDFILEINFO* info = static_cast<const VS_FIXEDFILEINFO*>(block);
    printf("avs    : %s version %u.%u.%u.%u\n", path,
           HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
           HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
}

void printFileVersion(const char*);

const char* pixelName(const VideoInfo& vi) {
    if (vi.IsYV12()) return "YV12";
    if (vi.IsYV16()) return "YV16";
    if (vi.IsYV24()) return "YV24";
    if (vi.IsYV411()) return "YV411";
    if (vi.IsY()) return "Y";
    if (vi.IsRGB32()) return "RGB32";
    if (vi.IsRGB24()) return "RGB24";
    if (vi.IsPlanar()) return "planar";
    return "other";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: avshost <script.avs> [--frames N] [--dll path]\n");
        return 2;
    }

    const char* scriptPath = argv[1];
    int frameCount = 3;
    const char* dllPath = "C:\\Windows\\System32\\avisynth.dll";
    for (int i = 2; i < argc; ++i) {
        if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frameCount = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--dll") == 0 && i + 1 < argc) {
            dllPath = argv[++i];
        } else {
            fprintf(stderr, "avshost: unknown argument %s\n", argv[i]);
            return 2;
        }
    }

    printFileVersion(dllPath);

    IScriptEnvironment* env = createEnvironment(dllPath);
    if (!env) return 2;

    AVS_linkage = env->GetAVSLinkage();
    if (!AVS_linkage) {
        fprintf(stderr, "avshost: environment exposes no linkage table\n");
        return 2;
    }

    int rc = 0;
    try {
        AVSValue result = env->Invoke("Import", AVSValue(scriptPath));
        if (!result.IsClip()) result = env->GetVar("last");
        if (!result.IsClip()) {
            fprintf(stderr, "avshost: script did not return a clip\n");
            return 1;
        }

        const PClip clip = result.AsClip();
        const VideoInfo vi = clip->GetVideoInfo();
        printf("clip   : %dx%d %s, %d bit, %d plane(s), %d frames\n",
               vi.width, vi.height, pixelName(vi), vi.BitsPerComponent(),
               vi.NumComponents(), vi.num_frames);

        if (frameCount < 1) frameCount = 1;
        int last = -1;
        for (int i = 0; i < frameCount; ++i) {
            const int n = frameCount == 1
                              ? 0
                              : static_cast<int>(static_cast<long long>(i) * (vi.num_frames - 1) /
                                                 (frameCount - 1));
            if (n == last) continue;
            last = n;
            PVideoFrame frame = clip->GetFrame(n, env);
            if (!frame) {
                fprintf(stderr, "avshost: frame %d is null\n", n);
                return 1;
            }
            const int bpc = vi.BitsPerComponent();
            const int bytesPerSample = bpc > 8 ? 2 : 1;
            printf("frame  : %d ok", n);
            for (int p = 0; p < vi.NumComponents(); ++p) {
                const int flag = p == 0 ? PLANAR_Y : (p == 1 ? PLANAR_U : PLANAR_V);
                const int rowSize = frame->GetRowSize(flag);
                const int height = frame->GetHeight(flag);
                const int pitch = frame->GetPitch(flag);
                const BYTE* row = frame->GetReadPtr(flag);
                const int samples = rowSize / bytesPerSample;
                double sum = 0.0;
                for (int y = 0; y < height; ++y) {
                    const BYTE* line = row + static_cast<size_t>(y) * pitch;
                    if (bytesPerSample == 1) {
                        for (int x = 0; x < rowSize; ++x) sum += line[x];
                    } else {
                        const uint16_t* w = reinterpret_cast<const uint16_t*>(line);
                        for (int x = 0; x < samples; ++x) sum += w[x];
                    }
                }
                const double mean = samples > 0 && height > 0 ? sum / (static_cast<double>(samples) * height) : 0.0;
                printf(" | p%d %dx%d rs=%d pitch=%d mean=%.3f", p, samples, height, rowSize, pitch, mean);
            }
            printf("\n");
        }
    } catch (const AvisynthError& e) {
        fprintf(stderr, "AviSynth error: %s\n", e.msg);
        rc = 1;
    } catch (const std::exception& e) {
        fprintf(stderr, "avshost: %s\n", e.what());
        rc = 1;
    }

    return rc;
}
