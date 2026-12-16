#include "gs/gpu/present_scale.h"
#include "gs/gpu/native/shaders/present_scale_spv.h"
#include "device.hpp"
#include <cstdint>

void toSampled(Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture) {
    // After the copies and blits that read it, and the passes of an earlier picture that sampled it.
    cmd.image_barrier(picture,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,picture.get_layout(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT|VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,0,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void fromSampled(Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture) {
    cmd.image_barrier(picture,picture.get_layout(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
}

void scaleSharp(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture,unsigned width,unsigned height,
                Vulkan::ImageHandle& scaled) {
    const unsigned w=picture.get_width(),h=picture.get_height();
    if(!scaled || scaled->get_width()!=width || scaled->get_height()!=height) {
        auto info=Vulkan::ImageCreateInfo::immutable_2d_image(width,height,VK_FORMAT_R8G8B8A8_UNORM);
        // Sampled too: FSR samples it when it made an axis smaller first (present_fsr.cpp).
        info.usage=VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        info.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;
        scaled=device.create_image(info);
    }
    toSampled(cmd,picture);
    cmd.image_barrier(*scaled,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT|VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,0,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    Vulkan::ResourceLayout layout;
    layout.sets[0].sampled_image_mask=1u;layout.sets[0].storage_image_mask=2u;layout.sets[0].fp_mask=3u;
    layout.sets[0].meta[0].array_size=1;layout.sets[0].meta[1].array_size=1;
    struct {std::int32_t size[2],source_size[2];float step[2];} push{{int(width),int(height)},{int(w),int(h)},{float(w)/float(width),float(h)/float(height)}};
    layout.push_constant_size=sizeof push;
    cmd.set_program(device.request_program(present_scale_spv,sizeof present_scale_spv,&layout));
    cmd.set_texture(0,0,picture.get_view(),Vulkan::StockSampler::NearestClamp);
    cmd.set_storage_texture(0,1,scaled->get_view());
    cmd.push_constants(&push,0,sizeof push);
    cmd.dispatch((width+7)/8,(height+7)/8,1);
    fromSampled(cmd,picture);
    cmd.image_barrier(*scaled,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
}
