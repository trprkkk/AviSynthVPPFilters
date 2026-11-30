// AviSynthVPPFilters - runtime loader for the OpenCL ICD.
//
// Nothing links against OpenCL.lib: the ICD is resolved with LoadLibrary /
// dlopen at first use, so the plugin loads on machines without any OpenCL
// runtime installed and simply reports "not available".
#pragma once

#include <string>

#ifndef CL_TARGET_OPENCL_VERSION
#define CL_TARGET_OPENCL_VERSION 120
#endif
#define CL_NO_PROTOTYPES
#include <CL/cl.h>

namespace vpp {
namespace cl {

struct Api {
    cl_int (CL_API_CALL *GetPlatformIDs)(cl_uint, cl_platform_id*, cl_uint*);
    cl_int (CL_API_CALL *GetDeviceIDs)(cl_platform_id, cl_device_type, cl_uint, cl_device_id*, cl_uint*);
    cl_int (CL_API_CALL *GetDeviceInfo)(cl_device_id, cl_device_info, size_t, void*, size_t*);
    cl_int (CL_API_CALL *GetPlatformInfo)(cl_platform_id, cl_platform_info, size_t, void*, size_t*);
    cl_context (CL_API_CALL *CreateContext)(const cl_context_properties*, cl_uint, const cl_device_id*,
                                            void (CL_API_CALL *)(const char*, const void*, size_t, void*),
                                            void*, cl_int*);
    cl_int (CL_API_CALL *ReleaseContext)(cl_context);
    cl_command_queue (CL_API_CALL *CreateCommandQueue)(cl_context, cl_device_id, cl_command_queue_properties, cl_int*);
    cl_int (CL_API_CALL *ReleaseCommandQueue)(cl_command_queue);
    cl_program (CL_API_CALL *CreateProgramWithSource)(cl_context, cl_uint, const char**, const size_t*, cl_int*);
    cl_int (CL_API_CALL *BuildProgram)(cl_program, cl_uint, const cl_device_id*, const char*,
                                       void (CL_API_CALL *)(cl_program, void*), void*);
    cl_int (CL_API_CALL *GetProgramBuildInfo)(cl_program, cl_device_id, cl_program_build_info, size_t, void*, size_t*);
    cl_int (CL_API_CALL *ReleaseProgram)(cl_program);
    cl_kernel (CL_API_CALL *CreateKernel)(cl_program, const char*, cl_int*);
    cl_int (CL_API_CALL *ReleaseKernel)(cl_kernel);
    cl_int (CL_API_CALL *SetKernelArg)(cl_kernel, cl_uint, size_t, const void*);
    cl_mem (CL_API_CALL *CreateBuffer)(cl_context, cl_mem_flags, size_t, void*, cl_int*);
    cl_int (CL_API_CALL *ReleaseMemObject)(cl_mem);
    cl_int (CL_API_CALL *EnqueueWriteBuffer)(cl_command_queue, cl_mem, cl_bool, size_t, size_t,
                                             const void*, cl_uint, const cl_event*, cl_event*);
    cl_int (CL_API_CALL *EnqueueReadBuffer)(cl_command_queue, cl_mem, cl_bool, size_t, size_t,
                                            void*, cl_uint, const cl_event*, cl_event*);
    cl_int (CL_API_CALL *EnqueueNDRangeKernel)(cl_command_queue, cl_kernel, cl_uint, const size_t*,
                                               const size_t*, const size_t*, cl_uint, const cl_event*, cl_event*);
    cl_int (CL_API_CALL *Finish)(cl_command_queue);
};

// Resolves the ICD once; thread safe. Returns false and fills err on failure.
bool load(Api& api, std::string& err);

const char* errorString(cl_int code);

} // namespace cl
} // namespace vpp
