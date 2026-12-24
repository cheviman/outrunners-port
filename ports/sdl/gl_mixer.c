/**
 *    Name:        gl_mixer.c
 *    Description: a screen's frame mixed on the GPU (gl_mixer.h)
 *    Version:     0.2.0
 *    Created:     19-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    One fragment shader of GLSL ES 3.00 (OpenGL ES 3) and 1.30 (OpenGL 3), which read integer textures: what
 *    s32_video_mixing gives goes up to the GPU as it is (the layers' pixels and their empty rows, the sprite
 *    buffer and its marks, the palettes, each sprite group's list of layers), and each pixel of the frame is
 *    worked out as mix_rows works it out, in integers, into the window's texture through a framebuffer of the
 *    mixer's. The layers go up once a frame, whichever screens take them.
 *
 *    The layers s32_video_layers_elsewhere describes are drawn here as well, before the mixing, by a second shader
 *    of the same GLSL: each pixel of a layer as video.c's draw_row and its pixel sources work it out, from the
 *    row's record and runs, the video RAM's words and the tiles' pens, into the layer's slice through the same
 *    framebuffer. The tiles' pens go up once; the video RAM and the rows each frame (about 200 KB, where the
 *    layers' pixels are 1.2 MB).
 *
 *    The sprites s32_video_sprites_place sends here are drawn by a third shader: what the video wrote down
 *    (s32_video_sprite_ops: the buffers erased, the lists' sprites) is done here in the same order, into the
 *    GPU's own sprite buffers, each sprite a rectangle of two triangles whose pixels work out their pen as
 *    draw_sprite_row works it out (the zoom's steps, the words up to an end code, the clips), the sprites of a
 *    list in its order (a GPU writes a draw's triangles in order). A shadow sprite, which clears the top bit of
 *    what is under it, writes a third plane instead (the mixing clears the bit where it is set); the marks go
 *    with the pixels. The sprite ROM's words go up once; the sprites each frame (128 bytes each).
 *
 *    A picture over a frame (OPTIONS > CONTROLS's keys and buttons, which the CPU draws) goes over it here too,
 *    by a fourth shader, after the mixing: its pixels that are not transparent in the frame's, as the CPU puts
 *    them over the video's frame. Nothing is read back for it (issue 78: read back each frame, CONTROLS crawled
 *    on a Raspberry Pi 4), and the picture goes up only when it changes.
 *
 *    What a Raspberry Pi 4's GPU pays for, and is not asked for here (issue 86):
 *      - to wait: its driver has a texture's upload wait until the GPU is through with every draw that reads it, so what
 *        goes up each frame goes into the next of its texture's TURNS (next_texture), one no draw is reading, and all
 *        of a frame's rows go up before its layers are drawn
 *      - to draw nothing: a layer's rows with nothing in them (row_blank: the text's nearly always, a tilemap's under
 *        the horizon) are not drawn, and a layer with none is taken out of the lists the mixing goes down
 *      - to choose: a shader with a way for everything is long, and one too long runs half as many pixels at a time
 *        there; the mixing, the layers and the sprites have each programs for what nearly every pixel is, and one with
 *        everything, for the rest. Instructions a pixel there: the mixing 162 (with everything 1,095, of which a plain
 *        pixel runs some 450), a tilemap 62 (771, some 85), a sprite 163 to 196 (421, some 230)
 *
 *    Its textures, all arrays of 2D on units 1 to 14 (SDL's renderer draws with unit 0):
 *      layers     R16UI, a frame's size: 0-5 the text to the bitmap, 8 the faded tilemap's look
 *                 before, 9 to 12 the sprite buffers, two a screen (6, the sprites', unused: each screen has its
 *                 own; 7, the backdrop's, too: a colour a row, in 'empty'); the CPU's sprite buffer goes up into the screen's first
 *      marks      R8UI, a frame's size: the sprite buffers' marks (as the layers' 9 to 12)
 *      shadows    R8UI, a frame's size: the sprite buffers' pixels a shadow sprite was drawn over last
 *      empty      RG16UI, a frame's rows: the layers empty there, a bit each (8 the faded look's); the backdrop's
 *                 colour there
 *      palettes   R16UI, 128 x 128: 0 and 1 the screens', 2 the faded look's, 3 and 4 the screens' extra ones
 *      extra_set  R8UI, 128 x 128: the entries of the screens' extra palettes that are set
 *      orders     RGBA16UI, 9 x 16: each screen's sprite groups' lists of layers (the palette base; the sprite
 *                 groups it blends with; blend | offsets << 8 | shift << 10; the layer), and in the ninth the list's
 *                 layers alone, 3 bits each, four a word (PLAIN's in an order of their own: upload_orders)
 *      video_ram  R16UI, 256 x 256: the video RAM's words
 *      tiles      R8UI, 2048 x 2048: the tiles' pens, 128 x 128 tiles of 16 x 16 a slice
 *      records    RGBA32UI, a row of each described layer's records (the layers' slices)
 *      runs       R16UI, 16 x 224: each described layer's rows' runs
 *      sprite_rom R32UI, 2048 x 2048: the sprite ROM's words (four banks of 1M words a slice), then for each word how
 *                 many there are from it to the first that ends a row, itself 0 (a byte for 4 bits a pen, one for 8;
 *                 two words a texel): a sprite's pixel reads it once, not every word before its own in the row
 *      sprite_ram R32UI, 256 x 128: the copies of sprite RAM's words lists took their graphics from
 *      sprites    RGBA32UI, 256 x as many rows as needed: the sprites written down, 32 a row of 8 texels each
 *      overlay    R32UI, a frame's size: the picture over the frame, its pixels 0xAARRGGBB (alpha 0: transparent)
 */
#include "gl_mixer.h"
#include "gl_functions.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH  S32_VIDEO_MAX_WIDTH
#define HEIGHT S32_VIDEO_HEIGHT
#define SCREENS 2    /* (the board's: s32/machine.h's S32_SCREENS) */

#define ATTRIBUTE_CORNER 0    /* (the rectangle's corner, -1 to 1: its only vertex attribute) */

enum { SLICE_FADE = 8, SLICE_SPRITES = 9, SPRITE_BUFFERS = 2 * SCREENS, LAYER_SLICES = SLICE_SPRITES + SPRITE_BUFFERS,
	ROW_SLICES = SLICE_FADE + 1 };
enum { PALETTE_FADE = 2, PALETTE_EXTRA = 3, PALETTE_SLICES = 5 };
enum { UNIT_LAYERS = 1, UNIT_MARKS, UNIT_EMPTY, UNIT_PALETTES, UNIT_EXTRA_SET, UNIT_ORDERS, UNIT_VIDEO_RAM, UNIT_TILES,
	UNIT_RECORDS, UNIT_RUNS, UNIT_SHADOWS, UNIT_SPRITE_ROM, UNIT_SPRITE_RAM, UNIT_SPRITES, UNIT_OVERLAY };
enum { TEXTURE_LAYERS, TEXTURE_MARKS, TEXTURE_EMPTY, TEXTURE_PALETTES, TEXTURE_EXTRA_SET, TEXTURE_ORDERS,
	TEXTURE_VIDEO_RAM, TEXTURE_TILES, TEXTURE_RECORDS, TEXTURE_RUNS, TEXTURE_SHADOWS, TEXTURE_SPRITE_ROM,
	TEXTURE_SPRITE_RAM, TEXTURE_SPRITES, TEXTURE_OVERLAY, TEXTURES };    /* (units 1 to 15: OpenGL ES 3 has 16) */
enum { KIND_PIXELS, KIND_MARKS, KIND_SHADOW, SPRITE_KINDS };    /* (write_kind) */
enum { TURNS = 6 };    /* (a frame draws two screens, and the GPU is two frames behind at the most) */
enum { ORDER_WIDTH = S32_MIX_LAYERS + 1 };
enum { ROM_SIDE = 2048, ROM_SLICE = ROM_SIDE * ROM_SIDE, SPRITES_ACROSS = 32 };
enum { TILES_ACROSS = 128, TILES_SLICE = TILES_ACROSS * TILES_ACROSS, TILES_SIDE = TILES_ACROSS * 16,
	TILES_NAMED = 0x8000 };    /* (a cell's 13 bits of tile and its bank's 2) */

/* ---- the shader ---- */

/* What the shaders multiply that is no power of two. On the Switch (SLOW_PRODUCTS) with floating point: devkitPro's
   Mesa makes a product of whole numbers an instruction (IMUL) that Eden does not have, and that may be part of issue 81.
   Exact: 'a' has 13 bits at the most and goes with 11 of b's at a time, so that no part passes a float's 24, and the
   parts add up in 32 bits as the product does; a quotient's numerator, a half over a whole number, is never so near
   the next one that a division's last bit counts */
#define PRODUCTS \
	"#ifdef SLOW_PRODUCTS\n" \
	"uint times(uint a, uint b)\n" \
	"{\n" \
	"	float f = float(a);\n" \
	"	return uint(f * float(b & 2047u)) + (uint(f * float((b >> 11u) & 2047u)) << 11u)\n" \
	"		+ (uint(f * float(b >> 22u)) << 22u);\n" \
	"}\n" \
	"ivec3 scaled(ivec3 a, int b)\n" \
	"{\n" \
	"	return ivec3(vec3(a) * float(b));\n" \
	"}\n" \
	"ivec3 shared_out(ivec3 a, int parts)\n" \
	"{\n" \
	"	return ivec3(floor((vec3(a) + 0.5) / float(parts)));\n" \
	"}\n" \
	"#else\n" \
	"uint times(uint a, uint b)\n" \
	"{\n" \
	"	return a * b;\n" \
	"}\n" \
	"ivec3 scaled(ivec3 a, int b)\n" \
	"{\n" \
	"	return a * b;\n" \
	"}\n" \
	"ivec3 shared_out(ivec3 a, int parts)\n" \
	"{\n" \
	"	return a / parts;\n" \
	"}\n" \
	"#endif\n"

static const char vertex_source[] =
	"in vec2 corner;\n"
	"void main()\n"
	"{\n"
	"	gl_Position = vec4(corner, 0.0, 1.0);\n"
	"}\n";

/* runtime/src/video.c's top_layer, palette_color_in and mix_rows, a pixel at a time: 'place' is the frame's
   rectangle's corner in the texture (its first row at the texture's row 'place.y': a framebuffer's rows go
   up from its first), 'first' the frame's column at its left. FADE, EXTRA and BLEND are defined where a frame may need
   them, PLAIN where it needs none and its lists are short (build_mixer) */
