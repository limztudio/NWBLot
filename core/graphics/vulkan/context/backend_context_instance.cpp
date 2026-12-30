// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "backend_context.h"
#include "backend_context_detail.h"

#include <core/graphics/vulkan/dispatch.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void BackendContext::initDefaultExtensions(){
    m_enabledExtensions.instance.clear();
    m_enabledExtensions.layers.clear();
    m_enabledExtensions.device.clear();

    m_optionalExtensions.instance.clear();
    m_optionalExtensions.layers.clear();
    m_optionalExtensions.device.clear();

    m_rayTracingExtensions.clear();

    for(const auto& e : s_EnabledDeviceExts)
        m_enabledExtensions.device.emplace(GraphicsString(e.name, m_arena), e.feature);

    for(const auto& e : s_OptionalDeviceExts){
        if(e.feature == DeviceExtensionFeature::MeshShader && !m_deviceParams.enableNativeMeshShaders)
            continue;
        m_optionalExtensions.device.emplace(GraphicsString(e.name, m_arena), e.feature);
    }

#if !defined(NWB_FINAL)
    if(m_deviceParams.enableDebugRuntime){
        for(const auto name : s_DebugRequiredInstanceExts)
            m_enabledExtensions.instance.emplace(GraphicsString(name, m_arena));
        m_optionalExtensions.instance.emplace(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME, m_arena);
    }
#endif

    for(const auto& e : s_RayTracingDeviceExtensions)
        m_rayTracingExtensions.emplace(GraphicsString(e.name, m_arena), e.feature);
}

