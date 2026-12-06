#include "gs/gpu/present_sides.h"
#include "gs/gpu/native/shaders/present_sides_spv.h"
#include "device.hpp"

namespace {
// An image the blits write and the shader samples, (re)made at its size.
void ensure(Vulkan::Device& device,Vulkan::ImageHandle& image,unsigned width,unsigned height) {
    if(image && image->get_width()==width && image->get_height()==height)return;
    auto info=Vulkan::ImageCreateInfo::immutable_2d_image(width,height,VK_FORMAT_R8G8B8A8_UNORM);
    info.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    info.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;
    image=device.create_image(info);
}
void shrink(Vulkan::CommandBuffer& cmd,const Vulkan::Image& from,const Vulkan::Image& to) {
    cmd.image_barrier(to,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    cmd.blit_image(to,from,{0,0,0},{int(to.get_width()),int(to.get_height()),1},{0,0,0},
        {int(from.get_width()),int(from.get_height()),1},0,0,0,0,1,VK_FILTER_LINEAR);
}
}

void fillSides(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& source,Vulkan::ImageHandle& small,
               Vulkan::ImageHandle& tiny,const Vulkan::Image& picture,int first_column,int end_column) {
    // Two steps (a 128-wide copy, then 24 wide) average more of the picture than one, so the blur does not flicker.
    ensure(device,small,128,96);ensure(device,tiny,24,18);
    shrink(cmd,source,*small);
    cmd.image_barrier(*small,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
    shrink(cmd,*small,*tiny);
    cmd.image_barrier(*tiny,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    Vulkan::ResourceLayout layout;
    layout.sets[0].sampled_image_mask=1u;layout.sets[0].storage_image_mask=2u;layout.sets[0].fp_mask=3u;
    layout.sets[0].meta[0].array_size=1;layout.sets[0].meta[1].array_size=1;
    struct {std::int32_t size[2],columns[2];float dim;} push{{int(picture.get_width()),int(picture.get_height())},{first_column,end_column},0.55f};
    layout.push_constant_size=sizeof push;
    cmd.set_program(device.request_program(present_sides_spv,sizeof present_sides_spv,&layout));
    cmd.set_specialization_constant_mask(0);
    cmd.set_texture(0,0,tiny->get_view(),Vulkan::StockSampler::LinearClamp);
    cmd.set_storage_texture(0,1,picture.get_view());
    cmd.push_constants(&push,0,sizeof push);
    cmd.dispatch((picture.get_width()+7)/8,(picture.get_height()+7)/8,1);
}