static const char fragment_source[] =
	PRODUCTS
	"uniform usampler2DArray layers;\n"
	"uniform usampler2DArray marks;\n"
	"uniform usampler2DArray shadows;\n"
	"uniform int sprite_buffer;\n"    /* the sprite buffer's slice (of the marks and the shadows; of the layers +9) */
	"uniform int shadowed;\n"
	"uniform usampler2DArray empty;\n"
	"uniform usampler2DArray palettes;\n"
	"uniform usampler2DArray extra_set;\n"
	"uniform usampler2DArray orders;\n"
	"uniform ivec2 place;\n"
	"uniform int first;\n"
	"uniform int screen;\n"
	"uniform int last_column;\n"
	"uniform ivec2 flips;\n"
	"uniform int group_shift;\n"
	"uniform int group_mask;\n"
	"uniform int shadow_mask;\n"
	"uniform int sprite_bits;\n"
	"uniform int shadow_pen;\n"
	"uniform int blend_factor;\n"
	"uniform ivec3 offsets[3];\n"
	"uniform ivec3 fade;\n"    /* the faded tilemap's layer (-1: none), its look's weight, the parts */
	"uniform int extra_used;\n"
	"uniform int swap_red_blue;\n"
	"out vec4 colour;\n"
	"int x;\n"
	"int y;\n"
	"int sprite_pixel;\n"
	"int group;\n"
	"int empty_here;\n"    /* the layers empty in this row, a bit each, and the group's layers, 3 bits each: read once */
	"int order_here;\n"
	"int backdrop;\n"
	"uvec4 entry_at(int k)\n"
	"{\n"
	"	return texelFetch(orders, ivec3(k, group, screen), 0);\n"
	"}\n"
	"int layer_of(uvec4 entry)\n"
	"{\n"
	"	return int(entry.w & 7u);\n"
	"}\n"
	"int blend_of(uvec4 entry)\n"
	"{\n"
	"	return int(entry.z & 255u);\n"
	"}\n"
	/* a layer's pixel here, the faded tilemap's look before in its place for 'before' */
	"int layer_pixel(int index, bool before)\n"
	"{\n"
	"	int slice = index;\n"
	"#ifdef FADE\n"
	"	if (before && index == fade.x)\n"
	"		slice = 8;\n"
	"#endif\n"
	"	if (((empty_here >> slice) & 1) != 0)\n"
	"		return 0;\n"
	"	return int(texelFetch(layers, ivec3(x, y, slice), 0).r);\n"
	"}\n"
	/* the first layer down the group's list from 'start' that is not transparent here; the backdrop always is */
	"int top_layer(int start, bool before, out int pixel, inout int shadow)\n"
	"{\n"
	"	pixel = 0;\n"
	"	int order = order_here >> (start + start + start);\n"
	"	for (int k = start; k < 8; k++, order >>= 3)\n"
	"	{\n"
	"		int index = order & 7;\n"
	"		if (index == 7)\n"
	"		{\n"
	"			pixel = backdrop;\n"
	"			return k;\n"
	"		}\n"
	"		if (index != 6)\n"
	"		{\n"
	"			pixel = layer_pixel(index, before) & 0x1fff;\n"
	"			if (pixel != 0)\n"
	"				return k;\n"
	"			continue;\n"
	"		}\n"
	"		pixel = sprite_pixel;\n"
	"		shadow = ~sprite_pixel & shadow_mask;\n"
	"		if ((sprite_pixel & 0x7fff) != 0x7fff)\n"
	"		{\n"
	"			pixel = sprite_pixel & sprite_bits;\n"
	"			if ((pixel & 0x7ffe) != shadow_pen)\n"
	"				return k;\n"
	"			shadow = 1;\n"
	"		}\n"
	"	}\n"
	"	return 7;\n"
	"}\n"
	"int palette_index(uvec4 entry, int pixel)\n"
	"{\n"
	"	return (int(entry.x) + ((pixel >> int((entry.z >> 10u) & 3u)) & 0xfff0) + (pixel & 0x0f)) & 0x3fff;\n"
	"}\n"
	"int colour_at(int slice, int index)\n"
	"{\n"
	"	return int(texelFetch(palettes, ivec3(index & 127, index >> 7, slice), 0).r);\n"
	"}\n"
	"ivec3 channels(int value, uvec4 entry)\n"
	"{\n"
	"	return ivec3(value & 31, (value >> 5) & 31, (value >> 10) & 31) + offsets[int((entry.z >> 8u) & 3u)];\n"
	"}\n"
	"#ifdef PLAIN\n"
	/* the group's layers without the sprites, down to the LAYERS_READ-th: read all at once, and the first with something
	   here taken; then the sprites, over it when no more layers than 'above' are over them (upload_orders: the layers'
	   entries, the backdrop's, the sprites') */
	"void main()\n"
	"{\n"
	"	ivec2 at = ivec2(gl_FragCoord.xy) - place;\n"
	"	x = first + at.x;\n"
	"	y = at.y;\n"
	"	ivec3 sprite_at = ivec3(flips.x != 0 ? last_column - x : x, flips.y != 0 ? 223 - y : y, 9 + sprite_buffer);\n"
	"	sprite_pixel = int(texelFetch(layers, sprite_at, 0).r);\n"
	"	if (texelFetch(shadows, ivec3(sprite_at.xy, sprite_buffer), 0).r != 0u)\n"
	"		sprite_pixel &= 0x7fff;\n"
	"	group = (sprite_pixel >> group_shift) & group_mask;\n"
	"	uvec4 row = texelFetch(empty, ivec3(y, 0, 0), 0);\n"
	"	uvec4 list = entry_at(8);\n"
	"	int order = int(list.x);\n"
	"	int above = int(list.z);\n"
	"	int pixel = int(row.g & 0x1fffu);\n"
	"	int number = LAYERS_READ;\n"
	"	int shadow = 0;\n"
	"	for (int k = LAYERS_READ - 1; k >= 0; k--)\n"
	"	{\n"
	/* (three times k as a sum: a product of whole numbers is what the Switch's shaders go without, SLOW_PRODUCTS) */
	"		int index = (order >> (k + k + k)) & 7;\n"
	"		int here = int(texelFetch(layers, ivec3(x, y, index), 0).r) & 0x1fff;\n"
	"		if (((int(row.r) >> index) & 1) != 0)\n"
	"			here = 0;\n"
	"		number = here != 0 ? k : number;\n"
	"		pixel = here != 0 ? here : pixel;\n"
	"	}\n"
	"	int sprite = sprite_pixel & sprite_bits;\n"
	"	bool seen = (sprite_pixel & 0x7fff) != 0x7fff;\n"
	"	bool shades = seen && (sprite & 0x7ffe) == shadow_pen;\n"
	"	if (number >= above)\n"
	"	{\n"
	"		shadow = shades ? 1 : ~sprite_pixel & shadow_mask;\n"
	"		number = seen && !shades ? LAYERS_READ + 1 : number;\n"
	"		pixel = seen && !shades ? sprite : pixel;\n"
	"	}\n"
	"	uvec4 top = entry_at(number);\n"
	"	ivec3 rgb = channels(colour_at(screen, palette_index(top, pixel)), top);\n"
	"	if (shadow != 0)\n"
	"		rgb = rgb >> 1;\n"
	"	rgb = clamp(rgb, 0, 31);\n"
	"	vec3 shown = vec3(rgb * 8) / 255.0;\n"
	"	colour = vec4(swap_red_blue != 0 ? shown.bgr : shown, 1.0);\n"
	"}\n"
	"#else\n"
	/* a / parts as C has it: towards 0 */
	"ivec3 divided(ivec3 a, int parts)\n"
	"{\n"
	"	ivec3 size = shared_out(abs(a), parts);\n"
	"	return ivec3(a.x < 0 ? -size.x : size.x, a.y < 0 ? -size.y : size.y, a.z < 0 ? -size.z : size.z);\n"
	"}\n"
	"void main()\n"
	"{\n"
	"	ivec2 at = ivec2(gl_FragCoord.xy) - place;\n"
	"	x = first + at.x;\n"
	"	y = at.y;\n"
	"	int sprite_x = flips.x != 0 ? last_column - x : x;\n"
	"	int sprite_y = flips.y != 0 ? 223 - y : y;\n"
	"	sprite_pixel = int(texelFetch(layers, ivec3(sprite_x, sprite_y, 9 + sprite_buffer), 0).r);\n"
	"	if (shadowed != 0 && texelFetch(shadows, ivec3(sprite_x, sprite_y, sprite_buffer), 0).r != 0u)\n"
	"		sprite_pixel &= 0x7fff;\n"
	"	group = (sprite_pixel >> group_shift) & group_mask;\n"
	"	uvec4 row = texelFetch(empty, ivec3(y, 0, 0), 0);\n"
	"	empty_here = int(row.r);\n"
	"	backdrop = int(row.g & 0x1fffu);\n"
	"	uvec4 list = entry_at(8);\n"
	"	order_here = int(list.x) | int(list.y) << 12;\n"
	"	int shadow = 0;\n"
	"	int pixel;\n"
	"	int k = top_layer(0, false, pixel, shadow);\n"
	"	uvec4 top = entry_at(k);\n"
	"	int index = palette_index(top, pixel);\n"
	"	int value = colour_at(screen, index);\n"
	"#ifdef EXTRA\n"
	"	int marked = 0;\n"
	"	if (extra_used != 0 && layer_of(top) == 6)\n"
	"		marked = int(texelFetch(marks, ivec3(sprite_x, sprite_y, sprite_buffer), 0).r);\n"
	"	if ((marked & 1) != 0 && texelFetch(extra_set, ivec3(index & 127, index >> 7, screen), 0).r != 0u)\n"
	"		value = colour_at(3 + screen, index);\n"
	"#endif\n"
	"	ivec3 rgb = channels(value, top);\n"
	"#ifdef FADE\n"
	"	if (fade.x >= 0)\n"
	"	{\n"
	"		int old_pixel;\n"
	"		int old_shadow = 0;\n"
	"		uvec4 old = entry_at(top_layer(0, true, old_pixel, old_shadow));\n"
	"		if (layer_of(old) == fade.x || layer_of(top) == fade.x)\n"
	"		{\n"
	"			int old_value = colour_at(layer_of(old) == fade.x ? 2 : screen, palette_index(old, old_pixel));\n"
	"			rgb = divided(scaled(rgb, fade.z - fade.y) + scaled(channels(old_value, old), fade.y), fade.z);\n"
	"		}\n"
	"	}\n"
	"#endif\n"
	"#ifdef BLEND\n"
	"	if (blend_of(top) != 0)\n"
	"	{\n"
	"		int below;\n"
	"		uvec4 second = entry_at(top_layer(k + 1, false, below, shadow));\n"
	"		if (((blend_of(top) >> layer_of(second)) & 1) != 0\n"
	"			&& (layer_of(second) != 6 || ((int(top.y) >> group) & 1) != 0))\n"
	"			rgb = (scaled(rgb, 7 - blend_factor)\n"
	"				+ scaled(channels(colour_at(screen, palette_index(second, below)), second), blend_factor + 1)) >> 3;\n"
	"	}\n"
	"#endif\n"
	"#ifdef EXTRA\n"
	"	if ((marked & 2) != 0)\n"
	"	{\n"
	"		int below;\n"
	"		int ignored = 0;\n"
	"		uvec4 second = entry_at(top_layer(k + 1, false, below, ignored));\n"
	"		rgb = divided(rgb + channels(colour_at(screen, palette_index(second, below)), second), 2);\n"
	"	}\n"
	"#endif\n"
	"	if (shadow != 0)\n"
	"		rgb = rgb >> 1;\n"
	"	rgb = clamp(rgb, 0, 31);\n"
	"	vec3 shown = vec3(rgb * 8) / 255.0;\n"
	"	colour = vec4(swap_red_blue != 0 ? shown.bgr : shown, 1.0);\n"
	"}\n"
	"#endif\n";

/* runtime/src/video.c's draw_row and its pixel sources (zoomed_pixel, scrolled_pixel, text_pixel, bitmap_pixel,
   page_pixel, tile_pen) and draw_backdrop's rows, a pixel at a time, from the row's record and runs in the
   layer's slice (runtime/include/s32/video.h's s32_layer_rows); the frame's first column is its left edge, and
   'right' its last. PLAIN: a tilemap's rows of one run, drawn all along */
static const char layer_source[] =
	PRODUCTS
	"uniform usampler2DArray video_ram;\n"
	"uniform usampler2DArray tiles;\n"
	"uniform usampler2DArray records;\n"
	"uniform usampler2DArray runs;\n"
	"uniform int slice;\n"
	"uniform int right;\n"
	"uniform int side;\n"
	"out uvec4 result;\n"
	"uint word_at(uint index)\n"
	"{\n"
	"	index &= 0xffffu;\n"
	"	return texelFetch(video_ram, ivec3(int(index & 255u), int(index >> 8u), 0), 0).r;\n"
	"}\n"
	/* (the byte at an even address a word's low one) */
	"uint byte_at(uint address)\n"
	"{\n"
	"	uint word = word_at(address >> 1u);\n"
	"	return (address & 1u) != 0u ? word >> 8u : word & 255u;\n"
	"}\n"
	"uint tile_pen(uint tile, uint x, uint y)\n"
	"{\n"
	"	return texelFetch(tiles, ivec3(int((tile & 127u) * 16u + x), int(((tile >> 7u) & 127u) * 16u + y),\n"
	"		int(tile >> 14u)), 0).r;\n"
	"}\n"
	"uint page_pixel(uint page, uint bank, uint y, uint x)\n"
	"{\n"
	"	uint cell = word_at(page << 9u | (y >> 4u) << 5u | (x >> 4u));\n"
	"	uint tile = bank << 13u | (cell & 0x1fffu);\n"
	"	uint column = (cell & 0x4000u) != 0u ? 15u - (x & 15u) : x & 15u;\n"
	"	uint line = (cell & 0x8000u) != 0u ? 15u - (y & 15u) : y & 15u;\n"
	"	uint pen = tile_pen(tile, column, line);\n"
	"	return pen != 0u ? ((cell >> 4u) & 0x1ffu) << 4u | pen : 0u;\n"
	"}\n"
	"uint text_pixel(uint control, uint y, uint x)\n"
	"{\n"
	"	uint cell = word_at(((control >> 4u) & 0x1fu) << 11u | (y >> 3u) << 6u | (x >> 3u));\n"
	"	uint character = (control & 7u) << 9u | (cell & 0x1ffu);\n"
	"	uint value = byte_at(character * 32u + (y & 7u) * 4u + (x & 7u) / 2u);\n"
	"	uint pen = (x & 1u) != 0u ? value & 15u : value >> 4u;\n"
	"	return pen != 0u ? ((cell >> 9u) & 0x7fu) << 4u | pen : 0u;\n"
	"}\n"
	"void main()\n"
	"{\n"
	"	int x = int(gl_FragCoord.x);\n"
	"	int y = int(gl_FragCoord.y);\n"
	"	uvec4 record = texelFetch(records, ivec3(y, 0, slice), 0);\n"
	"	uint kind = record.w & 15u;\n"
	"	uint pixel = 0u;\n"
	"#ifdef PLAIN\n"
	"	uint steps = x >= side ? times(uint(x - side), record.y) : 0u - times(uint(side - x), record.y);\n"
	"	uint source = (record.x + steps) >> (record.z >> 24u);\n"
	"	uint page = (record.z >> ((source & 512u) != 0u ? 7u : 0u)) & 127u;\n"
	"	pixel = page_pixel(page, (record.z >> 14u) & 3u, (record.z >> 16u) & 255u, source & 511u);\n"
	"#else\n"
	"	if (kind == 4u)\n"
	"		pixel = record.x;\n"
	"	else if (kind == 1u)\n"
	"	{\n"
	"		int column = x - side;\n"
	"		if (side == 0 || (column >= 0 && column < 320))\n"
	"			pixel = record.y != 0u ? text_pixel(record.x, uint(255 - y), uint(511 - column))\n"
	"				: text_pixel(record.x, uint(y), uint(column));\n"
	"	}\n"
	"	else\n"
	"	{\n"
	/* the last run over the column says whether it is drawn: the runs alternate from the record's first; a row of
	   one run (draw_layer marks it) is all as its first */
	"		bool drawn = (record.w & 16u) != 0u;\n"
	"		bool shown = drawn;\n"
	"		if ((record.w & 0x80000000u) == 0u)\n"
	"		{\n"
	"			int from = int(texelFetch(runs, ivec3(0, y, slice), 0).r);\n"
	"			shown = false;\n"
	"			for (int k = 1; k < 16; k++)\n"
	"			{\n"
	"				int to = int(texelFetch(runs, ivec3(k, y, slice), 0).r);\n"
	"				if (x >= from && x < to)\n"
	"					shown = drawn;\n"
	"				if (to > right)\n"
	"					break;\n"
	"				drawn = !drawn;\n"
	"				from = to;\n"
	"			}\n"
	"		}\n"
	"		if (shown && kind == 2u)\n"
	"		{\n"
	"			uint steps = x >= side ? times(uint(x - side), record.y) : 0u - times(uint(side - x), record.y);\n"
	"			uint source = (record.x + steps) >> (record.z >> 24u);\n"
	"			uint page = (record.z >> ((source & 512u) != 0u ? 7u : 0u)) & 127u;\n"
	"			pixel = page_pixel(page, (record.z >> 14u) & 3u, (record.z >> 16u) & 255u, source & 511u);\n"
	"		}\n"
	"		else if (shown)\n"
	"		{\n"
	"			uint column = uint(x - side + int(record.y)) & 511u;\n"
	"			uint value;\n"
	"			if ((record.w & 32u) != 0u)\n"
	"			{\n"
	"				value = byte_at(record.x + column) + record.z;\n"
	"				pixel = (value & 255u) != 0u ? value : 0u;\n"
	"			}\n"
	"			else\n"
	"			{\n"
	"				value = ((word_at(record.x + column / 4u) >> (4u * (column & 3u))) & 15u) + record.z;\n"
	"				pixel = (value & 15u) != 0u ? value : 0u;\n"
	"			}\n"
	"		}\n"
	"	}\n"
	"#endif\n"
	"	result = uvec4(pixel & 0xffffu, 0u, 0u, 0u);\n"
	"}\n";

