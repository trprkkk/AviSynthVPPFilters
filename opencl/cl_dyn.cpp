#include "cl_dyn.h"

#include <mutex>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace vpp {
namespace cl {
namespace {

void* g_module = nullptr;
bool g_tried = false;
std::string g_error;
std::mutex g_mutex;

void* openLibrary() {
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA("OpenCL.dll"));
#else
    void* h = dlopen("libOpenCL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!h) h = dlopen("libOpenCL.so", RTLD_NOW | RTLD_LOCAL);
    return h;
#endif
}

void* symbol(void* module, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(module), name));
#else
    return dlsym(module, name);
#endif
}

const char* g_errorStrings[] = {
    "CL_SUCCESS",
    "CL_DEVICE_NOT_FOUND",
    "CL_DEVICE_NOT_AVAILABLE",
    "CL_COMPILER_NOT_AVAILABLE",
    "CL_MEM_OBJECT_ALLOCATION_FAILURE",
    "CL_OUT_OF_RESOURCES",
    "CL_OUT_OF_HOST_MEMORY",
    "CL_PROFILING_INFO_NOT_AVAILABLE",
    "CL_MEM_COPY_OVERLAP",
    "CL_IMAGE_FORMAT_MISMATCH",
    "CL_IMAGE_FORMAT_NOT_SUPPORTED",
    "CL_BUILD_PROGRAM_FAILURE",
    "CL_MAP_FAILURE",
    "CL_MISALIGNED_SUB_BUFFER_OFFSET",
    "CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST",
    "CL_COMPILE_PROGRAM_FAILURE",
    "CL_LINKER_NOT_AVAILABLE",
    "CL_LINK_PROGRAM_FAILURE",
    "CL_DEVICE_PARTITION_FAILED",
    "CL_KERNEL_ARG_INFO_NOT_AVAILABLE",
};

} // namespace

const char* errorString(cl_int code) {
    if (code >= 0) return "CL_SUCCESS";
    const int idx = -code;
    if (idx >= 1 && idx <= static_cast<int>(sizeof(g_errorStrings) / sizeof(g_errorStrings[0]))) {
        return g_errorStrings[idx - 1];
    }
    return "CL_UNKNOWN_ERROR";
}

bool load(Api& api, std::string& err) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_tried) {
        g_tried = true;
        g_module = openLibrary();
        if (!g_module) {
            g_error = "OpenCL runtime not found (OpenCL.dll / libOpenCL.so.1)";
        }
    }
    if (!g_module) {
        err = g_error;
        return false;
    }

    struct Entry { void** slot; const char* name; };
    const Entry entries[] = {
        { reinterpret_cast<void**>(&api.GetPlatformIDs), "clGetPlatformIDs" },
        { reinterpret_cast<void**>(&api.GetDeviceIDs), "clGetDeviceIDs" },
        { reinterpret_cast<void**>(&api.GetDeviceInfo), "clGetDeviceInfo" },
        { reinterpret_cast<void**>(&api.GetPlatformInfo), "clGetPlatformInfo" },
        { reinterpret_cast<void**>(&api.CreateContext), "clCreateContext" },
        { reinterpret_cast<void**>(&api.ReleaseContext), "clReleaseContext" },
        { reinterpret_cast<void**>(&api.CreateCommandQueue), "clCreateCommandQueue" },
        { reinterpret_cast<void**>(&api.ReleaseCommandQueue), "clReleaseCommandQueue" },
        { reinterpret_cast<void**>(&api.CreateProgramWithSource), "clCreateProgramWithSource" },
        { reinterpret_cast<void**>(&api.BuildProgram), "clBuildProgram" },
        { reinterpret_cast<void**>(&api.GetProgramBuildInfo), "clGetProgramBuildInfo" },
        { reinterpret_cast<void**>(&api.ReleaseProgram), "clReleaseProgram" },
        { reinterpret_cast<void**>(&api.CreateKernel), "clCreateKernel" },
        { reinterpret_cast<void**>(&api.ReleaseKernel), "clReleaseKernel" },
        { reinterpret_cast<void**>(&api.SetKernelArg), "clSetKernelArg" },
        { reinterpret_cast<void**>(&api.CreateBuffer), "clCreateBuffer" },
        { reinterpret_cast<void**>(&api.ReleaseMemObject), "clReleaseMemObject" },
        { reinterpret_cast<void**>(&api.EnqueueWriteBuffer), "clEnqueueWriteBuffer" },
        { reinterpret_cast<void**>(&api.EnqueueReadBuffer), "clEnqueueReadBuffer" },
        { reinterpret_cast<void**>(&api.EnqueueNDRangeKernel), "clEnqueueNDRangeKernel" },
        { reinterpret_cast<void**>(&api.Finish), "clFinish" },
    };
    for (const auto& e : entries) {
        *e.slot = symbol(g_module, e.name);
        if (!*e.slot) {
            err = std::string("OpenCL runtime is missing ") + e.name;
            return false;
        }
    }
    return true;
}

} // namespace cl
} // namespace vpp
