#include "../core/slang-array-view.h"
#include "../core/slang-basic.h"
#include "../core/slang-blob.h"
#include "slang-tag-version.h"

static const uint8_t g_glslModule[] = {
#include "slang-glsl-module-generated.h"
};

static Slang::StaticBlob g_glslModuleBlob((const void*)g_glslModule, sizeof(g_glslModule));

#if defined(NWB_SLANG_STATIC_GLSL_MODULE)
#define NWB_SLANG_EMBEDDED_MODULE_API
#else
#define NWB_SLANG_EMBEDDED_MODULE_API SLANG_DLL_EXPORT
#endif

extern "C"
{
    NWB_SLANG_EMBEDDED_MODULE_API ISlangBlob* slang_getEmbeddedModule()
    {
        return &g_glslModuleBlob;
    }

    NWB_SLANG_EMBEDDED_MODULE_API const char* slang_getEmbeddedModuleBuildTagString()
    {
        return SLANG_TAG_VERSION;
    }
}