/* A sprite's rectangle: its corners (x and y from -1 to 1) and its number in the sprites' texture; its words
   (s32/video.h's S32_SPRITE_*) handed to its pixels */
static const char sprite_vertex_source[] =
	"in vec3 corner;\n"
	"uniform usampler2DArray sprites;\n"
	"flat out uvec4 r0, r1, r2, r3, r4, r5, r6, r7;\n"
	"void main()\n"
	"{\n"
	"	int number = int(corner.z);\n"
	"	ivec3 at = ivec3((number & 31) * 8, number >> 5, 0);\n"
	"	r0 = texelFetch(sprites, at, 0);\n"
	"	r1 = texelFetch(sprites, at + ivec3(1, 0, 0), 0);\n"
	"	r2 = texelFetch(sprites, at + ivec3(2, 0, 0), 0);\n"
	"	r3 = texelFetch(sprites, at + ivec3(3, 0, 0), 0);\n"
	"	r4 = texelFetch(sprites, at + ivec3(4, 0, 0), 0);\n"
	"	r5 = texelFetch(sprites, at + ivec3(5, 0, 0), 0);\n"
	"	r6 = texelFetch(sprites, at + ivec3(6, 0, 0), 0);\n"
	"	r7 = texelFetch(sprites, at + ivec3(7, 0, 0), 0);\n"
	"	gl_Position = vec4(corner.xy, 0.0, 1.0);\n"
	"}\n";

/* runtime/src/video.c's draw_sprite_row and put_sprite_pixel, a pixel at a time: the pixel's column and row in the
   sprite, the pen the zoom's steps take there, the words before it read for an end code, then the pen's pixel
   into the buffer, its marks and its shadow (the draw buffers a sprite does not write left out). The words:
   r0 x, x_end, y, y_end; r1 the zooms, the address, the bank; r2 the source's width, the flags, the end pen, the
   colour; r3 the transparent bits, the marks, the inside clip's left and right; r4 its top and bottom, the outside
   one's left and right; r5 its top and bottom, then the table's 16 entries to r7.y, two a word. BITS8 and INDIRECT: the
   ROM's graphics alone, of 8 bits a pen or 4, through the table or not (build_sprites) */
static const char sprite_source[] =
	"#ifdef GL_ES\n"
	"#define OUTPUT(n) layout(location = n) out\n"
	"#else\n"
	"#define OUTPUT(n) out\n"
	"#endif\n"
	PRODUCTS
	"uniform usampler2DArray sprite_rom;\n"
	"uniform usampler2DArray sprite_ram;\n"
	"uniform int ram_slice;\n"
	"uniform int ends_slice;\n"
	"flat in uvec4 r0, r1, r2, r3, r4, r5, r6, r7;\n"
	"OUTPUT(0) uvec4 pixel_out;\n"
	"OUTPUT(1) uvec4 marks_out;\n"
	"OUTPUT(2) uvec4 shadow_out;\n"
	"int signed_word(uint value)\n"
	"{\n"
	"	return value >= 0x80000000u ? -int(~value) - 1 : int(value);\n"
	"}\n"
	"uint graphics(bool from_ram, uint bank, uint index)\n"
	"{\n"
	"	if (from_ram)\n"
	"	{\n"
	"		index &= 0x7fffu;\n"
	"		return texelFetch(sprite_ram, ivec3(int(index & 255u), int(index >> 8u), ram_slice), 0).r;\n"
	"	}\n"
	"	uint place = (bank << 20u) | (index & 0xfffffu);\n"
	"	return texelFetch(sprite_rom, ivec3(int(place & 2047u), int((place >> 11u) & 2047u), int(place >> 22u)), 0).r;\n"
	"}\n"
	/* a ROM word's count to the first that ends a row (upload_sprite_rom) */
	"uint words_to_end(uint bank, uint index, bool bits8)\n"
	"{\n"
	"	uint place = (bank << 20u) | (index & 0xfffffu);\n"
	"	uint half_place = place >> 1u;\n"
	"	uint counts = texelFetch(sprite_rom, ivec3(int(half_place & 2047u), int((half_place >> 11u) & 2047u),\n"
	"		ends_slice + int(half_place >> 22u)), 0).r;\n"
	"	return (counts >> ((place & 1u) * 16u + (bits8 ? 8u : 0u))) & 255u;\n"
	"}\n"
	"uint table_entry(uint entry)\n"
	"{\n"
	"	uint word_number = entry >> 1u;\n"
	"	uvec4 words = word_number < 2u ? uvec4(r5.zw, 0u, 0u) : (word_number < 6u ? r6 : uvec4(r7.xy, 0u, 0u));\n"
	"	uint place = word_number < 2u ? word_number : (word_number < 6u ? word_number - 2u : word_number - 6u);\n"
	"	uint word = place == 0u ? words.x : (place == 1u ? words.y : (place == 2u ? words.z : words.w));\n"
	"	return (word >> (16u * (entry & 1u))) & 0xffffu;\n"
	"}\n"
	"void main()\n"
	"{\n"
	"	int x = int(gl_FragCoord.x);\n"
	"	int y = int(gl_FragCoord.y);\n"
	"	uint flags = r2.y;\n"
	"	bool leftwards = (flags & 1u) != 0u;\n"
	"	bool upwards = (flags & 2u) != 0u;\n"
	"#ifdef BITS8\n"
	"	const bool bits8 = BITS8;\n"
	"	const bool indirect = INDIRECT;\n"
	"	const bool from_ram = false;\n"
	"#else\n"
	"	bool bits8 = (flags & 4u) != 0u;\n"
	"	bool indirect = (flags & 8u) != 0u;\n"
	"	bool from_ram = (flags & 32u) != 0u;\n"
	"#endif\n"
	"	int first_x = signed_word(r0.x);\n"
	"	int first_y = signed_word(r0.z);\n"
	"	if (x < signed_word(r3.z) || x > signed_word(r3.w) || y < signed_word(r4.x) || y > signed_word(r4.y))\n"
	"		discard;\n"
	"	if (y >= signed_word(r5.x) && y <= signed_word(r5.y) && x >= signed_word(r4.z) && x <= signed_word(r4.w))\n"
	"		discard;\n"
	"	int column = leftwards ? first_x - x : x - first_x;\n"
	"	int row = upwards ? first_y - y : y - first_y;\n"
	"	int columns = leftwards ? first_x - signed_word(r0.y) : signed_word(r0.y) - first_x;\n"
	"	int rows = upwards ? first_y - signed_word(r0.w) : signed_word(r0.w) - first_y;\n"
	"	if (column < 0 || column >= columns || row < 0 || row >= rows)\n"
	"		discard;\n"
	/* the zooms' steps, 16.16, up to the pixel: column * x_zoom >> 16 in 32 bits */
	"	uint steps_across = times(uint(column), r1.x >> 16u) + (times(uint(column), r1.x & 0xffffu) >> 16u);\n"
	"	uint steps_down = times(uint(row), r1.y >> 16u) + (times(uint(row), r1.y & 0xffffu) >> 16u);\n"
	"	uint address = r1.z + times(r2.x, steps_down);\n"
	"	uint bits = bits8 ? 8u : 4u;\n"
	"	uint pens_shift = bits8 ? 2u : 3u;\n"
	"	uint pen_mask = (1u << bits) - 1u;\n"
	"	uint word_number = steps_across >> pens_shift;\n"
	"	uint last_pen = (1u << pens_shift) - 1u;\n"
	"	uint index = steps_across & last_pen;\n"
	"	uint end_pen = r2.z;\n"
	"	if (end_pen != 0u && word_number != 0u)\n"
	"	{\n"
	"		if (!from_ram)\n"
	"		{\n"
	"			if (words_to_end(r1.w, address, bits8) < word_number)\n"
	"				discard;\n"
	"		}\n"
	"		else\n"
	"			for (uint before = 0u; before < word_number; before++)\n"
	"				if ((graphics(from_ram, r1.w, address + before) & pen_mask) == pen_mask)\n"
	"					discard;\n"
	"	}\n"
	"	uint word = graphics(from_ram, r1.w, address + word_number);\n"
	"	uint pen = (word >> (32u - ((index + 1u) << (bits8 ? 3u : 2u)))) & pen_mask;\n"
	"	if (pen == ((index == 0u || index == last_pen) ? end_pen : 0u))\n"
	"		discard;\n"
	"	uint pixel;\n"
	"	if (!indirect)\n"
	"	{\n"
	"		if (pen == 0u)\n"
	"			discard;\n"
	"		pixel = r2.w | pen;\n"
	"	}\n"
	"	else\n"
	"	{\n"
	"		pixel = bits8 ? table_entry(pen >> 4u) | (pen & 15u) : table_entry(pen);\n"
	"		if ((pixel & r3.x) == r3.x)\n"
	"			discard;\n"
	"	}\n"
	"	pixel_out = uvec4(pixel & 0xffffu, 0u, 0u, 0u);\n"
	"	marks_out = uvec4(r3.y, 0u, 0u, 0u);\n"
	"	shadow_out = uvec4((flags & 16u) != 0u ? 1u : 0u, 0u, 0u, 0u);\n"
	"}\n";

/* A shadow over every pixel of its rectangle (sprite_covers): nothing to work out */
static const char cover_source[] =
	"#ifdef GL_ES\n"
	"#define OUTPUT(n) layout(location = n) out\n"
	"#else\n"
	"#define OUTPUT(n) out\n"
	"#endif\n"
	"OUTPUT(0) uvec4 pixel_out;\n"
	"OUTPUT(1) uvec4 marks_out;\n"
	"OUTPUT(2) uvec4 shadow_out;\n"
	"void main()\n"
	"{\n"
	"	pixel_out = uvec4(0u);\n"
	"	marks_out = uvec4(0u);\n"
	"	shadow_out = uvec4(1u, 0u, 0u, 0u);\n"
	"}\n";

/* A picture over the frame: its pixels (0xAARRGGBB, the frame's first row at the texture's row 'place.y', as the
   mixer's) where they are not transparent (alpha 0), the frame left as it is under those that are */
static const char overlay_source[] =
	"uniform usampler2DArray overlay;\n"
	"uniform ivec2 place;\n"
	"uniform int swap_red_blue;\n"
	"out vec4 colour;\n"
	"void main()\n"
	"{\n"
	"	uint pixel = texelFetch(overlay, ivec3(ivec2(gl_FragCoord.xy) - place, 0), 0).r;\n"
	"	if ((pixel >> 24u) == 0u)\n"
	"		discard;\n"
	"	vec3 shown = vec3((uvec3(pixel) >> uvec3(16u, 8u, 0u)) & 255u) / 255.0;\n"
	"	colour = vec4(swap_red_blue != 0 ? shown.bgr : shown, 1.0);\n"
	"}\n";

static const GLfloat rectangle_corners[] = { -1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f };

/* A machine's own textures and what they hold: a port with two (three and four players on one device,
   four_players.c) draws both machines' screens, whose tiles, sprite ROM and pictures over the frame are the same */
typedef struct machine_textures
{
	bool made;
	GLuint textures[TEXTURES];              /* the one drawn with now */
	GLuint turns[TEXTURES][TURNS];          /* those that go up every frame: one after another (next_texture) */
	int turn[TEXTURES];
	bool layers_up;
	uint32_t layers_frame;          /* the frame whose layers are up */
	uint16_t rows[HEIGHT][2];       /* the layers empty in each row, a bit each; the backdrop's colour there */
	bool marked[SPRITE_BUFFERS];    /* the sprite buffers with a mark in them, or that may have */
	int sprite_rows[TURNS];         /* the sprites' textures' rows, and the copies of sprite RAM's slices */
	int ram_slices[TURNS];
} machine_textures;

/* A mixing's program: with nothing but the sprites, their shadows and up to PLAIN_LAYERS layers (as nearly every frame),
   with any layers and those that blend, with the sprites' marks too, with everything */
enum { MIX_PLAIN, MIX_BLEND, MIX_EXTRA, MIX_ALL, MIXES };
#define PLAIN_LAYERS 4
#define TEXT_OF(number) #number
#define DEFINE_NUMBER(name, number) "#define " name " " TEXT_OF(number) "\n"

typedef struct mixer_program
{
	GLuint number;
	GLint place, first, screen, last_column, flips, group_shift, group_mask, shadow_mask, sprite_bits, shadow_pen,
		blend_factor, offsets, fade, extra_used, swap, sprite_buffer, shadowed;
} mixer_program;

/* A program for the layers' rows (LAYER_PLAIN: a tilemap's of one run; LAYER_ALL: any), and for sprites (the ROM's
   graphics of 4 bits a pen, through the table and not, and of 8 through it; SPRITE_ALL any; SPRITE_COVER a shadow over
   all its rectangle) */
enum { LAYER_PLAIN, LAYER_ALL, LAYER_PROGRAMS };
enum { SPRITE_TABLE_4, SPRITE_DIRECT_4, SPRITE_TABLE_8, SPRITE_ALL, SPRITE_COVER, SPRITE_PROGRAMS };

typedef struct layer_program
{
	GLuint number;
	GLint slice, right, side;
} layer_program;

typedef struct sprite_program
{
	GLuint number;
	GLint ram_slice, ends_slice;
} sprite_program;

static struct
{
	bool tried;
	bool ready;
	bool swap_red_blue;    /* (SDL's GLES 2 keeps an ARGB texture's bytes as RGBA, its own shader swapping them) */
	mixer_program mixers[MIXES];
	GLuint framebuffer;
	machine_textures machines[GL_MIXER_MACHINES];
	int machine;           /* the one whose screens are drawn now, and where its sprites are written down */
	const s32_sprite_ops *(*sprite_ops)(void);
	void (*sprite_ops_done)(void);
	GLuint checked;        /* the window's texture the framebuffer was found complete with */
	bool draws_layers;     /* the layers' shader built, and the tiles' texture within GL's sizes */
	layer_program layers[LAYER_PROGRAMS];
	bool slices_checked;   /* the framebuffer found complete with a layer's slice */
	const uint8_t *const *tile_pens;    /* the pens up, and how many tiles */
	uint32_t tiles_up;
	uint16_t tile_lines[TILES_NAMED];   /* each tile's lines with something in them, a bit each */
	bool draws_sprites;    /* the sprites' shader built */
	sprite_program sprites[SPRITE_PROGRAMS];
	GLuint sprite_framebuffer;
	int rom_slices;        /* the sprite ROM's slices of words, before those of its rows' ends */
	void (GL_API *colour_mask)(GLuint number, GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha);
	bool sprites_checked;  /* the sprites' framebuffer found complete */
	uint32_t (*sprite_word)(uint32_t place);    /* the sprite ROM up, and its banks */
	uint32_t sprite_banks;
	const uint8_t *const *sprite_tiles;         /* (the graphics the ROM went up with) */
	GLfloat *corners;      /* the sprites' rectangles, 6 corners of x, y and the sprite's number each */
	size_t corner_room;    /* (COVER_PARTS times 18 a sprite: a shadow in parts, leave_outside_clip) */
	GLuint overlay_program;    /* the pictures over the frame's shader (0: not built) */
	GLint overlay_place, overlay_swap;
} gl;

