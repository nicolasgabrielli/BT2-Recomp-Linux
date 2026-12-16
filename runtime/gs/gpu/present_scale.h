// The window's picture resampled to another size by Lanczos-2 (shaders/present_scale.comp): used by the window presenter
// (gpu_window_presenter.cpp) for a change of size by less than twice, and by GpuGsBackend::scaledPicture for its test.
#pragma once
#include "image.hpp"

namespace Vulkan {class Device;class CommandBuffer;}

// A picture in TRANSFER_SRC_OPTIMAL made readable by shaders, and given back to TRANSFER_SRC_OPTIMAL after: the scalers
// sample the picture where it is instead of a copy of it (a copy of the 8x picture took 35 MB and a pass of its own).
// The picture needs VK_IMAGE_USAGE_SAMPLED_BIT.
void toSampled(Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture);
void fromSampled(Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture);

// The picture (in TRANSFER_SRC_OPTIMAL, sampled where it is and left so) scaled to `width` x `height` into `scaled`, an image
// of the caller's own made again when its size changes, left in TRANSFER_SRC_OPTIMAL.
void scaleSharp(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture,unsigned width,unsigned height,
                Vulkan::ImageHandle& scaled);
