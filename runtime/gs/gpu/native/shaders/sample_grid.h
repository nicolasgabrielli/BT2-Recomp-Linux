// The samples of a pixel as paraLLEl-GS lays them out (with the project's patches), for the native passes that place
// samples (native_pass.h, gridSamples): an ordered grid of side x side (4, 16 or 64 samples: y is bits 0, 2 and 4 of
// the index, x bits 1, 3 and 5), or 32 as a checkerboard on the 8 x 8 grid (tools/graphics/gpu/parallel_gs_32_samples.patch:
// y bits 0, 2 and 4, x = 2 x (bits 1 and 3) + bit 0, so x and y have the same parity).

// Places along each side of the pixel's grid.
uint grid_side(uint samples)
{
	return samples >= 32u ? 8u : (samples == 16u ? 4u : (samples == 4u ? 2u : 1u));
}

// Sample s's place in the grid.
uvec2 grid_position(uint s, uint samples)
{
	uvec2 at = uvec2(((s >> 1u) & 1u) | ((s >> 2u) & 2u) | ((s >> 3u) & 4u), (s & 1u) | ((s >> 1u) & 2u) | ((s >> 2u) & 4u));
	if (samples == 32u)
		at.x = at.x * 2u + (s & 1u);
	return at;
}

// The sample at a place of the grid. In the checkerboard a place without one takes the sample above or below it (the
// one of the same column and the other parity of y).
uint grid_sample(uvec2 q, uint samples)
{
	if (samples == 32u)
	{
		q.y ^= (q.x ^ q.y) & 1u;
		q.x >>= 1u;
	}
	return (q.y & 1u) | ((q.x & 1u) << 1u) | ((q.y & 2u) << 1u) | ((q.x & 2u) << 2u) | ((q.y & 4u) << 2u) | ((q.x & 4u) << 3u);
}