static machine_textures *own(void)
{
	return &gl.machines[gl.machine];
}

/* A texture: the graphics' and the picture's the first machine's always, the others the machine's drawn now */
static GLuint *texture_at(int number)
{
	const bool same = number == TEXTURE_TILES || number == TEXTURE_SPRITE_ROM || number == TEXTURE_OVERLAY;

	return &gl.machines[same ? 0 : gl.machine].textures[number];
}

/* The next of a texture's turns, for what goes up now: none of the frames the GPU has yet to draw reads it, so that its
   upload does not wait for them. It holds nothing of the last one's */
static void next_texture(int number)
{
	machine_textures *const machine = own();

	machine->turn[number] = (machine->turn[number] + 1) % TURNS;
	machine->textures[number] = machine->turns[number][machine->turn[number]];
}

static GLuint compile(GLenum kind, const char *version, const char *defines, const char *source, const char *what)
{
	const GLchar *const parts[3] = { version, defines, source };
	const GLuint shader = glCreateShader(kind);
	GLint compiled = 0;

	glShaderSource(shader, 3, parts, NULL);
	glCompileShader(shader);
	glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
	if (!compiled)
	{
		char log[2048] = "";

		glGetShaderInfoLog(shader, sizeof(log), NULL, log);
		fprintf(stderr, "gl: the %s's %s shader does not build: %s\n", what, kind == GL_VERTEX_SHADER ? "vertex" : "fragment",
			log);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

/* OpenGL 3's glBindFragDataLocation (GLSL 1.30 has no layout for a fragment shader's outputs; OpenGL ES 3's
   GLSL has, and no such function) */
static void (GL_API *bind_frag_data_location)(GLuint program, GLuint number, const GLchar *name);

/* What masks one of a framebuffer's attachments (OpenGL 3's glColorMaski; in OpenGL ES 3 an extension's), or NULL */
static void (GL_API *colour_mask_function(bool es))(GLuint, GLboolean, GLboolean, GLboolean, GLboolean)
{
	const char *const extensions = es ? (const char *)glGetString(GL_EXTENSIONS) : NULL;
	const char *name = es ? NULL : "glColorMaski";
	void (GL_API *function)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean) = NULL;

	if (extensions && strstr(extensions, "GL_OES_draw_buffers_indexed"))
		name = "glColorMaskiOES";
	else if (extensions && strstr(extensions, "GL_EXT_draw_buffers_indexed"))
		name = "glColorMaskiEXT";
	if (name)
		*(void **)&function = (void *)SDL_GL_GetProcAddress(name);
	return function;
}

/* A program of 'vertex_text' and 'fragment_text' with 'defines', or 0; the fragment shader's 'outputs' (NULL-ended) numbered
   from 0 on OpenGL */
static GLuint build(const char *version, const char *defines, const char *vertex_text, const char *fragment_text,
	const char *const *outputs, const char *what)
{
	const GLuint vertex = compile(GL_VERTEX_SHADER, version, defines, vertex_text, what);
	const GLuint fragment = vertex ? compile(GL_FRAGMENT_SHADER, version, defines, fragment_text, what) : 0;
	GLuint program;
	GLint linked = 0;

	if (!fragment)
	{
		if (vertex)
			glDeleteShader(vertex);
		return 0;
	}
	program = glCreateProgram();
	glAttachShader(program, vertex);
	glAttachShader(program, fragment);
	glBindAttribLocation(program, ATTRIBUTE_CORNER, "corner");
	for (GLuint number = 0; outputs && outputs[number] && bind_frag_data_location; number++)
		bind_frag_data_location(program, number, outputs[number]);
	glLinkProgram(program);
	glDeleteShader(vertex);
	glDeleteShader(fragment);
	glGetProgramiv(program, GL_LINK_STATUS, &linked);
	if (!linked)
	{
		char log[2048] = "";

		glGetProgramInfoLog(program, sizeof(log), NULL, log);
		fprintf(stderr, "gl: the %s's shader does not link: %s\n", what, log);
		return 0;
	}
	return program;
}

static GLuint make_array(int unit, GLint format, GLenum layout, GLenum type, int width, int height, int depth)
{
	GLuint texture = 0;

	glGenTextures(1, &texture);
	glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
	glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
	glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, format, width, height, depth, 0, layout, type, NULL);
	return texture;
}

/* A texture that goes up every frame: one for each of its turns */
static void make_turns(int texture, GLint format, GLenum layout, GLenum type, int width, int height, int depth)
{
	for (int turn = 0; turn < TURNS; turn++)
		own()->turns[texture][turn] = make_array(UNIT_LAYERS + texture, format, layout, type, width, height, depth);
	own()->textures[texture] = own()->turns[texture][0];
}

/* The machine's textures, but the graphics' (made with the first frame's), as it is first drawn */
static void make_textures(void)
{
	if (own()->made)
		return;
	*texture_at(TEXTURE_LAYERS) = make_array(UNIT_LAYERS, GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, WIDTH, HEIGHT,
		LAYER_SLICES);
	*texture_at(TEXTURE_MARKS) = make_array(UNIT_MARKS, GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, WIDTH, HEIGHT,
		SPRITE_BUFFERS);
	*texture_at(TEXTURE_SHADOWS) = make_array(UNIT_SHADOWS, GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, WIDTH, HEIGHT,
		SPRITE_BUFFERS);
	make_turns(TEXTURE_EMPTY, GL_RG16UI, GL_RG_INTEGER, GL_UNSIGNED_SHORT, HEIGHT, 1, 1);
	make_turns(TEXTURE_PALETTES, GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 128, 128, PALETTE_SLICES);
	make_turns(TEXTURE_EXTRA_SET, GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, 128, 128, SCREENS);
	make_turns(TEXTURE_ORDERS, GL_RGBA16UI, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, ORDER_WIDTH, 16, SCREENS);
	if (gl.layers[LAYER_ALL].number)
	{
		make_turns(TEXTURE_VIDEO_RAM, GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 256, 256, 1);
		make_turns(TEXTURE_RECORDS, GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, HEIGHT, 1, ROW_SLICES);
		make_turns(TEXTURE_RUNS, GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 16, HEIGHT, ROW_SLICES);
	}
	if (gl.sprites[SPRITE_ALL].number)
	{
		make_turns(TEXTURE_SPRITE_RAM, GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, 256, 128, 1);
		make_turns(TEXTURE_SPRITES, GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, SPRITES_ACROSS * 8, 64, 1);
		for (int turn = 0; turn < TURNS; turn++)
		{
			own()->ram_slices[turn] = 1;
			own()->sprite_rows[turn] = 64;
		}
	}
	for (int y = 0; y < HEIGHT; y++)
		own()->rows[y][0] = 1u << S32_MIX_SPRITES;    /* (no layer's: PLAIN's lists end in it) */
	for (int buffer = 0; buffer < SPRITE_BUFFERS; buffer++)
		own()->marked[buffer] = true;
	own()->made = true;
}

/* A mixing's program, its textures' units and its uniforms' places; false when it does not build */
static bool build_mixer(int mix, const char *version)
{
	static const char *const defines[MIXES] = { "#define PLAIN\n" DEFINE_NUMBER("LAYERS_READ", PLAIN_LAYERS),
		"#define BLEND\n", "#define BLEND\n#define EXTRA\n", "#define BLEND\n#define EXTRA\n#define FADE\n" };
	mixer_program *const mixer = &gl.mixers[mix];
	const GLuint number = build(version, defines[mix], vertex_source, fragment_source, NULL, "mixer");

	mixer->number = number;
	if (!number)
		return false;
	mixer->place = glGetUniformLocation(number, "place");
	mixer->first = glGetUniformLocation(number, "first");
	mixer->screen = glGetUniformLocation(number, "screen");
	mixer->last_column = glGetUniformLocation(number, "last_column");
	mixer->flips = glGetUniformLocation(number, "flips");
	mixer->group_shift = glGetUniformLocation(number, "group_shift");
	mixer->group_mask = glGetUniformLocation(number, "group_mask");
	mixer->shadow_mask = glGetUniformLocation(number, "shadow_mask");
	mixer->sprite_bits = glGetUniformLocation(number, "sprite_bits");
	mixer->shadow_pen = glGetUniformLocation(number, "shadow_pen");
	mixer->blend_factor = glGetUniformLocation(number, "blend_factor");
	mixer->offsets = glGetUniformLocation(number, "offsets");
	mixer->fade = glGetUniformLocation(number, "fade");
	mixer->extra_used = glGetUniformLocation(number, "extra_used");
	mixer->swap = glGetUniformLocation(number, "swap_red_blue");
	mixer->sprite_buffer = glGetUniformLocation(number, "sprite_buffer");
	mixer->shadowed = glGetUniformLocation(number, "shadowed");
	glUseProgram(number);
	glUniform1i(glGetUniformLocation(number, "layers"), UNIT_LAYERS);
	glUniform1i(glGetUniformLocation(number, "marks"), UNIT_MARKS);
	glUniform1i(glGetUniformLocation(number, "empty"), UNIT_EMPTY);
	glUniform1i(glGetUniformLocation(number, "palettes"), UNIT_PALETTES);
	glUniform1i(glGetUniformLocation(number, "extra_set"), UNIT_EXTRA_SET);
	glUniform1i(glGetUniformLocation(number, "orders"), UNIT_ORDERS);
	glUniform1i(glGetUniformLocation(number, "shadows"), UNIT_SHADOWS);
	return true;
}

static bool build_layers(int index, const char *version)
{
	layer_program *const program = &gl.layers[index];
	const GLuint number = build(version, index == LAYER_PLAIN ? "#define PLAIN\n" : "", vertex_source, layer_source, NULL,
		"layers' drawing");

	program->number = number;
	if (!number)
		return false;
	program->slice = glGetUniformLocation(number, "slice");
	program->right = glGetUniformLocation(number, "right");
	program->side = glGetUniformLocation(number, "side");
	glUseProgram(number);
	glUniform1i(glGetUniformLocation(number, "video_ram"), UNIT_VIDEO_RAM);
	glUniform1i(glGetUniformLocation(number, "tiles"), UNIT_TILES);
	glUniform1i(glGetUniformLocation(number, "records"), UNIT_RECORDS);
	glUniform1i(glGetUniformLocation(number, "runs"), UNIT_RUNS);
	return true;
}

static bool build_sprites(int index, const char *version)
{
	static const char *const outputs[] = { "pixel_out", "marks_out", "shadow_out", NULL };
	sprite_program *const program = &gl.sprites[index];
	static const char *const defines[SPRITE_PROGRAMS] = { "#define BITS8 false\n#define INDIRECT true\n",
		"#define BITS8 false\n#define INDIRECT false\n", "#define BITS8 true\n#define INDIRECT true\n", "", "" };
	const bool cover = index == SPRITE_COVER;
	const GLuint number = build(version, defines[index],
		cover ? vertex_source : sprite_vertex_source, cover ? cover_source : sprite_source, outputs, "sprites' drawing");

	program->number = number;
	if (!number)
		return false;
	program->ram_slice = glGetUniformLocation(number, "ram_slice");
	program->ends_slice = glGetUniformLocation(number, "ends_slice");
	glUseProgram(number);
	glUniform1i(glGetUniformLocation(number, "sprite_rom"), UNIT_SPRITE_ROM);
	glUniform1i(glGetUniformLocation(number, "sprite_ram"), UNIT_SPRITE_RAM);
	glUniform1i(glGetUniformLocation(number, "sprites"), UNIT_SPRITES);
	return true;
}

