// The game's 2D art upscaled on the GPU as paraLLEl-GS caches its textures (docs/plans/graphics/QUALITY_BEYOND_4X_PLAN.md,
// item 4; tools/graphics/gpu/parallel_gs_texture_upscale.patch): the text, the HUD, menus and portraits are drawn from
// textures made four times as large by an edge-directed scale (shaders/texture_upscale.comp), so their diagonal
// strokes have no steps at 4x and 8x. Which textures: palette textures (PSMT8, PSMT4: the game's uploaded art; never
// the fighters' T8H outline ids or a rendered buffer read as texels) drawn by sprites or by UV triangles without a
// depth test, not drawn to by the GS since their upload. Up to 256 x 256 four times, up to 512 x 512 twice. With
// super-sampling only (paraLLEl-GS asks only then). BT2_UPSCALE_2D=0 (the setting "2D art: Original") turns it off.
#pragma once
#include "gs_interface.hpp"

namespace Vulkan {class Device;class CommandBuffer;class Image;}

// Whether the 2D art is upscaled (BT2_UPSCALE_2D, on by default).
bool textureUpscalingEnabled();
// log2 of the scale a texture is upscaled by for the draw that caches it (GSInterface::texture_upscale), 0 for none.
std::uint32_t textureUpscale(const ParallelGS::TextureDescriptor& texture,const ParallelGS::GSInterface::TextureUpscaleDraw& draw);
// The source (the decoded texture, read-only) made larger into the target (in GENERAL, 2 or 4 times as large), in two
// steps of twice for four times (GSInterface::set_texture_upscale_record).
void recordTextureUpscale(Vulkan::Device& device,Vulkan::CommandBuffer& cmd,const Vulkan::Image& source,const Vulkan::Image& target);
