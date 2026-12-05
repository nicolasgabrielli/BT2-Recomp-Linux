// The in-game menu laid over the running game's picture in the window (host/live_overlay.h): the menu's picture, with
// alpha and its colour premultiplied, over `picture` (in GENERAL), stretched to it (shaders/present_panel.comp).
#pragma once

namespace Vulkan {class Device;class CommandBuffer;class Image;}

void blendPanel(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& panel,const Vulkan::Image& picture);