bool gl_mixer_open(SDL_Renderer *renderer)
{
	static const char es_version[] =
		"#version 300 es\n"
		"precision highp float;\n"
		"precision highp int;\n"
		"precision highp usampler2DArray;\n"
#ifdef __SWITCH__
		"#define SLOW_PRODUCTS\n"
#endif
		;
	const char *const name = SDL_GetRendererName(renderer);
	const bool es = name && strcmp(name, "opengles2") == 0;
#ifdef ORUNNERS_PACE_TEST
	/* (SLOW_PRODUCTS in the environment: the Switch's products, for --gpu-check on a computer) */
	const char *const gl_version = SDL_getenv("SLOW_PRODUCTS") ? "#version 130\n#define SLOW_PRODUCTS\n" : "#version 130\n";
#else
	const char *const gl_version = "#version 130\n";
#endif
	const char *const version = es ? es_version : gl_version;
	GLint program = 0, active = 0, most_size = 0, most_slices = 0;

	if (gl.tried)
		return gl.ready;
	gl.tried = true;
	if (!name || (!es && strcmp(name, "opengl") != 0))
	{
		fprintf(stderr, "gl: the frames mixed by the CPU (the renderer %s)\n", name ? name : "none");
		return false;
	}
	if (!gl_load_functions_3())
	{
		fprintf(stderr, "gl: the frames mixed by the CPU (the renderer's GL lacks OpenGL 3's functions)\n");
		return false;
	}
	SDL_FlushRenderer(renderer);    /* (its context the current one) */
	glGetIntegerv(GL_CURRENT_PROGRAM, &program);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	if (!build_mixer(MIX_ALL, version))
	{
		fprintf(stderr, "gl: the frames mixed by the CPU (%s)\n", (const char *)glGetString(GL_VERSION));
		return false;
	}
	/* (a shorter program that does not build is no loss: the one with everything draws the same) */
	for (int mix = 0; mix < MIX_ALL; mix++)
		if (!build_mixer(mix, version) && mix != MIX_PLAIN)    /* (its lists are its own: upload_orders) */
			gl.mixers[mix] = gl.mixers[MIX_ALL];
	/* the layers' shader, and its textures but the tiles' (made with the first frame's tiles) */
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &most_size);
	glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &most_slices);
	if (most_size >= TILES_SIDE && build_layers(LAYER_ALL, version))
	{
		if (!build_layers(LAYER_PLAIN, version))
			gl.layers[LAYER_PLAIN] = gl.layers[LAYER_ALL];
		gl.draws_layers = most_slices >= 2;    /* (the tiles' 0x8000, two slices) */
	}
	else
		fprintf(stderr, "gl: the layers drawn by the CPU (the most a texture's side: %d)\n", most_size);

	/* the sprites' shader, and its textures but the ROM's (made with the first frame's graphics) */
	if (!es)
		*(void **)&bind_frag_data_location = (void *)SDL_GL_GetProcAddress("glBindFragDataLocation");
	if (most_size >= ROM_SIDE && (es || bind_frag_data_location) && build_sprites(SPRITE_ALL, version))
	{
		for (int index = 0; index < SPRITE_PROGRAMS; index++)
			if (index != SPRITE_ALL && !build_sprites(index, version))
				gl.sprites[index] = gl.sprites[SPRITE_ALL];
		gl.colour_mask = colour_mask_function(es);
		glGenFramebuffers(1, &gl.sprite_framebuffer);
		gl.draws_sprites = true;
	}
	else
		fprintf(stderr, "gl: the sprites drawn by the CPU (the most a texture's side: %d)\n", most_size);

	/* the pictures over the frame's shader, and its texture */
	gl.overlay_program = build(version, "", vertex_source, overlay_source, NULL, "pictures over the frame");
	if (gl.overlay_program)
	{
		gl.overlay_place = glGetUniformLocation(gl.overlay_program, "place");
		gl.overlay_swap = glGetUniformLocation(gl.overlay_program, "swap_red_blue");
		glUseProgram(gl.overlay_program);
		glUniform1i(glGetUniformLocation(gl.overlay_program, "overlay"), UNIT_OVERLAY);
		*texture_at(TEXTURE_OVERLAY) = make_array(UNIT_OVERLAY, GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, WIDTH, HEIGHT, 1);
	}
	glGenFramebuffers(1, &gl.framebuffer);
	gl.sprite_ops = s32_video_sprite_ops;
	gl.sprite_ops_done = s32_video_sprite_ops_done;
	make_textures();
	glActiveTexture((GLenum)active);
	glUseProgram((GLuint)program);
	gl.swap_red_blue = es;
	gl.ready = true;
	fprintf(stderr, "gl: the frames mixed on the GPU (%s, %s)\n", name, (const char *)glGetString(GL_VERSION));
	return true;
}

/* The state of GL's the mixer changes, as it was */
typedef struct gl_state
{
	GLint program, active, buffer, viewport[4], draw_framebuffer, read_framebuffer;
	GLint unpack_row, unpack_alignment, pack_row, pack_alignment;
	GLboolean scissor, blend;
	GLint enabled, size, type, normalized, stride, attribute_buffer;
	void *pointer;
	uint32_t others;    /* (the other vertex attributes' arrays that were on, 1 to 31: one bit each) */
} gl_state;

static void keep_state(gl_state *state)
{
	glGetIntegerv(GL_CURRENT_PROGRAM, &state->program);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &state->active);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &state->buffer);
	glGetIntegerv(GL_VIEWPORT, state->viewport);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &state->draw_framebuffer);
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &state->read_framebuffer);
	glGetIntegerv(GL_UNPACK_ROW_LENGTH, &state->unpack_row);
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &state->unpack_alignment);
	glGetIntegerv(GL_PACK_ROW_LENGTH, &state->pack_row);
	glGetIntegerv(GL_PACK_ALIGNMENT, &state->pack_alignment);
	state->scissor = glIsEnabled(GL_SCISSOR_TEST);
	state->blend = glIsEnabled(GL_BLEND);
	glGetVertexAttribiv(ATTRIBUTE_CORNER, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &state->enabled);
	glGetVertexAttribiv(ATTRIBUTE_CORNER, GL_VERTEX_ATTRIB_ARRAY_SIZE, &state->size);
	glGetVertexAttribiv(ATTRIBUTE_CORNER, GL_VERTEX_ATTRIB_ARRAY_TYPE, &state->type);
	glGetVertexAttribiv(ATTRIBUTE_CORNER, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &state->normalized);
	glGetVertexAttribiv(ATTRIBUTE_CORNER, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &state->stride);
	glGetVertexAttribiv(ATTRIBUTE_CORNER, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &state->attribute_buffer);
	glGetVertexAttribPointerv(ATTRIBUTE_CORNER, GL_VERTEX_ATTRIB_ARRAY_POINTER, &state->pointer);
	/* The renderer's own vertex attributes' arrays go off while this draws (SDL's for OpenGL ES leaves its colour's
	   and its texture's corner's on, in its buffer of a few vertices): this draws only from ATTRIBUTE_CORNER, and a
	   GPU's driver reads every array that is on for every vertex drawn, past that buffer's end with the sprites'
	   thousands (NVIDIA's for OpenGL ES read it on the processor, and the game ended when the memory after it was
	   not there). They are put back as they were. */
	state->others = 0;
	{
		GLint most = 0;

		glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &most);
		for (GLint index = 1; index < most && index < 32; index++)
		{
			GLint on = 0;

			glGetVertexAttribiv((GLuint)index, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &on);
			if (on)
			{
				state->others |= (uint32_t)1 << index;
				glDisableVertexAttribArray((GLuint)index);
			}
		}
	}
}

static void put_state_back(const gl_state *state)
{
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)state->draw_framebuffer);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)state->read_framebuffer);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, state->unpack_row);
	glPixelStorei(GL_UNPACK_ALIGNMENT, state->unpack_alignment);
	glPixelStorei(GL_PACK_ROW_LENGTH, state->pack_row);
	glPixelStorei(GL_PACK_ALIGNMENT, state->pack_alignment);
	glActiveTexture((GLenum)state->active);
	glBindBuffer(GL_ARRAY_BUFFER, (GLuint)state->attribute_buffer);
	glVertexAttribPointer(ATTRIBUTE_CORNER, state->size, (GLenum)state->type, (GLboolean)state->normalized,
		state->stride, state->pointer);
	if (!state->enabled)
		glDisableVertexAttribArray(ATTRIBUTE_CORNER);
	for (GLuint index = 1; index < 32; index++)
		if (state->others & (uint32_t)1 << index)
			glEnableVertexAttribArray(index);
	glBindBuffer(GL_ARRAY_BUFFER, (GLuint)state->buffer);
	if (state->scissor)
		glEnable(GL_SCISSOR_TEST);
	if (state->blend)
		glEnable(GL_BLEND);
	glViewport(state->viewport[0], state->viewport[1], state->viewport[2], state->viewport[3]);
	glUseProgram((GLuint)state->program);
}

/* The window's texture's GL number: a 2D texture (not a rectangle's), or 0 */
#ifdef ORUNNERS_SDL2_LAYER
/* (SDL 2 has no texture's properties: the texture bound by SDL, its number read, and let go) */
static GLuint texture_number(SDL_Texture *texture)
{
	GLint number = 0;

	if (SDL_GL_BindTexture(texture, NULL, NULL) != 0)
		return 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &number);
	SDL_GL_UnbindTexture(texture);
	return (GLuint)number;
}
#else
static GLuint texture_number(SDL_Texture *texture)
{
	const SDL_PropertiesID properties = SDL_GetTextureProperties(texture);
	const bool es = gl.swap_red_blue;
	const Sint64 number = SDL_GetNumberProperty(properties,
		es ? SDL_PROP_TEXTURE_OPENGLES2_TEXTURE_NUMBER : SDL_PROP_TEXTURE_OPENGL_TEXTURE_NUMBER, 0);
	const Sint64 target = SDL_GetNumberProperty(properties,
		es ? SDL_PROP_TEXTURE_OPENGLES2_TEXTURE_TARGET_NUMBER : SDL_PROP_TEXTURE_OPENGL_TEXTURE_TARGET_NUMBER, 0);

	return target == GL_TEXTURE_2D ? (GLuint)number : 0;
}
#endif

/* The mixer's framebuffer drawing into the window's texture */
static bool attach(GLuint number)
{
	glBindFramebuffer(GL_FRAMEBUFFER, gl.framebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, number, 0);
	if (gl.checked != number)
	{
		const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

		if (status != GL_FRAMEBUFFER_COMPLETE)
		{
			fprintf(stderr, "gl: the mixer cannot draw into the window's texture (0x%04X)\n", status);
			return false;
		}
		gl.checked = number;
	}
	return true;
}

static void upload(int texture, int y, int slice, int width, int height, GLenum layout, GLenum type, int row,
	const void *pixels)
{
	glActiveTexture(GL_TEXTURE0 + (GLenum)(UNIT_LAYERS + texture));
	glBindTexture(GL_TEXTURE_2D_ARRAY, *texture_at(texture));
	glPixelStorei(GL_UNPACK_ROW_LENGTH, row);
	glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, y, slice, width, height, 1, layout, type, pixels);
}

/* The tiles' pens up, the first time and when the game's graphics change: TILES_ACROSS x TILES_ACROSS tiles a
   slice, in rows, for every number a cell can name, those past the last tile round to the first: here, not in the
   layers' shader, where a Raspberry Pi 4's GPU took a third of a tilemap's pixel's work for the division (issue 86) */
static bool upload_tiles(const s32_mixing *mixing)
{
	const uint32_t count = mixing->tile_count;
	const int slices = TILES_NAMED / TILES_SLICE;
	GLint most = 0;
	uint8_t *pens;

	if (gl.tiles_up == count && (gl.machine != 0 || gl.tile_pens == mixing->tile_pens))    /* (the other machines' the same) */
		return true;
	glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &most);
	if (!mixing->tile_pens || count < 1 || slices > most || !(pens = malloc((size_t)TILES_SIDE * TILES_SIDE)))
	{
		fprintf(stderr, "gl: the tiles' pens cannot go up (%u tiles)\n", (unsigned)count);
		return false;
	}
	if (!*texture_at(TEXTURE_TILES))
		*texture_at(TEXTURE_TILES) = make_array(UNIT_TILES, GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, TILES_SIDE,
			TILES_SIDE, slices);
	else
	{
		glActiveTexture(GL_TEXTURE0 + UNIT_TILES);
		glBindTexture(GL_TEXTURE_2D_ARRAY, *texture_at(TEXTURE_TILES));
		glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8UI, TILES_SIDE, TILES_SIDE, slices, 0, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
			NULL);
	}
	memset(gl.tile_lines, 0, sizeof(gl.tile_lines));
	for (int slice = 0; slice < slices; slice++)
	{
		memset(pens, 0, (size_t)TILES_SIDE * TILES_SIDE);
		for (uint32_t index = 0; index < TILES_SLICE; index++)
		{
			const uint8_t *const tile = mixing->tile_pens[((uint32_t)slice * TILES_SLICE + index) % count];

			if (tile)
				for (int row = 0; row < 16; row++)
				{
					memcpy(&pens[((size_t)(index / TILES_ACROSS) * 16 + (size_t)row) * TILES_SIDE + (index % TILES_ACROSS) * 16],
						&tile[row * 16], 16);
					for (int column = 0; column < 16; column++)
						if (tile[row * 16 + column])
							gl.tile_lines[(uint32_t)slice * TILES_SLICE + index] |= (uint16_t)(1u << row);
				}
		}
		upload(TEXTURE_TILES, 0, slice, TILES_SIDE, TILES_SIDE, GL_RED_INTEGER, GL_UNSIGNED_BYTE, 0, pens);
	}
	free(pens);
	gl.tile_pens = mixing->tile_pens;
	gl.tiles_up = count;
	return true;
}

static void bind_textures(void)
{
	for (int texture_index = 0; texture_index < TEXTURES; texture_index++)
	{
		glActiveTexture(GL_TEXTURE0 + (GLenum)(UNIT_LAYERS + texture_index));
		glBindTexture(GL_TEXTURE_2D_ARRAY, *texture_at(texture_index));
	}
}

/* A layer's empty rows into every layer's (they go up with the mixing) */
static void keep_empty_rows(int slice, const bool *empty)
{
	for (int y = 0; y < HEIGHT; y++)
		own()->rows[y][0] = (uint16_t)((own()->rows[y][0] & ~(1u << slice)) | (empty[y] ? 1u << slice : 0u));
}

/* A word of the video RAM's, as the layers' shader reads it */
static uint32_t video_word(const s32_mixing *mixing, uint32_t index)
{
	uint16_t word;

	memcpy(&word, &mixing->video_ram[(index & 0xffffu) * 2], sizeof(word));
	return word;
}

/* Whether a row of a tilemap's has nothing in it: the line it takes of every cell from its first column's to its last's
   (the shader's steps, round the two pages' 64 cells) all transparent */
static bool tilemap_row_blank(const uint32_t *record, const s32_mixing *mixing)
{
	const uint32_t shift = record[2] >> 24;
	const uint32_t y = (record[2] >> 16) & 255u, bank = (record[2] >> 14) & 3u;
	const int64_t way = (int64_t)(int32_t)record[1] * (mixing->width - 1);
	const uint32_t left = record[0] - record[1] * (uint32_t)mixing->side;
	const uint32_t right = left + (uint32_t)way;
	uint32_t cell = ((left >> shift) & 1023u) >> 4;
	const uint32_t last = ((right >> shift) & 1023u) >> 4;
	const uint32_t step = way < 0 ? 63u : 1u;
	const bool all = ((way < 0 ? -way : way) >> shift) >= 1000;    /* (round to its first cell, or nearly) */

	for (int count = 0; count < 64; count++, cell = (cell + step) & 63u)
	{
		const uint32_t page = (record[2] >> (cell & 32u ? 7 : 0)) & 127u;
		const uint32_t word = video_word(mixing, page << 9 | (y >> 4) << 5 | (cell & 31u));
		const uint32_t line = word & 0x8000u ? 15u - (y & 15u) : y & 15u;

		if ((gl.tile_lines[bank << 13 | (word & 0x1fffu)] >> line) & 1u)
			return false;
		if (cell == last && !all)
			break;
	}
	return true;
}

