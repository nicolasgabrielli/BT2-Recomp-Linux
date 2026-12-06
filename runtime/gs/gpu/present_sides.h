// The bars beside a picture narrower than the window (a menu at 4:3 on a wide screen) filled with the picture itself,
// widened, blurred and darkened, as many remasters do (the setting "Menus: 4:3, blurred sides"; the user's choice of
// 2026-12-05 to have every option). `source` (in TRANSFER_SRC) is made tiny in two steps into `small` and `tiny` (made or
// remade here at their sizes), and `picture` (in GENERAL, the window's size) gets it stretched outside `columns`
// (shaders/present_sides.comp).
#pragma once
#include "image.hpp"

namespace Vulkan {class Device;class CommandBuffer;}

void fillSides(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& source,Vulkan::ImageHandle& small,
               Vulkan::ImageHandle& tiny,const Vulkan::Image& picture,int first_column,int end_column);