b8 BackendContext::createVulkanInstance(Alloc::ScratchArena& scratchArena){
    VkResult res = VK_SUCCESS;
    m_hdr10ColorSpaceExtensionEnabled = false;

    {
        res = VulkanDetail::InitializeVolkLoader();
        if(res != VK_SUCCESS){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to initialize volk. {}"), ResultToString(res));
            return false;
        }
        m_getInstanceProcAddr = vkGetInstanceProcAddr;
        if(!m_getInstanceProcAddr){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Volk initialized without vkGetInstanceProcAddr."));
            return false;
        }
    }

#ifdef FOUNDATION_PLATFORM_WINDOWS
    if(!m_deviceParams.headlessDevice){
        m_enabledExtensions.instance.emplace(VK_KHR_SURFACE_EXTENSION_NAME, m_arena);
        m_enabledExtensions.instance.emplace(VK_KHR_WIN32_SURFACE_EXTENSION_NAME, m_arena);
        if(m_deviceParams.enableHDR10Output)
            m_optionalExtensions.instance.emplace(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME, m_arena);
    }
#elif defined(FOUNDATION_PLATFORM_LINUX)
    if(!m_deviceParams.headlessDevice){
        m_enabledExtensions.instance.emplace(VK_KHR_SURFACE_EXTENSION_NAME, m_arena);
        if(m_deviceParams.enableHDR10Output)
            m_optionalExtensions.instance.emplace(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME, m_arena);

        LinuxWindowSurface surface;
        surface.surfaceParam() = m_platformSurfaceParam;

        switch(surface.backend()){
        case LinuxWindowBackend::X11:
            m_enabledExtensions.instance.emplace(VK_KHR_XLIB_SURFACE_EXTENSION_NAME, m_arena);
            break;
#if defined(NWB_WITH_WAYLAND)
        case LinuxWindowBackend::Wayland:
            m_enabledExtensions.instance.emplace(VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME, m_arena);
            break;
#endif
        case LinuxWindowBackend::None:
        default:
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Cannot create a Linux surface without a valid native window backend."));
            return false;
        }
    }
#endif

    for(const auto& name : m_deviceParams.requiredBackendInstanceExtensions){
#if defined(NWB_FINAL)
        if(name == VK_EXT_DEBUG_UTILS_EXTENSION_NAME){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: VK_EXT_debug_utils cannot be requested in final builds."));
            return false;
        }
#endif
        m_enabledExtensions.instance.insert(name);
    }
    for(const auto& name : m_deviceParams.optionalBackendInstanceExtensions){
#if defined(NWB_FINAL)
        if(name == VK_EXT_DEBUG_UTILS_EXTENSION_NAME)
            continue;
#endif
        m_optionalExtensions.instance.insert(name);
    }

    for(const auto& name : m_deviceParams.requiredBackendLayers){
#if defined(NWB_FINAL)
        if(name == VulkanDetail::s_ValidationLayerName){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: VK_LAYER_KHRONOS_validation cannot be requested in final builds."));
            return false;
        }
#endif
        m_enabledExtensions.layers.insert(name);
    }
    for(const auto& name : m_deviceParams.optionalBackendLayers){
#if defined(NWB_FINAL)
        if(name == VulkanDetail::s_ValidationLayerName)
            continue;
#endif
        m_optionalExtensions.layers.insert(name);
    }

    using ScratchExtensionSet = HashSet<VulkanDetail::ScratchString, Alloc::ScratchArena, ExtensionNameHasher, ExtensionNameEqualTo>;
    ScratchExtensionSet requiredExtensions(0, ExtensionNameHasher(), ExtensionNameEqualTo(), scratchArena);
    requiredExtensions.reserve(m_enabledExtensions.instance.size());
    for(const auto& name : m_enabledExtensions.instance){
        if(!requiredExtensions.emplace(AStringView(name), scratchArena).second){
            FOUNDATION_ASSERT(false);
            return false;
        }
    }

    uint32_t extensionCount = 0;
    res = vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate instance extension count. {}"), ResultToString(res));
        return false;
    }
    Vector<VkExtensionProperties, Alloc::ScratchArena> availableExtensions(extensionCount, scratchArena);
    res = vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, availableExtensions.data());
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate instance extensions. {}"), ResultToString(res));
        return false;
    }

    for(const auto& ext : availableExtensions){
        const AStringView name(ext.extensionName, FOUNDATION_STRNLEN(ext.extensionName, VK_MAX_EXTENSION_NAME_SIZE));
        const b8 enableOptionalExtension = m_optionalExtensions.instance.find(name) != m_optionalExtensions.instance.end();
        requiredExtensions.erase(name);
        if(enableOptionalExtension)
            m_enabledExtensions.instance.emplace(name, m_arena);
    }

    if(!requiredExtensions.empty()){
        auto ss = VulkanDetail::ScratchStringStream(s_FileOpenWrite, scratchArena);
        ss << "Cannot create a Vulkan instance because the following required extension(s) are not supported:";
        for(const auto& ext : requiredExtensions)
            ss << "\n  - " << ext;
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: {}"), ConvertString(ss.str()));
        return false;
    }

    {
        auto ss = VulkanDetail::ScratchStringStream(s_FileOpenWrite, scratchArena);
        ss << "Vulkan: Enabled instance extensions:";
        for(const auto& ext : m_enabledExtensions.instance)
            ss << "\n    " << ext;
        NWB_LOGGER_INFO(ConvertString(ss.str()));
    }

    ScratchExtensionSet requiredLayers(0, ExtensionNameHasher(), ExtensionNameEqualTo(), scratchArena);
    requiredLayers.reserve(m_enabledExtensions.layers.size());
    for(const auto& name : m_enabledExtensions.layers){
        if(!requiredLayers.emplace(AStringView(name), scratchArena).second){
            FOUNDATION_ASSERT(false);
            return false;
        }
    }

    uint32_t layerCount = 0;
    res = vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate layer count. {}"), ResultToString(res));
        return false;
    }
    Vector<VkLayerProperties, Alloc::ScratchArena> availableLayers(layerCount, scratchArena);
    res = vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate layers. {}"), ResultToString(res));
        return false;
    }

    for(const auto& layer : availableLayers){
        const AStringView name(layer.layerName, FOUNDATION_STRNLEN(layer.layerName, VK_MAX_EXTENSION_NAME_SIZE));
        const b8 enableOptionalLayer = m_optionalExtensions.layers.find(name) != m_optionalExtensions.layers.end();
        requiredLayers.erase(name);
        if(enableOptionalLayer)
            m_enabledExtensions.layers.emplace(name, m_arena);
    }

    if(!requiredLayers.empty()){
        auto ss = VulkanDetail::ScratchStringStream(s_FileOpenWrite, scratchArena);
        ss << "Cannot create a Vulkan instance because the following required layer(s) are not supported:";
        for(const auto& ext : requiredLayers)
            ss << "\n  - " << ext;
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: {}"), ConvertString(ss.str()));
        return false;
    }

    m_hdr10ColorSpaceExtensionEnabled = isInstanceExtensionEnabled(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);