/* Whether a row of the text's has nothing in it: each character's line blank */
static bool text_row_blank(const uint32_t *record, int row, const s32_mixing *mixing)
{
	const uint32_t y = (uint32_t)(record[1] ? 255 - row : row);
	const int columns = mixing->side ? 320 : mixing->width;
	const int left = record[1] ? 512 - columns : 0;
	uint32_t before = ~0u;

	for (int cell = left / 8; cell <= (left + columns - 1) / 8; cell++)
	{
		const uint32_t word = video_word(mixing, ((record[0] >> 4) & 0x1fu) << 11 | (y >> 3) << 6 | (uint32_t)cell) & 0x1ffu;
		const uint32_t line = ((record[0] & 7u) << 9 | word) * 16u + (y & 7u) * 2u;

		if (word == before)
			continue;
		before = word;
		if (video_word(mixing, line) || video_word(mixing, line + 1))
			return false;
	}
	return true;
}

/* Whether a row of the bitmap's has nothing in it: its columns all pen 0 */
static bool bitmap_row_blank(const uint32_t *record, const s32_mixing *mixing)
{
	const uint32_t first = record[1] - (uint32_t)mixing->side;

	for (int x = 0; x < mixing->width; x++)
	{
		const uint32_t column = (first + (uint32_t)x) & 511u;
		const uint32_t at = record[0] + column;
		const uint32_t pen = record[3] & 32u ? (video_word(mixing, at >> 1) >> (8 * (at & 1u))) & 255u
			: (video_word(mixing, record[0] + column / 4) >> (4 * (column & 3u))) & 15u;

		if (pen)
			return false;
	}
	return true;
}

/* Whether a row's runs draw none of its columns (the layers' shader's walk of them) */
static bool runs_blank(const uint16_t *runs, bool drawn, int width)
{
	for (int k = 1; k < 16; k++, drawn = !drawn)
	{
		if (drawn && runs[k] > runs[k - 1] && runs[k - 1] < width)
			return false;
		if (runs[k] >= width)
			break;
	}
	return true;
}

/* A described layer's rows up, in its slice of the records and the runs, and which are to be drawn: those of one run
   over the whole row marked (bit 31 of the record's last word), so that no pixel of theirs reads the runs, and those
   with nothing in them empty */
static void upload_rows(int slice, const s32_layer_rows *rows, const s32_mixing *mixing)
{
	static uint32_t records[HEIGHT][4];
	bool empty[HEIGHT];

	memcpy(records, rows->records, sizeof(records));
	for (int y = 0; y < HEIGHT; y++)
	{
		uint32_t *const record = records[y];
		const uint32_t kind = record[3] & 15u;
		const bool whole = rows->runs[y][0] == 0 && rows->runs[y][1] >= mixing->width;

		empty[y] = rows->empty[y];
		if (kind == S32_ROWS_TEXT)
		{
			empty[y] = empty[y] || text_row_blank(record, y, mixing);
			continue;
		}
		if (whole)
			record[3] |= 0x80000000u;
		empty[y] = empty[y] || runs_blank(rows->runs[y], record[3] & 16u, mixing->width)
			|| (kind == S32_ROWS_TILEMAP ? tilemap_row_blank(record, mixing) : bitmap_row_blank(record, mixing));
	}
	upload(TEXTURE_RECORDS, 0, slice, HEIGHT, 1, GL_RGBA_INTEGER, GL_UNSIGNED_INT, 0, records);
	upload(TEXTURE_RUNS, 0, slice, 16, HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 0, rows->runs);
	keep_empty_rows(slice, empty);
}

/* A rectangle of some rows ('from' to before 'to', all their columns) as two triangles' corners into 'into' */
static GLfloat *put_rows(GLfloat *into, int from, int to)
{
	const GLfloat y0 = 2.0f * (GLfloat)from / HEIGHT - 1.0f, y1 = 2.0f * (GLfloat)to / HEIGHT - 1.0f;
	const GLfloat corners[12] = { -1.0f, y0, 1.0f, y0, -1.0f, y1, 1.0f, y0, 1.0f, y1, -1.0f, y1 };

	memcpy(into, corners, sizeof(corners));
	return into + 12;
}

/* A described layer drawn into its slice of the layers (its rows up, the textures bound): its rows that are not empty,
   which the mixing does not read, a tilemap's of one run by their own program */
static bool draw_layer(int slice, const s32_layer_rows *rows, const s32_mixing *mixing)
{
	static GLfloat corners[LAYER_PROGRAMS][HEIGHT * 12];
	const uint16_t (*const rows_up)[2] = own()->rows;
	GLfloat *end[LAYER_PROGRAMS] = { corners[LAYER_PLAIN], corners[LAYER_ALL] };

	for (int y = 0, from; y < HEIGHT; y = from)
	{
		int kind = -1;

		for (from = y; from < HEIGHT; from++)
		{
			const int here = (rows_up[from][0] >> slice) & 1u ? -1
				: (rows->records[from][3] & 31u) == (S32_ROWS_TILEMAP | 16u) && rows->runs[from][0] == 0
					&& rows->runs[from][1] >= mixing->width ? LAYER_PLAIN : LAYER_ALL;

			if (from == y)
				kind = here;
			else if (here != kind)
				break;
		}
		if (kind >= 0)
			end[kind] = put_rows(end[kind], y, from);
	}
	if (end[LAYER_PLAIN] == corners[LAYER_PLAIN] && end[LAYER_ALL] == corners[LAYER_ALL])
		return true;
	glBindFramebuffer(GL_FRAMEBUFFER, gl.framebuffer);
	glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, *texture_at(TEXTURE_LAYERS), 0, slice);
	if (!gl.slices_checked)
	{
		const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

		if (status != GL_FRAMEBUFFER_COMPLETE)
		{
			fprintf(stderr, "gl: the layers cannot be drawn into their texture (0x%04X)\n", status);
			return false;
		}
		gl.slices_checked = true;
	}
	glViewport(0, 0, mixing->width, HEIGHT);
	for (int index = 0; index < LAYER_PROGRAMS; index++)
	{
		const layer_program *const program = &gl.layers[index];

		if (end[index] == corners[index])
			continue;
		glUseProgram(program->number);
		glUniform1i(program->slice, slice);
		glUniform1i(program->right, mixing->width - 1);
		glUniform1i(program->side, mixing->side);
		glVertexAttribPointer(ATTRIBUTE_CORNER, 2, GL_FLOAT, GL_FALSE, 0, corners[index]);
		glDrawArrays(GL_TRIANGLES, 0, (GLsizei)((end[index] - corners[index]) / 2));
	}
	glVertexAttribPointer(ATTRIBUTE_CORNER, 2, GL_FLOAT, GL_FALSE, 0, rectangle_corners);
	return true;
}

/* For each of a slice's words (its banks', 1M each), how many there are from it to the first whose last pen is all
   ones, itself 0 and 255 at the most (a sprite's row takes 63), round the bank as the sprites' addresses go: 4 bits
   a pen in the low byte, 8 in the high; two words a texel */
static void count_row_ends(const uint32_t *words, uint32_t *ends)
{
	enum { BANK = 1 << 20, MOST = 255 };

	for (int first = 0; first < ROM_SLICE; first += BANK)
	{
		const uint32_t *const bank = &words[first];
		uint32_t to_4 = MOST, to_8 = MOST;

		/* (from the bank's first words, which follow its last) */
		for (int index = BANK + MOST - 1; index >= 0; index--)
		{
			const uint32_t word = bank[index & (BANK - 1)];

			to_4 = (word & 0x0f) == 0x0f ? 0 : (to_4 < MOST ? to_4 + 1 : MOST);
			to_8 = (word & 0xff) == 0xff ? 0 : (to_8 < MOST ? to_8 + 1 : MOST);
			if (index >= BANK)
				continue;
			if (index & 1)
				ends[(first + index) / 2] = (to_4 | to_8 << 8) << 16;
			else
				ends[(first + index) / 2] |= to_4 | to_8 << 8;
		}
	}
}

/* The sprite ROM's words up, the first time and when the game's graphics change: ROM_SIDE x ROM_SIDE words a
   slice, four banks of 1M words; then their rows' ends, half a slice for each */
static bool upload_sprite_rom(const s32_mixing *mixing)
{
	const uint32_t banks = mixing->sprite_banks ? mixing->sprite_banks : 1;
	const uint32_t words = banks << 20;
	const int rom_slices = (int)((words + ROM_SLICE - 1) / ROM_SLICE);
	const int slices = rom_slices + (rom_slices + 1) / 2;
	GLint most = 0;
	uint32_t *slice_words;    /* (a slice's words, then their rows' ends) */

	if (gl.sprite_banks == banks && (gl.machine != 0
		|| (gl.sprite_word == mixing->sprite_word && gl.sprite_tiles == mixing->tile_pens)))
		return true;
	glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &most);
	if (!mixing->sprite_word || slices > most || !(slice_words = malloc((size_t)ROM_SLICE * 3 / 2 * sizeof(uint32_t))))
	{
		fprintf(stderr, "gl: the sprite ROM cannot go up (%u banks)\n", (unsigned)banks);
		return false;
	}
	if (!*texture_at(TEXTURE_SPRITE_ROM))
		*texture_at(TEXTURE_SPRITE_ROM) = make_array(UNIT_SPRITE_ROM, GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, ROM_SIDE,
			ROM_SIDE, slices);
	else
	{
		glActiveTexture(GL_TEXTURE0 + UNIT_SPRITE_ROM);
		glBindTexture(GL_TEXTURE_2D_ARRAY, *texture_at(TEXTURE_SPRITE_ROM));
		glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R32UI, ROM_SIDE, ROM_SIDE, slices, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, NULL);
	}
	for (int slice = 0; slice < rom_slices; slice++)
	{
		for (uint32_t index = 0; index < ROM_SLICE; index++)
		{
			const uint32_t place = (uint32_t)slice * ROM_SLICE + index;

			slice_words[index] = place < words ? mixing->sprite_word(place) : 0;
		}
		upload(TEXTURE_SPRITE_ROM, 0, slice, ROM_SIDE, ROM_SIDE, GL_RED_INTEGER, GL_UNSIGNED_INT, 0, slice_words);
		count_row_ends(slice_words, &slice_words[ROM_SLICE]);
		upload(TEXTURE_SPRITE_ROM, (slice & 1) * (ROM_SIDE / 2), rom_slices + slice / 2, ROM_SIDE, ROM_SIDE / 2,
			GL_RED_INTEGER, GL_UNSIGNED_INT, 0, &slice_words[ROM_SLICE]);
	}
	free(slice_words);
	gl.rom_slices = rom_slices;
	gl.sprite_word = mixing->sprite_word;
	gl.sprite_banks = banks;
	gl.sprite_tiles = mixing->tile_pens;
	return true;
}

/* A sprite buffer's three planes (the pixels, the marks, the shadows) the sprites' framebuffer's */
static bool attach_sprite_buffer(int buffer)
{
	glBindFramebuffer(GL_FRAMEBUFFER, gl.sprite_framebuffer);
	glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, *texture_at(TEXTURE_LAYERS), 0, SLICE_SPRITES + buffer);
	glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, *texture_at(TEXTURE_MARKS), 0, buffer);
	glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, *texture_at(TEXTURE_SHADOWS), 0, buffer);
	if (!gl.sprites_checked)
	{
		const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

		if (status != GL_FRAMEBUFFER_COMPLETE)
		{
			fprintf(stderr, "gl: the sprites cannot be drawn into their buffers (0x%04X)\n", status);
			return false;
		}
		gl.sprites_checked = true;
	}
	return true;
}

/* The sprites written down up to the GPU: their words, 32 sprites a row of the texture, and the copies of sprite
   RAM */
static bool upload_sprites(const s32_sprite_ops *ops, size_t sprite_count, size_t ram_count)
{
	const int rows = (int)((sprite_count + SPRITES_ACROSS - 1) / SPRITES_ACROSS);
	const int full_rows = (int)(sprite_count / SPRITES_ACROSS);
	const int left = (int)(sprite_count % SPRITES_ACROSS);
	int *sprite_rows, *ram_slices;

	next_texture(TEXTURE_SPRITES);
	if (ram_count)
		next_texture(TEXTURE_SPRITE_RAM);
	sprite_rows = &own()->sprite_rows[own()->turn[TEXTURE_SPRITES]];
	ram_slices = &own()->ram_slices[own()->turn[TEXTURE_SPRITE_RAM]];
	if (rows > *sprite_rows)
	{
		GLint most = 0;
		int grown = *sprite_rows;

		glGetIntegerv(GL_MAX_TEXTURE_SIZE, &most);
		while (grown < rows)
			grown *= 2;
		if (grown > most)
			grown = most;
		if (rows > grown)
		{
			fprintf(stderr, "gl: %u sprites, more than the GPU's texture can hold\n", (unsigned)sprite_count);
			return false;
		}
		glActiveTexture(GL_TEXTURE0 + UNIT_SPRITES);
		glBindTexture(GL_TEXTURE_2D_ARRAY, *texture_at(TEXTURE_SPRITES));
		glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA32UI, SPRITES_ACROSS * 8, grown, 1, 0, GL_RGBA_INTEGER, GL_UNSIGNED_INT,
			NULL);
		*sprite_rows = grown;
	}
	if (full_rows)
		upload(TEXTURE_SPRITES, 0, 0, SPRITES_ACROSS * 8, full_rows, GL_RGBA_INTEGER, GL_UNSIGNED_INT, 0, ops->sprites);
	if (left)
		upload(TEXTURE_SPRITES, full_rows, 0, left * 8, 1, GL_RGBA_INTEGER, GL_UNSIGNED_INT, 0,
			ops->sprites[(size_t)full_rows * SPRITES_ACROSS]);
	if (ram_count)
	{
		if ((int)ram_count > *ram_slices)
		{
			GLint most = 0;

			glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &most);
			if ((GLint)ram_count > most)
			{
				fprintf(stderr, "gl: %u copies of sprite RAM, more than the GPU's texture can hold\n", (unsigned)ram_count);
				return false;
			}
			glActiveTexture(GL_TEXTURE0 + UNIT_SPRITE_RAM);
			glBindTexture(GL_TEXTURE_2D_ARRAY, *texture_at(TEXTURE_SPRITE_RAM));
			glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R32UI, 256, 128, (GLsizei)ram_count, 0, GL_RED_INTEGER, GL_UNSIGNED_INT,
				NULL);
			*ram_slices = (int)ram_count;
		}
		for (size_t ram = 0; ram < ram_count; ram++)
			upload(TEXTURE_SPRITE_RAM, 0, (int)ram, 256, 128, GL_RED_INTEGER, GL_UNSIGNED_INT, 0, ops->rams[ram]);
	}
	return true;
}

