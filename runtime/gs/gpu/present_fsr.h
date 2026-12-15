// The window's picture enlarged by AMD FidelityFX FSR 1 (shaders/present_easu.comp and present_rcas.comp): edge-adaptive
// upsampling (EASU), then contrast-adaptive sharpening (RCAS). Used by the window presenter (gpu_window_presenter.cpp)
// with the setting "Upscaling: FSR" when the picture is enlarged along an axis (the 4x picture on a 21:9 or 4K screen),
// and by GpuGsBackend::scaledPicture for its test.
#pragma once
#include "image.hpp"

namespace Vulkan {class Device;class CommandBuffer;}

// The images FSR works in, the caller's own, kept while the sizes stay.
struct FsrImages {
    Vulkan::ImageHandle reduce_copy,reduced; // An axis made smaller first (scaleSharp).
    Vulkan::ImageHandle copy;                // The input copied to be sampled.
    Vulkan::ImageHandle enlarged;            // EASU's result, sampled by RCAS.
    Vulkan::ImageHandle sharpened;           // RCAS's result: the picture at the target's size.
};

// RCAS's sharpness in stops: 0 the most, each stop half as much. AMD's samples use 0.2; BT2_FSR_SHARPNESS gives another.
float fsrSharpness();

// The picture (in TRANSFER_SRC_OPTIMAL) at `width` x `height` in images.sharpened, left in TRANSFER_SRC_OPTIMAL. An axis
// the target is smaller along is made smaller first (Lanczos-2, scaleSharp), as EASU only enlarges; then EASU to the
// target's size and RCAS over it.
const Vulkan::Image& scaleFsr(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& picture,unsigned width,unsigned height,
                              float sharpness,FsrImages& images);
