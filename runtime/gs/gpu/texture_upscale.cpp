#include "gs/gpu/texture_upscale.h"
#include "gs/gpu/native/shaders/texture_upscale_spv.h"
#include "device.hpp"
#include <cstdlib>
#include <string_view>

namespace {
constexpr std::uint32_t psm_t8=0x13,psm_t4=0x14;

// One step of twice the size: `from` (read-only) into `to` (GENERAL).
void twice(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& from,const Vulkan::Image& to) {
    Vulkan::ResourceLayout layout;
    layout.sets[0].sampled_image_mask=1u;layout.sets[0].storage_image_mask=2u;layout.sets[0].fp_mask=3u;
    layout.sets[0].meta[0].array_size=1;layout.sets[0].meta[1].array_size=1;
    struct {std::int32_t size[2];} push{{int(from.get_width()),int(from.get_height())}};
    layout.push_constant_size=sizeof push;
    cmd.set_program(device.request_program(texture_upscale_spv,sizeof texture_upscale_spv,&layout));
    cmd.set_specialization_constant_mask(0);
    cmd.set_texture(0,0,from.get_view(),Vulkan::StockSampler::NearestClamp);
    cmd.set_storage_texture(0,1,to.get_view());
    cmd.push_constants(&push,0,sizeof push);
    cmd.dispatch((to.get_width()+7)/8,(to.get_height()+7)/8,1);
}
}

bool textureUpscalingEnabled() {
    static const bool on=!(std::getenv("BT2_UPSCALE_2D") && std::string_view(std::getenv("BT2_UPSCALE_2D"))=="0");
    return on;
}

std::uint32_t textureUpscale(const ParallelGS::TextureDescriptor& texture,const ParallelGS::GSInterface::TextureUpscaleDraw& draw) {
    const std::uint32_t psm=std::uint32_t(texture.tex0.desc.PSM);
    if(psm!=psm_t8 && psm!=psm_t4)return 0;
    if(draw.rendered || draw.depth_tested || !(draw.sprite || draw.fst))return 0;
    const std::uint32_t texels=1u<<(std::uint32_t(texture.tex0.desc.TW)+std::uint32_t(texture.tex0.desc.TH));
    return texels<=256u*256u?2u:texels<=512u*512u?1u:0u;
}

void recordTextureUpscale(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& source,const Vulkan::Image& target) {
    if(target.get_width()==source.get_width()*2) {twice(device,cmd,source,target);return;}
    // Four times: twice into an image of its own, then twice again.
    auto info=Vulkan::ImageCreateInfo::immutable_2d_image(source.get_width()*2,source.get_height()*2,VK_FORMAT_R8G8B8A8_UNORM);
    info.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;info.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_STORAGE_BIT;
    const auto middle=device.create_image(info);
    cmd.image_barrier(*middle,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,
        VK_PIPELINE_STAGE_2_NONE,0,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    twice(device,cmd,source,*middle);
    cmd.image_barrier(*middle,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    twice(device,cmd,*middle,target);
}
