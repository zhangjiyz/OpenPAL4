#pragma once
#include "core/base/frame_worker.h"
#include <vulkan/vulkan.h>
#include <array>
#include <cstddef>
#include <cstdint>

namespace pal4::vulkan {
// Prepared state changes, never pointers into mutable RenderWare or upload
// scratch. Each packet ends at one draw (or at a bind-only mesh).
struct SceneCommand {
    enum Bits : unsigned { buffers=1, skin=2, view=4, clip=8, images=16,
                           shader=32, constants=64 };
    unsigned changes;
    VkPipelineLayout layout;
    VkBuffer vertex,index;
    VkDeviceSize vertexOffset,indexOffset;
    VkViewport viewport;
    VkRect2D scissor;
    VkDescriptorSet textures[2],palette;
    VkPipeline pipeline;
    std::array<std::byte,128> push;
    std::uint32_t count,first;

    void Record(VkCommandBuffer command) const noexcept {
        if(changes&buffers){
            vkCmdBindVertexBuffers(command,0,1,&vertex,&vertexOffset);
            vkCmdBindIndexBuffer(command,index,indexOffset,VK_INDEX_TYPE_UINT32);
        }
        if(changes&skin)vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,3,1,&palette,0,nullptr);
        if(changes&view)vkCmdSetViewport(command,0,1,&viewport);
        if(changes&clip)vkCmdSetScissor(command,0,1,&scissor);
        if(changes&images)vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,2,textures,0,nullptr);
        if(changes&shader)vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        if(changes&constants)vkCmdPushConstants(command,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,
                                                0,128,push.data());
        if(count)vkCmdDrawIndexed(command,count,1,first,0,0);
    }
};

// The producer fills the next page while the consumer records the previous
// one. No other user of this command buffer/pool may run until Drain returns.
// Short runs never wake a worker. A partial tail runs locally after the join.
class SceneCommandStream final {
    static constexpr std::size_t capacity=96;
    struct Page {
        SceneCommand draws[capacity];
        void Record(VkCommandBuffer command,std::size_t n) const noexcept {
            for(std::size_t i=0;i<n;++i)draws[i].Record(command);
        }
    };
    Page pages_[2];
    unsigned page_{};
    std::size_t used_{};
    VkCommandBuffer command_{};
    bool pending_{};
    portable::FrameWorker worker_{"PAL4-VkRecord"};

    void Join() noexcept {
        if(pending_){worker_.Wait();pending_=false;}
    }
public:
    SceneCommandStream() noexcept {Current().changes=0;}
    SceneCommand& Current() noexcept {return pages_[page_].draws[used_];}
    void Begin(VkCommandBuffer command) noexcept {
        if(command!=command_){Drain();command_=command;}
    }
    void Commit(VkPipelineLayout layout,std::uint32_t count=0,std::uint32_t first=0){
        auto& packet=Current();
        packet.layout=layout;packet.count=count;packet.first=first;
        if(++used_==capacity){
            Join();
            auto* page=&pages_[page_];
            used_=0;
            page_^=1;
            Current().changes=0;
            pending_=worker_.Submit([page,cmd=command_]() noexcept {page->Record(cmd,capacity);});
            if(!pending_)page->Record(command_,capacity);
        }else Current().changes=0;
    }
    void Drain() noexcept {
        Join();
        if(used_)pages_[page_].Record(command_,used_);
        used_=0;
        Current().changes=0;
        command_=VK_NULL_HANDLE;
    }
};
}
