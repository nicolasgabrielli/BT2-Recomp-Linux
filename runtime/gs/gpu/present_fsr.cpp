#include "gs/gpu/present_fsr.h"
#include "gs/gpu/present_scale.h"
#include "gs/gpu/native/shaders/present_easu_spv.h"
#include "gs/gpu/native/shaders/present_rcas_spv.h"
#include "device.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace {
VkOffset3D corner(int x,int y) {return {x,y,0};}
VkOffset3D extent(int width,int height) {return {width,height,1};}
std::uint32_t bits(float v) {return std::bit_cast<std::uint32_t>(v);}

// An image of `usage` at width x height, made again when its size changes.
void sized(Vulkan::Device& device,Vulkan::ImageHandle& image,unsigned width,unsigned height,VkImageUsageFlags usage) {
    if(image && image->get_width()==width && image->get_height()==height)return;
    auto info=Vulkan::ImageCreateInfo::immutable_2d_image(width,height,VK_FORMAT_R8G8B8A8_UNORM);
    info.usage=usage;info.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;
    image=device.create_image(info);
}

Vulkan::Program* program(Vulkan::Device& device,const std::uint32_t* code,std::size_t size,std::uint32_t push_size) {
    Vulkan::ResourceLayout layout;
    layout.sets[0].sampled_image_mask=1u;layout.sets[0].storage_image_mask=2u;layout.sets[0].fp_mask=3u;
    layout.sets[0].meta[0].array_size=1;layout.sets[0].meta[1].array_size=1;
    layout.push_constant_size=push_size;
    return device.request_program(code,size,&layout);
}

// One compute pass from `from` (SHADER_READ_ONLY) into `to` (GENERAL, then `after`).
template<class Push>
void pass(Vulkan::CommandBuffer& cmd,Vulkan::Program* shader,const Vulkan::Image& from,Vulkan::Image& to,const Push& push,
          VkImageLayout after,VkPipelineStageFlags2 next_stage,VkAccessFlags2 next_access) {
    cmd.image_barrier(to,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT|VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,0,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    cmd.set_program(shader);
    cmd.set_texture(0,0,from.get_view(),Vulkan::StockSampler::LinearClamp);
    cmd.set_storage_texture(0,1,to.get_view());
    cmd.push_constants(&push,0,sizeof push);
    cmd.dispatch((to.get_width()+7)/8,(to.get_height()+7)/8,1);
    cmd.image_barrier(to,VK_IMAGE_LAYOUT_GENERAL,after,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,next_stage,next_access);
}
}

float fsrSharpness() {
    static const float stops=[] {
        const char* v=std::getenv("BT2_FSR_SHARPNESS");
        return v?std::clamp(std::stof(v),0.0f,4.0f):0.2f;
    }();
    return stops;
}

const Vulkan::Image& scaleFsr(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture,unsigned width,unsigned height,
                              float sharpness,FsrImages& images) {
    // EASU only enlarges: an axis the target is smaller along is made smaller first.
    const Vulkan::Image* input=&picture;
    if(picture.get_width()>width || picture.get_height()>height) {
        scaleSharp(device,cmd,picture,std::min(picture.get_width(),width),std::min(picture.get_height(),height),images.reduce_copy,images.reduced);
        input=images.reduced.get();
    }
    const unsigned w=input->get_width(),h=input->get_height();
    sized(device,images.copy,w,h,VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);
    sized(device,images.enlarged,width,height,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);
    sized(device,images.sharpened,width,height,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    // The input copied into an image to sample, so the picture keeps its layout.
    cmd.image_barrier(*images.copy,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    cmd.blit_image(*images.copy,*input,corner(0,0),extent(int(w),int(h)),corner(0,0),extent(int(w),int(h)),0,0,0,0,1,VK_FILTER_NEAREST);
    cmd.image_barrier(*images.copy,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    // EASU's constants as FsrEasuCon sets them (ffx_fsr1.h), the whole input its viewport.
    const float in_x=float(w),in_y=float(h),out_x=float(width),out_y=float(height);
    struct {std::uint32_t con[4][4];std::int32_t size[2];} easu{
        {{bits(in_x/out_x),bits(in_y/out_y),bits(0.5f*in_x/out_x-0.5f),bits(0.5f*in_y/out_y-0.5f)},
         {bits(1.0f/in_x),bits(1.0f/in_y),bits(1.0f/in_x),bits(-1.0f/in_y)},
         {bits(-1.0f/in_x),bits(2.0f/in_y),bits(1.0f/in_x),bits(2.0f/in_y)},
         {bits(0.0f),bits(4.0f/in_y),0u,0u}},
        {int(width),int(height)}};
    pass(cmd,program(device,present_easu_spv,sizeof present_easu_spv,sizeof easu),*images.copy,*images.enlarged,easu,
         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    // RCAS's constants as FsrRcasCon sets them (the 32-bit path reads only the first).
    struct {std::uint32_t con[4];std::int32_t size[2];} rcas{{bits(std::exp2(-sharpness)),0u,0u,0u},{int(width),int(height)}};
    pass(cmd,program(device,present_rcas_spv,sizeof present_rcas_spv,sizeof rcas),*images.enlarged,*images.sharpened,rcas,
         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
    return *images.sharpened;
}