#if !defined(NWB_FINAL)
    if(m_deviceParams.enableDebugRuntime && isLayerEnabled(VulkanDetail::s_ValidationLayerName) && !isInstanceExtensionEnabled(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME)){
        const VulkanDetail::ScratchString validationLayerName(VulkanDetail::s_ValidationLayerName, scratchArena);
        uint32_t layerExtCount = 0;
        if(vkEnumerateInstanceExtensionProperties(validationLayerName.c_str(), &layerExtCount, nullptr) == VK_SUCCESS && layerExtCount > 0){
            Vector<VkExtensionProperties, Alloc::ScratchArena> layerExts(layerExtCount, scratchArena);
            if(vkEnumerateInstanceExtensionProperties(validationLayerName.c_str(), &layerExtCount, layerExts.data()) == VK_SUCCESS){
                for(const auto& ext : layerExts){
                    const AStringView name(ext.extensionName, FOUNDATION_STRNLEN(ext.extensionName, VK_MAX_EXTENSION_NAME_SIZE));
                    if(name == VK_EXT_LAYER_SETTINGS_EXTENSION_NAME){
                        m_enabledExtensions.instance.emplace(name, m_arena);
                        break;
                    }
                }
            }
        }
    }
#endif

    {
        auto ss = VulkanDetail::ScratchStringStream(s_FileOpenWrite, scratchArena);
        ss << "Vulkan: Enabled layers:";
        for(const auto& layer : m_enabledExtensions.layers)
            ss << "\n    " << layer;
        NWB_LOGGER_INFO(ConvertString(ss.str()));
    }

    Vector<const char*, Alloc::ScratchArena> instanceExtVec(scratchArena);
    instanceExtVec.reserve(m_enabledExtensions.instance.size());
    for(const auto& extensionName : m_enabledExtensions.instance)
        instanceExtVec.push_back(extensionName.c_str());

    Vector<const char*, Alloc::ScratchArena> layerVec(scratchArena);
    layerVec.reserve(m_enabledExtensions.layers.size());
    for(const auto& layerName : m_enabledExtensions.layers)
        layerVec.push_back(layerName.c_str());

    VkApplicationInfo applicationInfo = {};
    applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    applicationInfo.pApplicationName = s_AppName.data();
    applicationInfo.applicationVersion = static_cast<uint32_t>(s_AppVersion);
    applicationInfo.pEngineName = s_AppName.data();
    applicationInfo.engineVersion = static_cast<uint32_t>(s_EngineVersion);

    res = vkEnumerateInstanceVersion(&applicationInfo.apiVersion);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate instance version. {}"), ResultToString(res));
        return false;
    }

    if(applicationInfo.apiVersion < s_MinimumVersion){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: API version {}.{}.{} is too low, at least {}.{}.{} is required.")
            , VK_API_VERSION_MAJOR(applicationInfo.apiVersion)
            , VK_API_VERSION_MINOR(applicationInfo.apiVersion)
            , VK_API_VERSION_PATCH(applicationInfo.apiVersion)
            , VK_API_VERSION_MAJOR(s_MinimumVersion)
            , VK_API_VERSION_MINOR(s_MinimumVersion)
            , VK_API_VERSION_PATCH(s_MinimumVersion)
        );
        return false;
    }

    if(VK_API_VERSION_VARIANT(applicationInfo.apiVersion) != 0){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Unexpected API variant: {}"), VK_API_VERSION_VARIANT(applicationInfo.apiVersion));
        return false;
    }

