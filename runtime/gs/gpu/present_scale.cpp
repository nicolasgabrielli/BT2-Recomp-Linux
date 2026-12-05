#include "gs/gpu/present_scale.h"
#include "gs/gpu/native/shaders/present_scale_spv.h"
#include "device.hpp"
#include <cstdint>

namespace {
VkOffset3D corner(int x,int y) {return {x,y,0};}
VkOffset3D extent(int width,int height) {return {width,height,1};}
}

void scaleSharp(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture,unsigned width,unsigned height,
                Vulkan::ImageHandle& copy,Vulkan::ImageHandle& scaled) {
    const unsigned w=picture.get_width(),h=picture.get_height();
    if(!copy || copy->get_width()!=w || copy->get_height()!=h) {
        auto info=Vulkan::ImageCreateInfo::immutable_2d_image(w,h,VK_FORMAT_R8G8B8A8_UNORM);
        info.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;info.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;
        copy=device.create_image(info);
    }
    if(!scaled || scaled->get_width()!=width || scaled->get_height()!=height) {
        auto info=Vulkan::ImageCreateInfo::immutable_2d_image(width,height,VK_FORMAT_R8G8B8A8_UNORM);
        info.usage=VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;info.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;
        scaled=device.create_image(info);
    }
    cmd.image_barrier(*copy,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    cmd.blit_image(*copy,picture,corner(0,0),extent(int(w),int(h)),corner(0,0),extent(int(w),int(h)),0,0,0,0,1,VK_FILTER_NEAREST);
    cmd.image_barrier(*copy,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    cmd.image_barrier(*scaled,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,0,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    Vulkan::ResourceLayout layout;
    layout.sets[0].sampled_image_mask=1u;layout.sets[0].storage_image_mask=2u;layout.sets[0].fp_mask=3u;
    layout.sets[0].meta[0].array_size=1;layout.sets[0].meta[1].array_size=1;
    struct {std::int32_t size[2],source_size[2];float step[2];} push{{int(width),int(height)},{int(w),int(h)},{float(w)/float(width),float(h)/float(height)}};
    layout.push_constant_size=sizeof push;
    cmd.set_program(device.request_program(present_scale_spv,sizeof present_scale_spv,&layout));
    cmd.set_texture(0,0,copy->get_view(),Vulkan::StockSampler::NearestClamp);
    cmd.set_storage_texture(0,1,scaled->get_view());
    cmd.push_constants(&push,0,sizeof push);
    cmd.dispatch((width+7)/8,(height+7)/8,1);
    cmd.image_barrier(*scaled,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
}

