// An EFB copy whose texels a texture reads as indices into a palette (a C4, C8 or C14X2 texture
// at the copy's address): each texel's bytes as the copy's format writes them to memory, taken
// from the picture copy.frag made of it, and the palette's colour for that number. The renderer
// draws it over a texture of its own (renderer.cpp's compose), which the draws then filter, as the
// console filters the palette's colours and not the indices.
#version 450
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 ocol0;
layout(set = 0, binding = 0) uniform sampler2D copied;   // sampled nearest
layout(set = 0, binding = 1) uniform sampler2D palette;  // RGBA8, rows of 256 entries
layout(constant_id = 0) const uint FORMAT = 1u;          // the copy's (copy.frag's), without the intensity flag

void main() {
    uvec4 v = uvec4(roundEven(texture(copied, uv) * 255.0));
    uint i;
    switch (FORMAT) {
    case 0u: i = v.r >> 4u; break;                                                  // R4: C4's four bits
    case 2u: i = (v.a & 0xF0u) | (v.r >> 4u); break;                                // RA4: alpha above
    case 3u: case 11u: case 12u: i = (v.a << 8u) | v.r; break;                      // RA8, RG8, GB8: the byte kept as alpha first
    case 4u: i = ((v.r >> 3u) << 11u) | ((v.g >> 2u) << 5u) | (v.b >> 3u); break;   // RGB565
    case 5u:                                                                        // RGB5A3
        if (v.a >= 224u) i = 0x8000u | ((v.r >> 3u) << 10u) | ((v.g >> 3u) << 5u) | (v.b >> 3u);
        else i = ((v.a >> 5u) << 12u) | ((v.r >> 4u) << 8u) | ((v.g >> 4u) << 4u) | (v.b >> 4u);
        break;
    default: i = v.r; break;                                                        // one byte
    }
    i &= 0x3FFFu;  // (C14X2's top two bits aren't the index's; no narrower format reaches them)
    ocol0 = texelFetch(palette, ivec2(int(i & 255u), int(i >> 8u)), 0);
}
