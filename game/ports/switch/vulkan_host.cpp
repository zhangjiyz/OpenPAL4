#include "vulkan_host.h"
#include "../../render/vulkan/presentation_pacer.h"
#include "../../render/vulkan/scene_sampling.h"
#include "vulkan_dispatch.h"
#include "vulkan_shader_paths.h"
#include "resource_limits_report.h"
#include "core/base/frame_profile.h"
#include <switch.h>
#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance,const char*);
namespace pal4::switch_game {
namespace {
template<class T>T Required(PFN_vkVoidFunction p,const char* name){if(!p)throw std::runtime_error(std::string("missing Vulkan function: ")+name);return reinterpret_cast<T>(p);}
void Check(VkResult r,const char* where){if(r!=VK_SUCCESS)throw std::runtime_error(std::string(where)+": "+std::to_string(int(r)));}
}
struct VulkanHost::Impl {
 vulkan::PresentationPacer pacer;
 float sceneAnisotropy{1.f};
 VkInstance instance{};VkSurfaceKHR surface{};VkPhysicalDevice physical{};VkDevice device{};VkQueue queue{};uint32_t family{};
 PFN_vkGetDeviceProcAddr getDevice{};VkSwapchainKHR swapchain{};VkFormat format{};VkExtent2D extent{};
 std::vector<VkImage> images;std::vector<VkSemaphore> finished;
 VkImage colorImage{};VkDeviceMemory colorMemory{};VkImageView colorView{};
 struct SceneSlot {VkCommandBuffer command{};VkFence fence{};bool timestampPending{};};
 std::array<SceneSlot,VulkanHost::kFrameSlotCount> sceneSlots{};
 uint32_t sceneSlot{},lastSubmittedSlot{};
 VkCommandPool pool{};VkCommandBuffer command{},blitCommand{};VkSemaphore acquired{};VkFence fence{},blitFence{};uint32_t imageIndex{};
 std::function<void()> retireSwapchainAttachments;
 VkPresentModeKHR presentMode=VK_PRESENT_MODE_FIFO_KHR;
 bool frame{},offscreen{},needsResize{},failed{},dispatchBound{},uncapped{},imageAcquired{};
 VkQueryPool timestamps{};uint32_t timestampBits{};float timestampPeriod{};
 bool sceneTimestampRecording{},blitTimestampPending{};
 VulkanHost::GpuTiming gpuTiming{};
 PFN_vkCmdResetQueryPool cmdResetQuery{};PFN_vkCmdWriteTimestamp cmdTimestamp{};
 PFN_vkGetQueryPoolResults queryResults{};PFN_vkDestroyQueryPool destroyQuery{};
 void InitTimestamps(){
     if(!presentWorker.joinable())return;
     uint32_t n{};I<PFN_vkGetPhysicalDeviceQueueFamilyProperties>("vkGetPhysicalDeviceQueueFamilyProperties")(physical,&n,nullptr);
     std::vector<VkQueueFamilyProperties> q(n);
     I<PFN_vkGetPhysicalDeviceQueueFamilyProperties>("vkGetPhysicalDeviceQueueFamilyProperties")(physical,&n,q.data());
     if(family>=n || !q[family].timestampValidBits)return;
     VkPhysicalDeviceProperties properties{};I<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties")(physical,&properties);
     if(!(properties.limits.timestampPeriod>0.f))return;
     const auto create=reinterpret_cast<PFN_vkCreateQueryPool>(getDevice(device,"vkCreateQueryPool"));
     destroyQuery=reinterpret_cast<PFN_vkDestroyQueryPool>(getDevice(device,"vkDestroyQueryPool"));
     cmdResetQuery=reinterpret_cast<PFN_vkCmdResetQueryPool>(getDevice(device,"vkCmdResetQueryPool"));
     cmdTimestamp=reinterpret_cast<PFN_vkCmdWriteTimestamp>(getDevice(device,"vkCmdWriteTimestamp"));
     queryResults=reinterpret_cast<PFN_vkGetQueryPoolResults>(getDevice(device,"vkGetQueryPoolResults"));
     if(!create||!destroyQuery||!cmdResetQuery||!cmdTimestamp||!queryResults)return;
     VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};ci.queryType=VK_QUERY_TYPE_TIMESTAMP;ci.queryCount=6;
     if(create(device,&ci,nullptr,&timestamps)!=VK_SUCCESS){timestamps=VK_NULL_HANDLE;return;}
     timestampBits=q[family].timestampValidBits;timestampPeriod=properties.limits.timestampPeriod;gpuTiming.supported=true;
 }
 void ReadTimestamps(uint32_t first,bool& pending,bool& valid,double& milliseconds){
     if(!pending || !timestamps)return;
     uint64_t values[4]{};
     const auto r=queryResults(device,timestamps,first,2,sizeof(values),values,2*sizeof(uint64_t),
                               VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
     pending=false;valid=false;
     if(r!=VK_SUCCESS || !values[1] || !values[3])return;
     const uint64_t mask=timestampBits>=64?~uint64_t{0}:((uint64_t{1}<<timestampBits)-1);
     milliseconds=double((values[2]-values[0])&mask)*double(timestampPeriod)/1000000.0;valid=true;
 }

 // Only the owner thread manipulates Vulkan state. The worker borrows copies
 // of handles for one present and never outlives the host/device.
 std::thread presentWorker;
 std::mutex presentMutex;
 std::condition_variable presentCondition;
 bool presentStop{},presentPending{},presentComplete{};
 VkResult presentResult{VK_SUCCESS};
 PFN_vkQueuePresentKHR presentFunction{};
 VkQueue presentQueue{};
 VkSwapchainKHR presentSwapchain{};
 VkSemaphore presentSemaphore{};
 uint32_t presentImage{};
 void StartPresentWorker(){
     const char* enabled=std::getenv("PAL4_SWITCH_ASYNC_PRESENT");
     if(enabled && std::strcmp(enabled,"0")==0)return;
     presentFunction=D<PFN_vkQueuePresentKHR>("vkQueuePresentKHR");
     try {presentWorker=std::thread([this]{
         std::unique_lock<std::mutex> lock(presentMutex);
         for(;;){
             presentCondition.wait(lock,[this]{return presentStop || (presentPending && !presentComplete);});
             if(presentStop)break;
             const auto q=presentQueue;const auto swap=presentSwapchain;
             const auto semaphore=presentSemaphore;const auto index=presentImage;
             lock.unlock();
             VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
             info.waitSemaphoreCount=1;info.pWaitSemaphores=&semaphore;
             info.swapchainCount=1;info.pSwapchains=&swap;info.pImageIndices=&index;
             // Only the presenting thread paces; scene recording can overlap.
             pacer.Wait();
             const auto result=presentFunction(q,&info);
             lock.lock();presentResult=result;presentComplete=true;presentCondition.notify_all();
         }
     });} catch(const std::system_error&) {
         // The existing synchronous presentation remains available when a
         // host thread cannot be created.
         presentFunction=nullptr;
     }
 }
 void WaitPresent(){
     if(!presentWorker.joinable())return;
     VkResult result;
     {
         portable::profile::Scope timing("vulkan.queue.wait_present");
         std::unique_lock<std::mutex> lock(presentMutex);
         if(!presentPending)return;
         presentCondition.wait(lock,[this]{return presentComplete;});
         result=presentResult;presentPending=false;presentComplete=false;
     }
     if(result==VK_ERROR_OUT_OF_DATE_KHR || result==VK_SUBOPTIMAL_KHR)needsResize=true;
     else if(result!=VK_SUCCESS){failed=true;Check(result,"present frame");}
 }
 void StopPresentWorker()noexcept{
     if(!presentWorker.joinable())return;
     {std::unique_lock<std::mutex> lock(presentMutex);
      if(presentPending)presentCondition.wait(lock,[this]{return presentComplete;});
      presentStop=true;presentCondition.notify_all();}
     presentWorker.join();
 }
 void QueuePresent(VkSemaphore semaphore){
     if(!presentWorker.joinable()){
         VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
         info.waitSemaphoreCount=1;info.pWaitSemaphores=&semaphore;
         info.swapchainCount=1;info.pSwapchains=&swapchain;info.pImageIndices=&imageIndex;
         pacer.Wait();
         portable::profile::Scope timing("vulkan.queue.present");
         const auto result=D<PFN_vkQueuePresentKHR>("vkQueuePresentKHR")(queue,&info);
         if(result==VK_ERROR_OUT_OF_DATE_KHR || result==VK_SUBOPTIMAL_KHR)needsResize=true;
         else Check(result,"present frame");
         return;
     }
     std::lock_guard<std::mutex> lock(presentMutex);
     if(presentPending)throw std::logic_error("Switch present already pending");
     presentQueue=queue;presentSwapchain=swapchain;presentSemaphore=semaphore;presentImage=imageIndex;
     presentPending=true;presentComplete=false;presentCondition.notify_all();
 }

 template<class T>T I(const char* name)const{return Required<T>(vkGetInstanceProcAddr(instance,name),name);}
 template<class T>T D(const char* name)const{return Required<T>(getDevice(device,name),name);}
#define I(n) I<PFN_##n>(#n)
#define D(n) D<PFN_##n>(#n)
 VkPresentModeKHR ChoosePresentMode()const {
     const auto query=I(vkGetPhysicalDeviceSurfacePresentModesKHR);
     std::uint32_t count{};
     if(query(physical,surface,&count,nullptr)!=VK_SUCCESS || !count)return VK_PRESENT_MODE_FIFO_KHR;
     std::vector<VkPresentModeKHR> supported(count);
     if(query(physical,surface,&count,supported.data())!=VK_SUCCESS)return VK_PRESENT_MODE_FIFO_KHR;
     supported.resize(count);
     const auto has=[&](VkPresentModeKHR mode){return std::find(supported.begin(),supported.end(),mode)!=supported.end();};
     if(uncapped && has(VK_PRESENT_MODE_IMMEDIATE_KHR))return VK_PRESENT_MODE_IMMEDIATE_KHR;
     if(has(VK_PRESENT_MODE_MAILBOX_KHR))return VK_PRESENT_MODE_MAILBOX_KHR;
     return VK_PRESENT_MODE_FIFO_KHR;
 }
 void DestroySwapchain(){if(swapchain && retireSwapchainAttachments)retireSwapchainAttachments();for(auto s:finished)D(vkDestroySemaphore)(device,s,nullptr);finished.clear();if(colorView)D(vkDestroyImageView)(device,colorView,nullptr);if(colorImage)D(vkDestroyImage)(device,colorImage,nullptr);if(colorMemory)D(vkFreeMemory)(device,colorMemory,nullptr);colorView={};colorImage={};colorMemory={};images.clear();if(swapchain)D(vkDestroySwapchainKHR)(device,swapchain,nullptr);swapchain=VK_NULL_HANDLE;}
 ~Impl(){StopPresentWorker();try{if(device){D(vkDeviceWaitIdle)(device);DestroySwapchain();if(timestamps && destroyQuery)destroyQuery(device,timestamps,nullptr);if(blitFence)D(vkDestroyFence)(device,blitFence,nullptr);for(auto& slot:sceneSlots)if(slot.fence)D(vkDestroyFence)(device,slot.fence,nullptr);if(acquired)D(vkDestroySemaphore)(device,acquired,nullptr);if(pool)D(vkDestroyCommandPool)(device,pool,nullptr);if(dispatchBound)UnbindVulkanDispatch(instance,device);D(vkDestroyDevice)(device,nullptr);}if(surface)I(vkDestroySurfaceKHR)(instance,surface,nullptr);if(instance)I(vkDestroyInstance)(instance,nullptr);}catch(...){}}
 bool CreateSwapchain(){VkSurfaceCapabilitiesKHR caps{};Check(I(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)(physical,surface,&caps),"surface capabilities");uint32_t n{};Check(I(vkGetPhysicalDeviceSurfaceFormatsKHR)(physical,surface,&n,nullptr),"surface formats count");if(!n)throw std::runtime_error("no surface format");std::vector<VkSurfaceFormatKHR> formats(n);Check(I(vkGetPhysicalDeviceSurfaceFormatsKHR)(physical,surface,&n,formats.data()),"surface formats");auto chosen=formats.front();if(chosen.format==VK_FORMAT_UNDEFINED)chosen.format=VK_FORMAT_R8G8B8A8_UNORM;
  auto size=caps.currentExtent;if(size.width==std::numeric_limits<uint32_t>::max())size={std::clamp(1280u,caps.minImageExtent.width,caps.maxImageExtent.width),std::clamp(720u,caps.minImageExtent.height,caps.maxImageExtent.height)};if(!size.width||!size.height)return false;
  if(!(caps.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT))throw std::runtime_error("surface lacks transfer destination usage");VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};ci.surface=surface;ci.minImageCount=caps.minImageCount;ci.imageFormat=chosen.format;ci.imageColorSpace=chosen.colorSpace;ci.imageExtent=size;ci.imageArrayLayers=1;ci.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT;ci.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE;ci.preTransform=caps.currentTransform;const auto alpha=caps.supportedCompositeAlpha;ci.compositeAlpha=static_cast<VkCompositeAlphaFlagBitsKHR>(alpha&(~alpha+1));ci.presentMode=ChoosePresentMode();ci.clipped=VK_TRUE;ci.oldSwapchain=swapchain;
  VkSwapchainKHR next{};Check(D(vkCreateSwapchainKHR)(device,&ci,nullptr,&next),"create swapchain");DestroySwapchain();swapchain=next;format=VK_FORMAT_R8G8B8A8_UNORM;extent=size;Check(D(vkGetSwapchainImagesKHR)(device,swapchain,&n,nullptr),"swapchain images count");images.resize(n);Check(D(vkGetSwapchainImagesKHR)(device,swapchain,&n,images.data()),"swapchain images");images.resize(n);
  VkFormatProperties sourceFeatures{},destinationFeatures{};I(vkGetPhysicalDeviceFormatProperties)(physical,format,&sourceFeatures);I(vkGetPhysicalDeviceFormatProperties)(physical,chosen.format,&destinationFeatures);if(!(sourceFeatures.optimalTilingFeatures&VK_FORMAT_FEATURE_BLIT_SRC_BIT)||!(destinationFeatures.optimalTilingFeatures&VK_FORMAT_FEATURE_BLIT_DST_BIT))throw std::runtime_error("Switch VI blit format unsupported");
  VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};imageInfo.imageType=VK_IMAGE_TYPE_2D;imageInfo.format=format;imageInfo.extent={size.width,size.height,1};imageInfo.mipLevels=imageInfo.arrayLayers=1;imageInfo.samples=VK_SAMPLE_COUNT_1_BIT;imageInfo.tiling=VK_IMAGE_TILING_OPTIMAL;imageInfo.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;imageInfo.sharingMode=VK_SHARING_MODE_EXCLUSIVE;Check(D(vkCreateImage)(device,&imageInfo,nullptr,&colorImage),"create VI source image");VkMemoryRequirements req{};D(vkGetImageMemoryRequirements)(device,colorImage,&req);VkPhysicalDeviceMemoryProperties mp{};I(vkGetPhysicalDeviceMemoryProperties)(physical,&mp);uint32_t type=0;for(;type<mp.memoryTypeCount;++type)if((req.memoryTypeBits&(1u<<type))&&(mp.memoryTypes[type].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))break;if(type==mp.memoryTypeCount){type=0;for(;type<mp.memoryTypeCount;++type)if(req.memoryTypeBits&(1u<<type))break;}if(type==mp.memoryTypeCount)throw std::runtime_error("no VI source image memory");VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=type;Check(D(vkAllocateMemory)(device,&ai,nullptr,&colorMemory),"allocate VI source image");Check(D(vkBindImageMemory)(device,colorImage,colorMemory,0),"bind VI source image");VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};vi.image=colorImage;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=format;vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};Check(D(vkCreateImageView)(device,&vi,nullptr,&colorView),"create VI source view");
  for(std::size_t i=0;i<images.size();++i){VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};VkSemaphore semaphore{};Check(D(vkCreateSemaphore)(device,&si,nullptr,&semaphore),"present semaphore");finished.push_back(semaphore);}presentMode=ci.presentMode;needsResize=false;return true;
 }
 void BeginCommands(bool isOffscreen){Check(D(vkResetCommandBuffer)(command,0),"reset command buffer");VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;Check(D(vkBeginCommandBuffer)(command,&bi),"begin command buffer");frame=true;offscreen=isOffscreen;}
};
VulkanHost::VulkanHost(vulkan::RenderPreferences preferences):impl_(std::make_unique<Impl>()){
 impl_->pacer=vulkan::PresentationPacer(preferences.frameRateLimit);
 auto& s=*impl_;VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.pApplicationName="PAL4";app.apiVersion=VK_API_VERSION_1_2;const char* extensions[]={VK_KHR_SURFACE_EXTENSION_NAME,VK_NN_VI_SURFACE_EXTENSION_NAME};VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ci.pApplicationInfo=&app;ci.enabledExtensionCount=2;ci.ppEnabledExtensionNames=extensions;Check(s.I(vkCreateInstance)(&ci,nullptr,&s.instance),"create instance");
 VkViSurfaceCreateInfoNN vi{VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN};vi.window=nwindowGetDefault();if(!vi.window)throw std::runtime_error("Switch native window unavailable");Check(s.I(vkCreateViSurfaceNN)(s.instance,&vi,nullptr,&s.surface),"create VI surface");uint32_t n{};Check(s.I(vkEnumeratePhysicalDevices)(s.instance,&n,nullptr),"physical count");std::vector<VkPhysicalDevice> gpus(n);Check(s.I(vkEnumeratePhysicalDevices)(s.instance,&n,gpus.data()),"physical devices");
 for(auto gpu:gpus){VkPhysicalDeviceProperties p{};s.I(vkGetPhysicalDeviceProperties)(gpu,&p);if(p.apiVersion<VK_API_VERSION_1_2)continue;uint32_t count{};s.I(vkGetPhysicalDeviceQueueFamilyProperties)(gpu,&count,nullptr);std::vector<VkQueueFamilyProperties> q(count);s.I(vkGetPhysicalDeviceQueueFamilyProperties)(gpu,&count,q.data());for(uint32_t i=0;i<count;i++){VkBool32 present{};Check(s.I(vkGetPhysicalDeviceSurfaceSupportKHR)(gpu,i,s.surface,&present),"surface support");if(q[i].queueCount&&(q[i].queueFlags&VK_QUEUE_GRAPHICS_BIT)&&present){s.physical=gpu;s.family=i;break;}}if(s.physical)break;}if(!s.physical)throw std::runtime_error("no Vulkan 1.2 graphics/presentation device");
 float priority=1;VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=s.family;qi.queueCount=1;qi.pQueuePriorities=&priority;const char* deviceExtensions[]={VK_KHR_SWAPCHAIN_EXTENSION_NAME};VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;di.enabledExtensionCount=1;di.ppEnabledExtensionNames=deviceExtensions;
 VkPhysicalDeviceFeatures features{};
 if(preferences.anisotropy>1){
     VkPhysicalDeviceFeatures supported{};
     VkPhysicalDeviceProperties properties{};
     s.I(vkGetPhysicalDeviceFeatures)(s.physical,&supported);
     s.I(vkGetPhysicalDeviceProperties)(s.physical,&properties);
     s.sceneAnisotropy=vulkan::ResolveSceneAnisotropy(preferences.anisotropy,supported.samplerAnisotropy,
                                                     properties.limits.maxSamplerAnisotropy);
     if(s.sceneAnisotropy>1.f){
         features.samplerAnisotropy=VK_TRUE;
         di.pEnabledFeatures=&features;
     }
 }
 Check(s.I(vkCreateDevice)(s.physical,&di,nullptr,&s.device),"create device");s.getDevice=s.I(vkGetDeviceProcAddr);BindVulkanDispatch(s.instance,s.device);s.dispatchBound=true;s.D(vkGetDeviceQueue)(s.device,s.family,0,&s.queue);
 VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pi.queueFamilyIndex=s.family;Check(s.D(vkCreateCommandPool)(s.device,&pi,nullptr,&s.pool),"create command pool");VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ai.commandPool=s.pool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;Check(s.D(vkAllocateCommandBuffers)(s.device,&ai,&s.command),"allocate command buffer");VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};Check(s.D(vkCreateSemaphore)(s.device,&si,nullptr,&s.acquired),"acquire semaphore");VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};fi.flags=VK_FENCE_CREATE_SIGNALED_BIT;Check(s.D(vkCreateFence)(s.device,&fi,nullptr,&s.fence),"create frame fence");
 s.sceneSlots[0].command=s.command;s.sceneSlots[0].fence=s.fence;
 Check(s.D(vkAllocateCommandBuffers)(s.device,&ai,&s.sceneSlots[1].command),"allocate second scene command buffer");
 Check(s.D(vkCreateFence)(s.device,&fi,nullptr,&s.sceneSlots[1].fence),"create second scene fence");
 s.CreateSwapchain();s.StartPresentWorker();
 if(s.presentWorker.joinable()){
     Check(s.D(vkAllocateCommandBuffers)(s.device,&ai,&s.blitCommand),"allocate blit command buffer");
     Check(s.D(vkCreateFence)(s.device,&fi,nullptr,&s.blitFence),"create blit fence");
     s.InitTimestamps();
 }
}
VulkanHost::~VulkanHost()=default;
bool VulkanHost::BeginFrame(){
    auto& s=*impl_;if(s.failed||s.frame)throw std::logic_error("invalid Switch Vulkan frame state");
    try {
        const bool deferred=s.presentWorker.joinable();
        if(!deferred) s.WaitPresent();
        const auto next=(s.sceneSlot+1u)%s.sceneSlots.size();
        // Reuse recording resources only after the slot's last submission.
        // The previous blit is still waited before submitting to the shared color image.
        const auto waitSlot=deferred?next:s.lastSubmittedSlot;
        {portable::profile::Scope timing("vulkan.begin.fence_wait");
         Check(s.D(vkWaitForFences)(s.device,1,&s.sceneSlots[waitSlot].fence,VK_TRUE,UINT64_MAX),"wait frame slot");}
        s.ReadTimestamps(static_cast<uint32_t>(waitSlot)*2,s.sceneSlots[waitSlot].timestampPending,s.gpuTiming.sceneValid,s.gpuTiming.sceneMs);
        if(deferred && (!s.swapchain || s.needsResize)) s.WaitPresent();
        if(!s.swapchain||s.needsResize){
            Check(s.D(vkDeviceWaitIdle)(s.device),"wait before swapchain rebuild");
            if(!s.CreateSwapchain())return false;
        }
        s.imageAcquired=false;
        if(!deferred){
            const auto r=s.D(vkAcquireNextImageKHR)(s.device,s.swapchain,UINT64_MAX,s.acquired,VK_NULL_HANDLE,&s.imageIndex);
            if(r==VK_ERROR_OUT_OF_DATE_KHR){s.needsResize=true;return false;}
            if(r!=VK_SUCCESS&&r!=VK_SUBOPTIMAL_KHR)Check(r,"acquire image");
            s.imageAcquired=true;s.needsResize=(r==VK_SUBOPTIMAL_KHR);
        }
        s.sceneSlot=static_cast<uint32_t>(next);s.command=s.sceneSlots[next].command;s.fence=s.sceneSlots[next].fence;
        {portable::profile::Scope timing("vulkan.begin.commands");s.BeginCommands(false);}
        s.sceneTimestampRecording=s.timestamps && portable::profile::active;
        if(s.sceneTimestampRecording){const auto query=s.sceneSlot*2;s.cmdResetQuery(s.command,s.timestamps,query,2);s.cmdTimestamp(s.command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,s.timestamps,query);}
        return true;
    }catch(...){s.failed=true;throw;}
}
void VulkanHost::SubmitAndPresent() {
    auto& s=*impl_;
    if(s.failed || !s.frame || s.offscreen)throw std::logic_error("no Switch swapchain frame");
    try {
        if(s.presentWorker.joinable()) {
            // Wait only after the next CPU frame has been recorded. The old
            // blit is the last reader of the shared main color image.
            s.WaitPresent();
            {portable::profile::Scope timing("vulkan.queue.wait_blit");
             Check(s.D(vkWaitForFences)(s.device,1,&s.blitFence,VK_TRUE,UINT64_MAX),"wait previous blit");}
            s.ReadTimestamps(4,s.blitTimestampPending,s.gpuTiming.blitValid,s.gpuTiming.blitMs);
            if(s.sceneTimestampRecording)s.cmdTimestamp(s.command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,s.timestamps,s.sceneSlot*2+1);
            Check(s.D(vkEndCommandBuffer)(s.command),"end scene frame");
            Check(s.D(vkResetFences)(s.device,1,&s.fence),"reset scene fence");
            VkSubmitInfo scene{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            scene.commandBufferCount=1;scene.pCommandBuffers=&s.command;
            {portable::profile::Scope timing("vulkan.queue.submit_scene");
             Check(s.D(vkQueueSubmit)(s.queue,1,&scene,s.fence),"submit scene frame");}
            s.lastSubmittedSlot=s.sceneSlot;
            s.sceneSlots[s.sceneSlot].timestampPending=s.sceneTimestampRecording;s.sceneTimestampRecording=false;
            s.frame=false;
            if(!s.needsResize) {
                const auto r=s.D(vkAcquireNextImageKHR)(s.device,s.swapchain,UINT64_MAX,s.acquired,VK_NULL_HANDLE,&s.imageIndex);
                if(r==VK_ERROR_OUT_OF_DATE_KHR)s.needsResize=true;
                else {
                    if(r!=VK_SUCCESS && r!=VK_SUBOPTIMAL_KHR)Check(r,"acquire image");
                    s.imageAcquired=true;
                    if(r==VK_SUBOPTIMAL_KHR)s.needsResize=true;
                }
            }
            if(!s.imageAcquired)return;
            Check(s.D(vkResetCommandBuffer)(s.blitCommand,0),"reset blit command buffer");
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            Check(s.D(vkBeginCommandBuffer)(s.blitCommand,&begin),"begin blit command buffer");
            const bool timeBlit=s.timestamps && portable::profile::active;
            if(timeBlit){s.cmdResetQuery(s.blitCommand,s.timestamps,4,2);s.cmdTimestamp(s.blitCommand,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,s.timestamps,4);}
            VkImageMemoryBarrier barriers[2]{};
            for(auto& barrier:barriers){barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
                barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};}
            barriers[0].image=s.colorImage;
            barriers[0].oldLayout=barriers[0].newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barriers[0].srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barriers[0].dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            barriers[1].image=s.images.at(s.imageIndex);
            barriers[1].oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
            barriers[1].newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barriers[1].dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
            s.D(vkCmdPipelineBarrier)(s.blitCommand,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,2,barriers);
            VkImageBlit blit{};blit.srcSubresource=blit.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            blit.srcOffsets[1]=blit.dstOffsets[1]={static_cast<int32_t>(s.extent.width),static_cast<int32_t>(s.extent.height),1};
            s.D(vkCmdBlitImage)(s.blitCommand,s.colorImage,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,s.images[s.imageIndex],
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_NEAREST);
            barriers[0].srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            barriers[0].dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barriers[1].oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barriers[1].newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            barriers[1].srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barriers[1].dstAccessMask=0;
            s.D(vkCmdPipelineBarrier)(s.blitCommand,VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                0,0,nullptr,0,nullptr,2,barriers);
            if(timeBlit)s.cmdTimestamp(s.blitCommand,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,s.timestamps,5);
            Check(s.D(vkEndCommandBuffer)(s.blitCommand),"end blit command buffer");
            Check(s.D(vkResetFences)(s.device,1,&s.blitFence),"reset blit fence");
            const VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
            VkSubmitInfo copy{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            copy.waitSemaphoreCount=1;copy.pWaitSemaphores=&s.acquired;copy.pWaitDstStageMask=&stage;
            copy.commandBufferCount=1;copy.pCommandBuffers=&s.blitCommand;
            copy.signalSemaphoreCount=1;copy.pSignalSemaphores=&s.finished.at(s.imageIndex);
            {portable::profile::Scope timing("vulkan.queue.submit_blit");
             Check(s.D(vkQueueSubmit)(s.queue,1,&copy,s.blitFence),"submit blit frame");}
            s.blitTimestampPending=timeBlit;
            s.imageAcquired=false;s.QueuePresent(s.finished[s.imageIndex]);return;
        }
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.image=s.images.at(s.imageIndex);
        barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        s.D(vkCmdPipelineBarrier)(s.command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkImageBlit blit{};
        blit.srcSubresource=blit.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        blit.srcOffsets[1]=blit.dstOffsets[1]={static_cast<int32_t>(s.extent.width),static_cast<int32_t>(s.extent.height),1};
        s.D(vkCmdBlitImage)(s.command,s.colorImage,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,s.images[s.imageIndex],
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_NEAREST);
        barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=0;
        s.D(vkCmdPipelineBarrier)(s.command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        Check(s.D(vkEndCommandBuffer)(s.command),"end frame");
        Check(s.D(vkResetFences)(s.device,1,&s.fence),"reset frame fence");
        VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.waitSemaphoreCount=1;
        submit.pWaitSemaphores=&s.acquired;
        submit.pWaitDstStageMask=&stage;
        submit.commandBufferCount=1;
        submit.pCommandBuffers=&s.command;
        submit.signalSemaphoreCount=1;
        submit.pSignalSemaphores=&s.finished.at(s.imageIndex);
        {
            portable::profile::Scope timing("vulkan.queue.submit");
            Check(s.D(vkQueueSubmit)(s.queue,1,&submit,s.fence),"submit frame");
        }
        s.lastSubmittedSlot=s.sceneSlot;
        s.frame=false;s.imageAcquired=false;
        s.QueuePresent(s.finished[s.imageIndex]);
    } catch(...) {
        s.failed=true;
        throw;
    }
}
void VulkanHost::BeginOffscreen(){auto& s=*impl_;if(s.failed||s.frame)throw std::logic_error("invalid Switch offscreen frame state");try{s.WaitPresent();WaitFrameSubmission();s.BeginCommands(true);}catch(...){s.failed=true;throw;}}
void VulkanHost::SubmitOffscreen(){auto& s=*impl_;if(s.failed||!s.frame||!s.offscreen)throw std::logic_error("no Switch offscreen frame");try{Check(s.D(vkEndCommandBuffer)(s.command),"end offscreen");Check(s.D(vkResetFences)(s.device,1,&s.fence),"reset offscreen fence");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&s.command;Check(s.D(vkQueueSubmit)(s.queue,1,&submit,s.fence),"submit offscreen");s.lastSubmittedSlot=s.sceneSlot;s.frame=false;s.offscreen=false;}catch(...){s.failed=true;throw;}}
void VulkanHost::DiscardFrame(){auto& s=*impl_;if(s.failed||!s.frame)throw std::logic_error("no Switch frame to discard");try{Check(s.D(vkResetCommandBuffer)(s.command,0),"reset discarded commands");if(!s.offscreen && s.imageAcquired){s.WaitPresent();Check(s.D(vkResetFences)(s.device,1,&s.fence),"reset discard fence");VkPipelineStageFlags stage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.waitSemaphoreCount=1;submit.pWaitSemaphores=&s.acquired;submit.pWaitDstStageMask=&stage;Check(s.D(vkQueueSubmit)(s.queue,1,&submit,s.fence),"consume acquire");Check(s.D(vkWaitForFences)(s.device,1,&s.fence,VK_TRUE,UINT64_MAX),"wait discard");s.needsResize=true;}s.frame=false;s.offscreen=false;s.imageAcquired=false;}catch(...){s.failed=true;throw;}}
void VulkanHost::Resize(){impl_->WaitPresent();if(impl_->frame)throw std::logic_error("resize during frame");impl_->needsResize=true;}
void VulkanHost::WaitIdle(){impl_->WaitPresent();Check(impl_->D(vkDeviceWaitIdle)(impl_->device),"wait device");}
void VulkanHost::WaitFrameSubmission(){auto& s=*impl_;if(s.failed)throw std::logic_error("frame submission failed");Check(s.D(vkWaitForFences)(s.device,1,&s.sceneSlots[s.lastSubmittedSlot].fence,VK_TRUE,UINT64_MAX),"wait frame submission");}
void VulkanHost::SetUncappedPresentation(bool enabled){
    auto& s=*impl_;
    s.WaitPresent();
    if(s.frame)throw std::logic_error("change presentation mode during frame");
    if(s.uncapped==enabled)return;
    s.uncapped=enabled;
    s.needsResize=true;
}
VkPresentModeKHR VulkanHost::presentationMode()const noexcept{return impl_->presentMode;}
float VulkanHost::sceneAnisotropy()const noexcept{return impl_->sceneAnisotropy;}
std::uint32_t VulkanHost::frameSlot()const noexcept{return impl_->sceneSlot;}
VulkanHost::GpuTiming VulkanHost::LastGpuTiming()const noexcept{return impl_->gpuTiming;}
VulkanHost::ResourceLimitsWriter VulkanHost::CreateResourceLimitsWriter() const {
    return [report=ResourceLimitsReport(*this)](std::ostream& out) { report.Write(out); };
}
std::filesystem::path VulkanHost::ResolveShaderPath(const std::filesystem::path&,
                                                  std::string_view filename) const {
    return VulkanShaderPath(filename);
}
void VulkanHost::BindSwapchainRetirement(std::function<void()> callback){if(!callback||impl_->retireSwapchainAttachments)throw std::logic_error("invalid swapchain retirement callback");impl_->retireSwapchainAttachments=std::move(callback);}
void VulkanHost::UnbindSwapchainRetirement()noexcept{impl_->retireSwapchainAttachments={};}
VkInstance VulkanHost::instance()const noexcept{return impl_->instance;}VkPhysicalDevice VulkanHost::physicalDevice()const noexcept{return impl_->physical;}VkDevice VulkanHost::device()const noexcept{return impl_->device;}VkQueue VulkanHost::queue()const{impl_->WaitPresent();return impl_->queue;}std::uint32_t VulkanHost::queueFamily()const noexcept{return impl_->family;}VkCommandBuffer VulkanHost::commandBuffer()const noexcept{return impl_->frame?impl_->command:VK_NULL_HANDLE;}VkImage VulkanHost::currentImage()const noexcept{return impl_->frame&&!impl_->offscreen?impl_->colorImage:VK_NULL_HANDLE;}VkImageView VulkanHost::currentImageView()const noexcept{return impl_->frame&&!impl_->offscreen?impl_->colorView:VK_NULL_HANDLE;}VkFormat VulkanHost::format()const noexcept{return impl_->format;}VkExtent2D VulkanHost::extent()const noexcept{return impl_->extent;}PFN_vkGetDeviceProcAddr VulkanHost::deviceProcAddr()const noexcept{return impl_->getDevice;}
#undef I
#undef D
}