#if !defined(NWB_FINAL)
    const b8 debugPrintfValidationEnabled = m_deviceParams.enableDebugRuntime
        && isLayerEnabled(VulkanDetail::s_ValidationLayerName)
        && isInstanceExtensionEnabled(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
    if(m_deviceParams.enableDebugRuntime){
        auto ss = VulkanDetail::ScratchStringStream(s_FileOpenWrite, scratchArena);
        ss << "Vulkan GPU debug: instance setup"
           << "\n    Vulkan API: " << VulkanDetail::VulkanVersionToString(scratchArena, applicationInfo.apiVersion)
           << "\n    validation layer enabled: " << BoolToYesNoText(isLayerEnabled(VulkanDetail::s_ValidationLayerName))
           << "\n    debug utils extension enabled: " << BoolToYesNoText(isInstanceExtensionEnabled(VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
           << "\n    debug printf validation enabled: " << BoolToYesNoText(debugPrintfValidationEnabled)
           << "\n    enabled instance extensions: " << m_enabledExtensions.instance.size()
           << "\n    enabled layers: " << m_enabledExtensions.layers.size()
        ;
        NWB_LOGGER_ESSENTIAL_INFO(ConvertString(ss.str()));
    }
#endif

    VkInstanceCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &applicationInfo;
    createInfo.enabledLayerCount = static_cast<u32>(layerVec.size());
    createInfo.ppEnabledLayerNames = layerVec.data();
    createInfo.enabledExtensionCount = static_cast<u32>(instanceExtVec.size());
    createInfo.ppEnabledExtensionNames = instanceExtVec.data();
#if !defined(NWB_FINAL)
    const VkBool32 printfEnabledValue = VK_TRUE;
    const char* const reportFlagsValues[3] = {
        "error",
        "warn",
        "info",
    };
    const char* const messageIdFilterValues[1] = {
        "WARNING-Setting-Limit-Adjusted",
    };
    const VulkanDetail::ScratchString validationLayerSettingName(VulkanDetail::s_ValidationLayerName, scratchArena);
    const VkLayerSettingEXT validationLayerSettings[3] = {
        { validationLayerSettingName.c_str(), "printf_enable", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1u, &printfEnabledValue },
        { validationLayerSettingName.c_str(), "report_flags", VK_LAYER_SETTING_TYPE_STRING_EXT, 3u, reportFlagsValues },
        { validationLayerSettingName.c_str(), "message_id_filter", VK_LAYER_SETTING_TYPE_STRING_EXT, 1u, messageIdFilterValues },
    };
    VkLayerSettingsCreateInfoEXT layerSettingsCreateInfo = {};
    if(debugPrintfValidationEnabled){
        layerSettingsCreateInfo.sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT;
        layerSettingsCreateInfo.settingCount = 3u;
        layerSettingsCreateInfo.pSettings = validationLayerSettings;
        createInfo.pNext = &layerSettingsCreateInfo;
    }
#endif

    res = vkCreateInstance(&createInfo, nullptr, &m_vulkanInstance);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create instance. {}"), ResultToString(res));
        return false;
    }

    VulkanDetail::LoadVolkInstanceDispatch(m_instanceDispatch, m_vulkanInstance);

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if !defined(NWB_FINAL)
void BackendContext::installDebugMessenger(){
    VkResult res = VK_SUCCESS;

    if(!m_instanceDispatch.vkCreateDebugUtilsMessengerEXT){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan GPU debug: vkCreateDebugUtilsMessengerEXT is unavailable; validation messages will not be routed to the logger."));
        return;
    }

    VkDebugUtilsMessengerCreateInfoEXT createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    createInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT;
    createInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    createInfo.pfnUserCallback = VulkanDetail::VulkanDebugCallback;

    res = m_instanceDispatch.vkCreateDebugUtilsMessengerEXT(m_vulkanInstance, &createInfo, nullptr, &m_debugUtilsMessenger);
    if(res != VK_SUCCESS){
        m_debugUtilsMessenger = VK_NULL_HANDLE;
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to install debug messenger. {}"), ResultToString(res));
    }
    else
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Vulkan GPU debug: debug utils messenger installed."));
}
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

