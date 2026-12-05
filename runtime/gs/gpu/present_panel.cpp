#include "gs/gpu/present_panel.h"
#include "gs/gpu/native/shaders/present_panel_spv.h"
#include "device.hpp"

void blendPanel(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& panel,const Vulkan::Image& picture) {
    Vulkan::ResourceLayout layout;
    layout.sets[0].sampled_image_mask=1u;layout.sets[0].storage_image_mask=2u;layout.sets[0].fp_mask=3u;
    layout.sets[0].meta[0].array_size=1;layout.sets[0].meta[1].array_size=1;
    struct {std::int32_t size[2];} push{{int(picture.get_width()),int(picture.get_height())}};
    layout.push_constant_size=sizeof push;
    cmd.set_program(device.request_program(present_panel_spv,sizeof present_panel_spv,&layout));
    cmd.set_specialization_constant_mask(0);
    cmd.set_texture(0,0,panel.get_view(),Vulkan::StockSampler::LinearClamp);
    cmd.set_storage_texture(0,1,picture.get_view());
    cmd.push_constants(&push,0,sizeof push);
    cmd.dispatch((picture.get_width()+7)/8,(picture.get_height()+7)/8,1);
}