/* A sprite's rectangle as its pixels are drawn (its columns and rows within the inside clip and the buffer), as
   two triangles' corners into 'into'; false when it draws none */
static bool sprite_corners(const uint32_t *sprite, uint32_t number, GLfloat *into)
{
	const bool leftwards = (sprite[S32_SPRITE_FLAGS] & S32_SPRITE_LEFTWARDS) != 0;
	const bool upwards = (sprite[S32_SPRITE_FLAGS] & S32_SPRITE_UPWARDS) != 0;
	const int x = (int)sprite[S32_SPRITE_X], x_end = (int)sprite[S32_SPRITE_X_END];
	const int y = (int)sprite[S32_SPRITE_Y], y_end = (int)sprite[S32_SPRITE_Y_END];
	int left = leftwards ? x_end + 1 : x, right = leftwards ? x : x_end - 1;
	int top = upwards ? y_end + 1 : y, bottom = upwards ? y : y_end - 1;
	const int inside_left = (int)sprite[S32_SPRITE_INSIDE], inside_right = (int)sprite[S32_SPRITE_INSIDE + 1];
	const int inside_top = (int)sprite[S32_SPRITE_INSIDE + 2], inside_bottom = (int)sprite[S32_SPRITE_INSIDE + 3];

	if (left < inside_left)
		left = inside_left;
	if (left < 0)
		left = 0;
	if (right > inside_right)
		right = inside_right;
	if (right > WIDTH - 1)
		right = WIDTH - 1;
	if (top < inside_top)
		top = inside_top;
	if (top < 0)
		top = 0;
	if (bottom > inside_bottom)
		bottom = inside_bottom;
	if (bottom > HEIGHT - 1)
		bottom = HEIGHT - 1;
	if (left > right || top > bottom)
		return false;
	{
		const GLfloat x0 = 2.0f * (GLfloat)left / WIDTH - 1.0f, x1 = 2.0f * (GLfloat)(right + 1) / WIDTH - 1.0f;
		const GLfloat y0 = 2.0f * (GLfloat)top / HEIGHT - 1.0f, y1 = 2.0f * (GLfloat)(bottom + 1) / HEIGHT - 1.0f;
		const GLfloat corners[6][2] = { { x0, y0 }, { x1, y0 }, { x0, y1 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };

		for (int corner = 0; corner < 6; corner++)
		{
			into[corner * 3] = corners[corner][0];
			into[corner * 3 + 1] = corners[corner][1];
			into[corner * 3 + 2] = (GLfloat)number;
		}
	}
	return true;
}

/* Whether a shadow sprite covers its whole rectangle, as a menu's page darkened does: a few words' pens over all of it,
   none of them transparent */
static bool sprite_covers(const uint32_t *sprite, const s32_mixing *mixing, const uint32_t *ram)
{
	const uint32_t flags = sprite[S32_SPRITE_FLAGS];
	const int64_t across = (int64_t)(int32_t)sprite[S32_SPRITE_X_END] - (int32_t)sprite[S32_SPRITE_X];
	const int64_t down = (int64_t)(int32_t)sprite[S32_SPRITE_Y_END] - (int32_t)sprite[S32_SPRITE_Y];
	const uint64_t columns = (uint64_t)(across < 0 ? -across : across), rows = (uint64_t)(down < 0 ? -down : down);
	const uint32_t bits = flags & S32_SPRITE_BITS8 ? 8 : 4, last_pen = 32 / bits - 1;
	const uint32_t transparent = sprite[S32_SPRITE_TRANSPARENT];
	uint64_t last;

	if (!(flags & S32_SPRITE_SHADOW) || !(flags & S32_SPRITE_INDIRECT) || columns == 0 || rows == 0
		|| columns > 0xffff || rows > 0xffff || ((flags & S32_SPRITE_FROM_RAM) && !ram))
		return false;
	last = ((columns - 1) * sprite[S32_SPRITE_X_ZOOM]) >> 16;
	/* (a row of the graphics' alone, of four words at the most, and no end code to look for) */
	if (last > 4 * last_pen || (last > last_pen && sprite[S32_SPRITE_END_PEN] != 0)
		|| ((((rows - 1) * sprite[S32_SPRITE_Y_ZOOM]) >> 16) != 0 && sprite[S32_SPRITE_SOURCE_WIDTH] != 0))
		return false;
	for (uint32_t step = 0; step <= last; step++)
	{
		const uint32_t index = step & last_pen;
		const uint32_t address = sprite[S32_SPRITE_ADDRESS] + step / (last_pen + 1);
		const uint32_t word = flags & S32_SPRITE_FROM_RAM ? ram[address & 0x7fffu]
			: mixing->sprite_word(sprite[S32_SPRITE_BANK] << 20 | (address & 0xfffffu));
		const uint32_t pen = (word >> (32 - (index + 1) * bits)) & ((1u << bits) - 1);
		const uint32_t entry = bits == 8 ? pen >> 4 : pen;
		const uint32_t pixel = ((sprite[S32_SPRITE_TABLE + entry / 2] >> (16 * (entry & 1))) & 0xffffu)
			| (bits == 8 ? pen & 15u : 0);

		if (pen == (index == 0 || index == last_pen ? sprite[S32_SPRITE_END_PEN] : 0) || (pixel & transparent) == transparent)
			return false;
	}
	return true;
}

/* The rectangle at 'corners' (sprite_corners') without the sprite's outside clip, for SPRITE_COVER, which does not look
   at it: up to COVER_PARTS rectangles in its place, as many as it says */
enum { COVER_PARTS = 4 };

static int leave_outside_clip(const uint32_t *sprite, GLfloat *corners)
{
	const int32_t *const outside = (const int32_t *)&sprite[S32_SPRITE_OUTSIDE];    /* left, right, top, bottom */
	const GLfloat x0 = corners[0], y0 = corners[1], x1 = corners[3], y1 = corners[7], number = corners[2];
	GLfloat left = 2.0f * (GLfloat)outside[0] / WIDTH - 1.0f, right = 2.0f * (GLfloat)(outside[1] + 1) / WIDTH - 1.0f;
	GLfloat top = 2.0f * (GLfloat)outside[2] / HEIGHT - 1.0f, bottom = 2.0f * (GLfloat)(outside[3] + 1) / HEIGHT - 1.0f;
	int parts = 0;

	if (outside[0] > outside[1] || outside[2] > outside[3] || left >= x1 || right <= x0 || top >= y1 || bottom <= y0)
		return 1;
	left = left < x0 ? x0 : left;
	right = right > x1 ? x1 : right;
	top = top < y0 ? y0 : top;
	bottom = bottom > y1 ? y1 : bottom;
	{
		const GLfloat around[COVER_PARTS][4] = { { x0, y0, x1, top }, { x0, bottom, x1, y1 }, { x0, top, left, bottom },
			{ right, top, x1, bottom } };

		for (int part = 0; part < COVER_PARTS; part++)
		{
			const GLfloat *const at = around[part];
			const GLfloat six[6][2] = { { at[0], at[1] }, { at[2], at[1] }, { at[0], at[3] }, { at[2], at[1] },
				{ at[2], at[3] }, { at[0], at[3] } };

			if (at[0] >= at[2] || at[1] >= at[3])
				continue;
			for (int corner = 0; corner < 6; corner++)
			{
				corners[(parts * 6 + corner) * 3] = six[corner][0];
				corners[(parts * 6 + corner) * 3 + 1] = six[corner][1];
				corners[(parts * 6 + corner) * 3 + 2] = number;
			}
			parts++;
		}
	}
	return parts;
}

/* What the sprites drawn next write: their pixels (not a shadow's), their marks (where there are any), their shadow.
   The attachments left out are masked, the draw buffers as they were: a GPU that draws by tiles (a Raspberry Pi's, a
   phone's) keeps its tiles, where other draw buffers have it write them all out and read them back (issue 86: a
   menu's page, darkened by a shadow over all the screen, did so twice a frame). Where OpenGL ES cannot mask one
   alone, the draw buffers change */
static void write_kind(int kind)
{
	static const GLenum kinds[SPRITE_KINDS][3] = {
		{ GL_COLOR_ATTACHMENT0, GL_NONE, GL_COLOR_ATTACHMENT2 },    /* without marks */
		{ GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2 },
		{ GL_NONE, GL_NONE, GL_COLOR_ATTACHMENT2 }                  /* shadows */
	};

	if (!gl.colour_mask)
	{
		glDrawBuffers(3, kinds[kind]);
		return;
	}
	for (GLuint number = 0; number < 2; number++)
	{
		const GLboolean written = kinds[kind][number] != GL_NONE;

		gl.colour_mask(number, written, written, written, written);
	}
}

/* The shortest program that draws a sprite of these flags */
static int program_of(uint32_t flags)
{
	switch (flags & (S32_SPRITE_BITS8 | S32_SPRITE_INDIRECT | S32_SPRITE_FROM_RAM))
	{
	case S32_SPRITE_INDIRECT:
		return SPRITE_TABLE_4;
	case 0:
		return SPRITE_DIRECT_4;
	case S32_SPRITE_BITS8 | S32_SPRITE_INDIRECT:
		return SPRITE_TABLE_8;
	default:
		return SPRITE_ALL;
	}
}

/* What the video wrote down for the sprite buffers, done on the GPU in its order: the erases cleared, the lists'
   sprites drawn, a run of them of one kind (with marks or not, shadows) and one program a draw */
static bool draw_sprite_ops(const s32_mixing *mixing)
{
	static const GLenum all[3] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2 };
	const s32_sprite_ops *const ops = gl.sprite_ops();
	size_t sprite_count = 0;
	size_t ram_count = 0;
	bool any_drawn = false;

	if (ops->op_count == 0)
		return true;
	for (size_t index = 0; index < ops->op_count; index++)
		if (ops->ops[index].kind == S32_SPRITES_DRAW)
		{
			const s32_sprite_op *const op = &ops->ops[index];

			if (op->first + op->count > sprite_count)
				sprite_count = op->first + op->count;
			if (op->ram >= 0 && (size_t)op->ram + 1 > ram_count)
				ram_count = (size_t)op->ram + 1;
			any_drawn = any_drawn || op->count > 0;
		}
	if (any_drawn && (!upload_sprite_rom(mixing) || !upload_sprites(ops, sprite_count, ram_count)))
		return false;
	if (sprite_count * COVER_PARTS * 18 > gl.corner_room)
	{
		GLfloat *const grown = realloc(gl.corners, sprite_count * COVER_PARTS * 18 * sizeof(GLfloat));

		if (!grown)
			return false;
		gl.corners = grown;
		gl.corner_room = sprite_count * COVER_PARTS * 18;
	}
	bind_textures();
	glViewport(0, 0, WIDTH, HEIGHT);
	glVertexAttribPointer(ATTRIBUTE_CORNER, 3, GL_FLOAT, GL_FALSE, 0, gl.corners);
	for (size_t index = 0; index < ops->op_count; index++)
	{
		const s32_sprite_op *const op = &ops->ops[index];
		const int buffer = op->screen * 2 + op->buffer;

		if (op->kind == S32_SPRITES_NONE)
			continue;
		if (!attach_sprite_buffer(buffer))
			return false;
		glDrawBuffers(3, all);
		if (op->kind == S32_SPRITES_ERASE)
		{
			const GLuint fill[4] = { op->fill, 0, 0, 0 };
			const GLuint none[4] = { 0, 0, 0, 0 };

			glClearBufferuiv(GL_COLOR, 0, fill);
			glClearBufferuiv(GL_COLOR, 2, none);
			if (op->marks)
			{
				glClearBufferuiv(GL_COLOR, 1, none);
				own()->marked[buffer] = false;
			}
			continue;
		}
		{
			const uint32_t *const ram = op->ram >= 0 ? ops->rams[op->ram] : NULL;
			GLsizei corners = 0;
			GLint run_start = 0;
			int run_kind = -1, run_program = -1;

			for (uint32_t sprite = 0; sprite <= op->count; sprite++)
			{
				GLsizei parts = 1;    /* (its rectangles) */
				const uint32_t *const words = sprite < op->count ? ops->sprites[op->first + sprite] : NULL;
				const uint32_t flags = words ? words[S32_SPRITE_FLAGS] : 0;
				const int kind = !words ? -1 : flags & S32_SPRITE_SHADOW ? KIND_SHADOW
					: flags & S32_SPRITE_MARKS ? KIND_MARKS : KIND_PIXELS;
				int program;

				if (words && !sprite_corners(words, op->first + sprite, &gl.corners[(size_t)corners * 3]))
					continue;
				program = words ? program_of(flags) : -1;
				if (kind == KIND_MARKS && words[S32_SPRITE_EXTRA] != 0)
					own()->marked[buffer] = true;
				if (kind == KIND_SHADOW && sprite_covers(words, mixing, ram))
				{
					program = SPRITE_COVER;
					parts = leave_outside_clip(words, &gl.corners[(size_t)corners * 3]);
				}
				if (kind != run_kind || program != run_program)
				{
					if (run_kind >= 0 && corners > run_start)
					{
						write_kind(run_kind);
						glUseProgram(gl.sprites[run_program].number);
						glUniform1i(gl.sprites[run_program].ram_slice, op->ram >= 0 ? op->ram : 0);
						glUniform1i(gl.sprites[run_program].ends_slice, gl.rom_slices);
						glDrawArrays(GL_TRIANGLES, run_start, corners - run_start);
					}
					run_kind = kind;
					run_program = program;
					run_start = corners;
				}
				corners += 6 * parts;
			}
			if (gl.colour_mask)
				write_kind(KIND_MARKS);    /* (nothing masked: the erases, and what SDL draws) */
		}
	}
	glVertexAttribPointer(ATTRIBUTE_CORNER, 2, GL_FLOAT, GL_FALSE, 0, rectangle_corners);
	gl.sprite_ops_done();
	return true;
}

/* The layers with nothing in any row, a bit each */
static int blank_layers(void)
{
	int blank = 0xffff;

	for (int y = 0; y < HEIGHT; y++)
		blank &= own()->rows[y][0];
	return blank & ((1 << S32_MIX_SPRITES) - 1);
}

/* An entry of a list's as the mixing reads it */
static void put_order(uint16_t *entry, const s32_mix_layer *layer)
{
	entry[0] = layer->palette_base;
	entry[1] = layer->sprite_blend;
	entry[2] = (uint16_t)(layer->blend | (layer->offsets & 3) << 8 | (layer->shift & 3) << 10);
	entry[3] = layer->index;
}

