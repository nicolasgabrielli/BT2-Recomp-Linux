// The window's picture resampled to another size by Lanczos-2 (shaders/present_scale.comp): used by the window presenter
// (gpu_window_presenter.cpp) for a change of size by less than twice, and by GpuGsBackend::scaledPicture for its test.
#pragma once
#include "image.hpp"

namespace Vulkan {class Device;class CommandBuffer;}

// The picture (in TRANSFER_SRC_OPTIMAL) scaled to `width` x `height` into `scaled`, left in TRANSFER_SRC_OPTIMAL. The
// picture is first copied into `copy`, an image of the caller's own, so the picture keeps its layout; both are made
// again when their sizes change.
void scaleSharp(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture,unsigned width,unsigned height,
                Vulkan::ImageHandle& copy,Vulkan::ImageHandle& scaled);