/* The sprite groups' lists of layers up, without the layers with nothing in them, down to the backdrop, which every
   pixel stops at; and which program mixes them. MIX_PLAIN's have the layers but the sprites first, PLAIN_LAYERS of them
   (as the sprites' number, empty always, where there are fewer), then the backdrop's entry and the sprites'; and in the
   ninth how many layers are over the sprites (more than there are where the sprites are in no list) */
static int upload_orders(const s32_mixing *mixing, bool marked)
{
	static uint16_t orders[16][ORDER_WIDTH][4];
	s32_mix_layer lists[16][8];
	int counts[16];
	/* (the faded tilemap may be empty now and not before) */
	const int blank = blank_layers() & ~(mixing->fade_index >= 0 ? 1 << mixing->fade_index : 0);
	const int groups = (mixing->group_mask & 15) + 1;    /* (the others in no pixel, their lists empty) */
	int program = mixing->fade_index >= 0 ? MIX_ALL : marked ? MIX_EXTRA
		: gl.mixers[MIX_PLAIN].number && mixing->sprites_elsewhere ? MIX_PLAIN : MIX_BLEND;

	for (int group = 0; group < groups; group++)
	{
		int layers = 0;    /* (but the sprites and the backdrop) */
		bool ends = false;

		counts[group] = 0;
		for (int k = 0; k < 8 && !ends; k++)
		{
			const s32_mix_layer *const layer = &mixing->orders[group][k];

			ends = layer->index == S32_MIX_BACKDROP;
			if (!ends && (blank >> layer->index) & 1)
				continue;
			lists[group][counts[group]++] = *layer;
			layers += !ends && layer->index != S32_MIX_SPRITES;
			if (program == MIX_PLAIN && layer->blend)
				program = MIX_BLEND;
		}
		if (program == MIX_PLAIN && (layers > PLAIN_LAYERS || !ends))
			program = MIX_BLEND;
	}
	for (int group = 0; group < groups; group++)
	{
		uint32_t list = 0;
		int layers = 0, above = PLAIN_LAYERS + 1;

		for (int k = 0; k < counts[group]; k++)
		{
			const s32_mix_layer *const layer = &lists[group][k];
			int at = k;

			if (program == MIX_PLAIN)
			{
				if (layer->index == S32_MIX_SPRITES)
					above = layers;
				at = layer->index == S32_MIX_SPRITES ? PLAIN_LAYERS + 1
					: layer->index == S32_MIX_BACKDROP ? PLAIN_LAYERS : layers++;
			}
			put_order(orders[group][at], layer);
			if (program != MIX_PLAIN || at < PLAIN_LAYERS)
				list |= (uint32_t)(layer->index & 7) << (3 * at);
		}
		for (; program == MIX_PLAIN && layers < PLAIN_LAYERS; layers++)
			list |= (uint32_t)S32_MIX_SPRITES << (3 * layers);
		orders[group][8][0] = (uint16_t)(list & 0xfff);
		orders[group][8][1] = (uint16_t)(list >> 12);
		orders[group][8][2] = (uint16_t)above;
	}
	next_texture(TEXTURE_ORDERS);
	upload(TEXTURE_ORDERS, 0, mixing->screen, ORDER_WIDTH, 16, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, 0, orders);
	return program;
}

/* What the screen's mixing takes, up to the GPU: the layers once a frame (drawn here, those described), the rest
   each screen's, and which program mixes it; -1 when the layers described cannot be drawn */
static int upload_mixing(const s32_mixing *mixing)
{
	const int screen = mixing->screen;
	const int width = mixing->width;

	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	if (!own()->layers_up || own()->layers_frame != mixing->frame)
	{
		bool described = false;

		for (int index = 0; index < S32_MIX_LAYERS; index++)
		{
			if (index == S32_MIX_BACKDROP)
			{
				for (int y = 0; y < HEIGHT; y++)    /* (a colour a row, whoever draws it) */
					own()->rows[y][1] = mixing->rows[index] ? (uint16_t)mixing->rows[index]->records[y][0]
						: mixing->layers[index][y * WIDTH];
				continue;
			}
			if (index == S32_MIX_SPRITES || !((mixing->drawn >> index) & 1))
				continue;    /* (a layer not drawn is in no list) */
			if (mixing->rows[index])
			{
				described = true;
				continue;
			}
			upload(TEXTURE_LAYERS, 0, index, width, HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT, WIDTH,
				mixing->layers[index]);
			if (mixing->empty[index])
				keep_empty_rows(index, mixing->empty[index]);
		}
		own()->layers_up = false;
		if (described)
		{
			if (!gl.draws_layers || !upload_tiles(mixing))
				return -1;
			next_texture(TEXTURE_VIDEO_RAM);
			next_texture(TEXTURE_RECORDS);
			next_texture(TEXTURE_RUNS);
			upload(TEXTURE_VIDEO_RAM, 0, 0, 256, 256, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 0, mixing->video_ram);
			for (int index = 0; index < S32_MIX_SPRITES; index++)
				if (mixing->rows[index])
					upload_rows(index, mixing->rows[index], mixing);
			bind_textures();
			for (int index = 0; index < S32_MIX_SPRITES; index++)
				if (mixing->rows[index] && !draw_layer(index, mixing->rows[index], mixing))
					return -1;
		}
		own()->layers_up = true;
		own()->layers_frame = mixing->frame;
	}
	next_texture(TEXTURE_PALETTES);
	if (mixing->fade_index >= 0)
	{
		if (mixing->fade_rows)
		{
			next_texture(TEXTURE_RECORDS);
			next_texture(TEXTURE_RUNS);
			upload_rows(SLICE_FADE, mixing->fade_rows, mixing);
			bind_textures();
			if (!draw_layer(SLICE_FADE, mixing->fade_rows, mixing))
				return -1;
		}
		else
		{
			upload(TEXTURE_LAYERS, 0, SLICE_FADE, width, HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT, WIDTH,
				mixing->fade_pixels);
			keep_empty_rows(SLICE_FADE, mixing->fade_empty);
		}
		upload(TEXTURE_PALETTES, 0, PALETTE_FADE, 128, 128, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 0, mixing->fade_palette);
	}
	if (mixing->sprites_elsewhere)
	{
		if (!gl.draws_sprites || !draw_sprite_ops(mixing))
			return -1;
	}
	else
		upload(TEXTURE_LAYERS, 0, SLICE_SPRITES + 2 * screen, width, HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT, WIDTH,
			mixing->layers[S32_MIX_SPRITES]);
	upload(TEXTURE_PALETTES, 0, screen, 128, 128, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 0, mixing->palette);
	if (mixing->extra_marks)
	{
		if (!mixing->sprites_elsewhere)
			upload(TEXTURE_MARKS, 0, 2 * screen, width, HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_BYTE, WIDTH, mixing->extra_marks);
		upload(TEXTURE_PALETTES, 0, PALETTE_EXTRA + screen, 128, 128, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 0,
			mixing->extra_palette);
		next_texture(TEXTURE_EXTRA_SET);
		upload(TEXTURE_EXTRA_SET, 0, screen, 128, 128, GL_RED_INTEGER, GL_UNSIGNED_BYTE, 0, mixing->extra_set);
	}
	next_texture(TEXTURE_EMPTY);
	upload(TEXTURE_EMPTY, 0, 0, HEIGHT, 1, GL_RG_INTEGER, GL_UNSIGNED_SHORT, 0, own()->rows);
	return upload_orders(mixing, mixing->extra_marks
		&& (!mixing->sprites_elsewhere || own()->marked[2 * screen + mixing->sprite_buffer]));
}

void gl_mixer_machine(int machine, const s32_sprite_ops *(*sprite_ops)(void), void (*sprite_ops_done)(void))
{
	gl.machine = machine;
	gl.sprite_ops = sprite_ops;
	gl.sprite_ops_done = sprite_ops_done;
}

bool gl_mixer_draws_layers(void)
{
	return gl.ready && gl.draws_layers;
}

bool gl_mixer_draws_sprites(void)
{
	return gl.ready && gl.draws_sprites;
}

bool gl_mixer_draw(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *place, int first,
	const s32_mixing *mixing)
{
	const mixer_program *mixer;
	int program;
	GLuint number;
	gl_state state;

	if (!gl.ready || !mixing->mixed || mixing->black || place->w <= 0 || place->h != HEIGHT || first < 0
		|| first + place->w > mixing->width)
		return false;
	SDL_FlushRenderer(renderer);
	number = texture_number(texture);
	if (!number)
		return false;
	keep_state(&state);
	make_textures();
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_BLEND);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glVertexAttribPointer(ATTRIBUTE_CORNER, 2, GL_FLOAT, GL_FALSE, 0, rectangle_corners);
	glEnableVertexAttribArray(ATTRIBUTE_CORNER);
	program = upload_mixing(mixing);
	if (program < 0 || !attach(number))
	{
		put_state_back(&state);
		return false;
	}
	bind_textures();
	mixer = &gl.mixers[program];
	glUseProgram(mixer->number);
	glUniform2i(mixer->place, place->x, place->y);
	glUniform1i(mixer->first, first);
	glUniform1i(mixer->screen, mixing->screen);
	glUniform1i(mixer->last_column, mixing->width - 1);
	glUniform2i(mixer->flips, mixing->sprite_flips & 1, (mixing->sprite_flips >> 1) & 1);
	glUniform1i(mixer->group_shift, mixing->group_shift);
	glUniform1i(mixer->group_mask, mixing->group_mask);
	glUniform1i(mixer->shadow_mask, mixing->shadow_mask);
	glUniform1i(mixer->sprite_bits, mixing->sprite_bits);
	glUniform1i(mixer->shadow_pen, mixing->shadow_pen);
	glUniform1i(mixer->blend_factor, mixing->blend_factor);
	glUniform3iv(mixer->offsets, 3, &mixing->offsets[0][0]);
	glUniform3i(mixer->fade, mixing->fade_index, mixing->fade_weight, mixing->fade_parts);
	glUniform1i(mixer->extra_used, mixing->extra_marks != NULL);
	glUniform1i(mixer->sprite_buffer, 2 * mixing->screen + (mixing->sprites_elsewhere ? mixing->sprite_buffer : 0));
	glUniform1i(mixer->shadowed, mixing->sprites_elsewhere);
	glUniform1i(mixer->swap, gl.swap_red_blue);
	glViewport(place->x, place->y, place->w, place->h);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
#ifdef ORUNNERS_PACE_TEST
	{
		/* (main.c's watch_pace checked on a computer: a slow GPU, the frame mixed SLOW_GPU times more from the frame
		   SLOW_GPU_FROM to the frame SLOW_GPU_TO, the same pixels each time) */
		const char *const asked = SDL_getenv("SLOW_GPU"), *const from = SDL_getenv("SLOW_GPU_FROM");
		const char *const to = SDL_getenv("SLOW_GPU_TO");
		const bool slow = asked && (!from || mixing->frame >= SDL_strtoul(from, NULL, 10))
			&& (!to || mixing->frame <= SDL_strtoul(to, NULL, 10));

		for (unsigned long again = slow ? SDL_strtoul(asked, NULL, 10) : 0; again > 0; again--)
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
#endif
	put_state_back(&state);
	return true;
}

bool gl_mixer_read(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *place, uint32_t *pixels, int row)
{
	static uint8_t bytes[WIDTH * HEIGHT * 4];
	GLuint number;
	gl_state state;

	if (!gl.ready || place->w <= 0 || place->h <= 0 || place->w > WIDTH || place->h > HEIGHT)
		return false;
	SDL_FlushRenderer(renderer);
	number = texture_number(texture);
	if (!number)
		return false;
	keep_state(&state);
	if (!attach(number))
	{
		put_state_back(&state);
		return false;
	}
	glPixelStorei(GL_PACK_ROW_LENGTH, 0);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(place->x, place->y, place->w, place->h, GL_RGBA, GL_UNSIGNED_BYTE, bytes);
	put_state_back(&state);
	for (int y = 0; y < place->h; y++)
		for (int x = 0; x < place->w; x++)
		{
			const uint8_t *const at = &bytes[((size_t)y * (size_t)place->w + (size_t)x) * 4];
			const uint32_t red = gl.swap_red_blue ? at[2] : at[0];
			const uint32_t blue = gl.swap_red_blue ? at[0] : at[2];

			pixels[(size_t)y * (size_t)row + (size_t)x] = red << 16 | (uint32_t)at[1] << 8 | blue;
		}
	return true;
}

bool gl_mixer_overlay(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *place, const uint32_t *pixels,
	int row)
{
	static uint32_t up[WIDTH * HEIGHT];    /* (the picture in the texture, 'up_width' pixels a row) */
	static int up_width;
	bool same = place->w == up_width;
	GLuint number;
	gl_state state;

	if (!gl.ready || !gl.overlay_program || place->w <= 0 || place->w > WIDTH || place->h != HEIGHT)
		return false;
	for (int y = 0; y < HEIGHT && same; y++)
		same = memcmp(&up[y * place->w], &pixels[(size_t)y * (size_t)row], (size_t)place->w * sizeof(*up)) == 0;
	SDL_FlushRenderer(renderer);
	number = texture_number(texture);
	if (!number)
		return false;
	keep_state(&state);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_BLEND);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glVertexAttribPointer(ATTRIBUTE_CORNER, 2, GL_FLOAT, GL_FALSE, 0, rectangle_corners);
	glEnableVertexAttribArray(ATTRIBUTE_CORNER);
	if (!attach(number))
	{
		put_state_back(&state);
		return false;
	}
	glActiveTexture(GL_TEXTURE0 + UNIT_OVERLAY);
	glBindTexture(GL_TEXTURE_2D_ARRAY, *texture_at(TEXTURE_OVERLAY));
	if (!same)
	{
		/* (up again only when it changed: a page of CONTROLS stays the same for many frames) */
		for (int y = 0; y < HEIGHT; y++)
			memcpy(&up[y * place->w], &pixels[(size_t)y * (size_t)row], (size_t)place->w * sizeof(*up));
		up_width = place->w;
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, place->w, HEIGHT, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, up);
	}
	glUseProgram(gl.overlay_program);
	glUniform2i(gl.overlay_place, place->x, place->y);
	glUniform1i(gl.overlay_swap, gl.swap_red_blue);
	glViewport(place->x, place->y, place->w, place->h);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	put_state_back(&state);
	return true;
}
