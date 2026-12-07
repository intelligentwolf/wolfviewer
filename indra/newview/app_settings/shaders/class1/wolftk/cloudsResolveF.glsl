/**
 * Translated for WolfViewer (IntelligentWolf Ltd, 2026-10-12) from three-geospatial
 * (github.com/takram-design-engineering/three-geospatial, commit b012ad06d858fc035d88aacfd73f092f93c994e4),
 * packages/clouds/src/shaders/cloudsResolve.frag.
 *
 * The MIT License (MIT)
 *
 * Copyright (c) 2024 Shota Matsuda
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

// The `#pragma unroll_loop_start/end` loops of the source are written out unrolled here, exactly as
// three-geospatial packages/core/src/unrollLoops.ts:6-23 (loopReplacer, unrollLoops) expands them before compilation.

precision highp float;
precision highp sampler2DArray;

#wolf_include "wolftk/coreTurbo.glsl"   // takram: #include "core/turbo" (line 4)
#wolf_include "wolftk/catmullRomSampling.glsl"   // takram: #include "catmullRomSampling" (line 5)
#wolf_include "wolftk/varianceClipping.glsl"   // takram: #include "varianceClipping" (line 6)

uniform sampler2D colorBuffer;
uniform sampler2D depthVelocityBuffer;
uniform sampler2D colorHistoryBuffer;

#ifdef SHADOW_LENGTH
uniform sampler2D shadowLengthBuffer;
uniform sampler2D shadowLengthHistoryBuffer;
#endif // SHADOW_LENGTH

uniform vec2 texelSize;
uniform int frame;
uniform float varianceGamma;
uniform float temporalAlpha;
uniform vec2 jitterOffset;

// [WolfViewer 2026-10-16] THE WHITE BORDER ROUND OBJECTS (Paul: "sometimes we see like a white border round objects but i
// think it might be clouds"; the trails round objects of round 13, 2026-10-13, are the same fault). The clouds are marched
// at 1/4 x 1/4 of the pixels and temporalUpscale below rebuilds the full frame: each pixel takes a new value one frame in
// 16 (its Bayer slot) and otherwise its reprojected history, clipped against the 5-tap neighbourhood of the low-res frame
// (cloudsResolve.frag:63-118, varianceClipping gamma 2). That neighbourhood is +-1 low-res texel = +-4 screen pixels, so
// at a silhouette it holds both the bright cloud/sky texels and the object's dark ones; a pixel an object now covers (the
// object or the camera moved, an avatar sways) keeps the white it showed as sky, and the bilinear history fetch smears it
// one more pixel in each frame of motion, until its own slot comes round 16 frames later. Over an object the clouds'
// overlay should be ~0 (the march stops at the scene, cloudsF.glsl getRayDistanceToScene), so the leak is a white rim.
// takram has no depth test here (stock Firestorm has no volumetric clouds: its 2D layer is drawn in the sky before the scene).
//
// The fix: which surface a pixel shows is known exactly from the full-resolution depth, and which surface each low-res
// texel's ray stopped at this frame is in depthVelocity.a (cloudsF.glsl: the scene's view depth as a negative number, or
// >= 0 over the sky). Where the 3 x 3 low-res neighbourhood shows only this pixel's surface, takram's resolve runs
// unchanged. Where it straddles an edge, the clip box and the reprojection velocity come from the texels of this pixel's
// own surface only, so the other surface's colour can neither be kept from the history nor pulled in by the clip.
// (Round 13's attempt, switched off the same day, dropped the history outright wherever the pixel's own texel disagreed,
// and its last form classed the sky by its own rule - anything past 0.95 x far - where the clouds pass calls only depth
// >= 1 - 1e-7 the sky, so pixels the two classed differently lost their history every frame and the clouds re-formed
// (Paul: "the clouds are STILL running very very fast"). Here the history is never dropped, only clipped, and both sides
// use the clouds pass's own test, cloudsF.glsl getRayDistanceToScene.)
uniform sampler2D depthBuffer;
uniform float cameraNear;
uniform float cameraFar;
#wolf_include "wolftk/coreDepth.glsl"
// the view depth of the surface a full-resolution pixel shows, 0 = the sky (the clouds pass's test and depth read: DEPTH_PACKING
// 3200 = .r, no log depth)
float wolfSceneDepth(const ivec2 coord) {
  ivec2 size = textureSize(depthBuffer, 0);
  float depth = texelFetch(depthBuffer, clamp(coord, ivec2(0), size - ivec2(1)), 0).r;
  if (depth >= 1.0) return 0.0;   // unwritten sky is exact 1.0 (consistent with compositeF / hazeF)
  return linearizeDepth(reverseLogDepth(depth, cameraNear, cameraFar), cameraNear, cameraFar);
}
// the view depth of the surface a low-res texel's ray stopped at this frame, 0 = the sky (cloudsF.glsl outputDepthVelocity.a)
float wolfTexelDepth(const vec4 depthVelocity) {
  return max(-depthVelocity.a, 0.0);
}
bool wolfSameSurface(const float a, const float b) {
  // both the sky, or both a surface within a factor of 2 of each other's view depth: an avatar against the wall or ground
  // just behind it is one surface here (the clouds' overlay over both is the same, ~0); an object against far land is not
  if (a <= 0.0 || b <= 0.0) return (a <= 0.0) == (b <= 0.0);
  return max(a, b) <= 2.0 * min(a, b);
}

// [WolfViewer 2026-11-11] THE GHOST OF A BUILDING IN THE NIGHT SKY (Paul, W104 test build, WT Atlantic 131: "look at this
// building when i move there is a shadowing behind it" - a larger, offset, dotted outline of a cottage in the sky behind it;
// reproduced there on W103 and W104, Vulkan and OpenGL: runs g1-g3 of ~/.cache/ghost). A pixel that showed the building in
// the last frame and shows the sky in this one (the camera pulled back, or moved sideways) is in the middle of the sky as
// far as the edge rule above can tell: all 9 of its low-res texels saw the sky, so takram's resolve runs as it is. Its
// velocity is the cloud front's (kilometres away: next to none for a camera that moves a few metres), so its history is
// what this place on the screen held - the building's overlay: no cloud, colour ~0, alpha ~0. takram's clip does not
// remove that at night: clipAABB (varianceClipping.glsl) tests the colour only and, where the history's colour is inside
// the neighbourhood's box, returns the history whole, alpha included; a night cloud's colour is ~0 as well, so the
// building's alpha 0 stays and the pixel shows the stars through a cloud. It is then replaced a quarter at a time
// (WOLF_SLOT_ALPHA) when its own Bayer slot comes round, one frame in 16 - the dot pattern, and 2-3 seconds to fade
// (measured, run g1). By day the cloud's colour is far from 0, the clip pulls the history in and the ghost is faint.
//
// The fix is the standard disocclusion test of temporal reprojection: history is only valid where it belonged to the
// surface the pixel shows now. The resolve writes, beside the colour, the view depth of the surface each pixel showed
// (0 = the sky: wolfSceneDepth, the same test and the same depth read as everything above); the next frame reads it at the
// place the history comes from and, where that was another surface (wolfSameSurface, the edge rule's own test), treats the
// history as it already treats history from off the screen: dropped, the pixel takes this frame's value. Every other pixel
// - all of a still picture, and all of the sky that was sky - resolves exactly as before.
uniform sampler2D surfaceHistoryBuffer;
// whether the history at prevUv belonged, in any part that shows, to another surface than the one this pixel shows (view
// depth sceneDepth, 0 = sky). The history is fetched bilinearly (texture(colorHistoryBuffer, prevUv)), so it is a blend of up
// to 4 pixels: each of them that has a share of at least WOLF_HISTORY_SHARE is tested. At rest prevUv is this very pixel's
// centre and the other 3 have no share, so a pixel on a silhouette never loses its history to its neighbour's surface; in
// motion a neighbour of the other surface with a real share would leave a thin line of the ghost along every outline the
// building had on the way (run g4: the first form of this test, nearest pixel only, left those lines).
// WOLF_HISTORY_SHARE is a design value: 2% of a building's alpha 0 in a cloud is far below what shows.
const float WOLF_HISTORY_SHARE = 0.02;
bool wolfHistoryOtherSurface(const vec2 prevUv, const float sceneDepth) {
  ivec2 size = textureSize(surfaceHistoryBuffer, 0);
  vec2 texel = prevUv * vec2(size) - 0.5;   // bilinear filtering: the 4 pixels round prevUv and their shares
  ivec2 base = ivec2(floor(texel));
  vec2 f = texel - floor(texel);
  for (int i = 0; i < 4; ++i) {
    ivec2 o = ivec2(i & 1, i >> 1);
    float share = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
    if (share < WOLF_HISTORY_SHARE) continue;
    float historyDepth = texelFetch(surfaceHistoryBuffer, clamp(base + o, ivec2(0), size - ivec2(1)), 0).r;
    if (!wolfSameSurface(historyDepth, sceneDepth)) return true;
  }
  return false;
}

in vec2 vUv;

layout(location = 0) out vec4 outputColor;
#ifdef SHADOW_LENGTH
layout(location = 1) out float outputShadowLength;
#endif // SHADOW_LENGTH
// [WolfViewer 2026-11-11] the surface this pixel shows, for the next frame's wolfHistoryOtherSurface: the attachment after
// the last of takram's (wolftkclouds.cpp, the resolve's atts)
#ifdef SHADOW_LENGTH
layout(location = 2) out float outputSurfaceDepth;
#else // SHADOW_LENGTH
layout(location = 1) out float outputSurfaceDepth;
#endif // SHADOW_LENGTH

// Source: three-geospatial packages/clouds/src/shaders/cloudsResolve.frag:30-40 neighborOffsets
const ivec2 neighborOffsets[9] = ivec2[9](
  ivec2(-1, -1),
  ivec2(-1, 0),
  ivec2(-1, 1),
  ivec2(0, -1),
  ivec2(0, 0),
  ivec2(0, 1),
  ivec2(1, -1),
  ivec2(1, 0),
  ivec2(1, 1)
);

// Source: three-geospatial packages/clouds/src/shaders/cloudsResolve.frag:42-47 bayerIndices
const ivec4[4] bayerIndices = ivec4[4](
  ivec4(0, 12, 3, 15),
  ivec4(8, 4, 11, 7),
  ivec4(2, 14, 1, 13),
  ivec4(10, 6, 9, 5)
);

// Source: three-geospatial packages/clouds/src/shaders/cloudsResolve.frag:49-61 getClosestFragment
vec4 getClosestFragment(const ivec2 coord) {
  vec4 result = vec4(1e7, 0.0, 0.0, 0.0);
  vec4 neighbor;
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[0]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[1]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[2]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[3]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[4]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[5]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[6]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[7]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
    neighbor = texelFetchOffset(depthVelocityBuffer, coord, 0, neighborOffsets[8]);
    if (neighbor.r < result.r) {
      result = neighbor;
    }
  
  return result;
}

vec4 wolfHdrToPerceptual(const vec4 c) {
  vec3 rgb = max(c.rgb, vec3(0.0));
  float w = 1.0 / (1.0 + max(rgb.r, max(rgb.g, rgb.b)));
  return vec4(rgb * w, clamp(c.a, 0.0, 1.0));
}

vec4 wolfPerceptualToHdr(const vec4 p) {
  vec3 rgb = max(p.rgb, vec3(0.0));
  float m = min(max(rgb.r, max(rgb.g, rgb.b)), 0.9999);
  return vec4(rgb / (1.0 - m), clamp(p.a, 0.0, 1.0));
}

vec4 wolfPerceptualClip3x3(const ivec2 lowResCoord, const ivec2 lowResMax, const vec4 historyP, const float gamma) {
  vec4 m1 = vec4(0.0);
  vec4 m2 = vec4(0.0);
  for (int i = 0; i < 9; ++i) {
    ivec2 c = clamp(lowResCoord + neighborOffsets[i], ivec2(0), lowResMax);
    vec4 p = wolfHdrToPerceptual(texelFetch(colorBuffer, c, 0));
    m1 += p;
    m2 += p * p;
  }
  vec4 meanP = m1 * (1.0 / 9.0);
  vec4 dev = sqrt(max(m2 * (1.0 / 9.0) - meanP * meanP, vec4(0.0))) * gamma;
  return clipAABB(meanP, historyP, meanP - dev, meanP + dev);
}

// Source: three-geospatial packages/clouds/src/shaders/cloudsResolve.frag:63-118 temporalUpscale
// [WolfViewer 2026-10-16] with the depth-aware neighbourhood at edges (the note above wolfSceneDepth)
void temporalUpscale(
  const ivec2 coord,
  const ivec2 lowResCoord,
  const bool currentFrame,
  out vec4 outputColor,
  out float outputShadowLength
) {
  vec4 currentColor = texelFetch(colorBuffer, lowResCoord, 0);
  #ifdef SHADOW_LENGTH
  vec4 currentShadowLength = vec4(texelFetch(shadowLengthBuffer, lowResCoord, 0).rgb, 1.0);
  #endif // SHADOW_LENGTH


  // [WolfViewer 2026-10-16] which of the 3 x 3 texels saw this pixel's surface; the closest fragment (getClosestFragment,
  // takram's smallest front depth) over all of them and over those alone. The fetches are clamped to the low-res frame where
  // getClosestFragment's texelFetchOffset ran off it on the outermost ring (undefined there; most drivers return 0)
  float sceneDepth = wolfSceneDepth(coord);
  ivec2 lowResMax = textureSize(depthVelocityBuffer, 0) - ivec2(1);
  vec4 closestAll = vec4(1e7, 0.0, 0.0, 0.0);
  vec4 closestSame = vec4(1e7, 0.0, 0.0, 0.0);
  int sameMask = 0;
  int sameCount = 0;
  for (int i = 0; i < 9; ++i) {
    vec4 neighbor = texelFetch(depthVelocityBuffer, clamp(lowResCoord + neighborOffsets[i], ivec2(0), lowResMax), 0);
    if (neighbor.r < closestAll.r) {
      closestAll = neighbor;
    }
    if (wolfSameSurface(wolfTexelDepth(neighbor), sceneDepth)) {
      sameMask |= 1 << i;
      ++sameCount;
      if (neighbor.r < closestSame.r) {
        closestSame = neighbor;
      }
    }
  }
  // [WolfViewer 2026-10-16] THIN FEATURES: a surface thinner than the 4-pixel texels that no texel landed on this frame (a
  // mast, rigging, a thin prim frame) has nothing of its own here - all 9 texels saw the sky or a far surface behind it.
  // takram's resolve then gives it that other surface's clouds and haze (the overlay carries the EEP haze too, cloudsF.glsl
  // wolfLLHaze), which paints sky-bright cloud over the mast in dashes, changing every frame as the Bayer slots come round.
  // Paul 10-16: "the masts are flickering" (ship masts cut into dashes against the sky); Elisa Porter 10-15: thin prims
  // "look glitched ... only on shared environment" (bright lines along stage frames). A NEAR surface has no cloud in front
  // of it and next to no haze, so it gets no overlay at all. Within WOLF_THIN_NEAR_M (a design value: at 256 m the
  // EEP/physical haze in front of an object is a few per cent, against the full sky value takram would give it); beyond
  // that takram's resolve keeps running, so far thin objects still fade into the haze. The pixel's own Bayer slot (the
  // currentFrame branch above) still takes its texel as it is, since that frame's ray went through this very pixel.
  const float WOLF_THIN_NEAR_M = 256.0;
  // [WolfViewer 2026-10-26] THE PIXEL'S OWN BAYER SLOT, moved here from the top (takram's branch: "Use the texel just rendered without
  // any accumulation"). This frame the texel's ray went through this very pixel (the jitter, CloudsMaterial temporalJitter, puts
  // it on the pixel whose slot this is), so it saw this pixel's own surface. takram's resolve takes that ONE sample whole and then
  // holds it (clipped) for the next 15 frames, so every pixel shows a single jittered march - its noise is never averaged. With
  // takram's spatio-temporal blue noise that noise is meant to be invisible; ours is interleaved gradient noise (cloudsCommon.glsl
  // getSTBN: STBN's licence excludes this product), whose diagonal pattern and speckle Paul saw on every cloud (Wolf Territories
  // Home and ICELAND 10-26: "grainy"). So where the whole 3 x 3 neighbourhood is this pixel's surface and the history reprojects
  // onto the screen, the new sample is blended into the clipped history: exponential accumulation within a neighbourhood clip
  // box, the standard temporal supersampling (Karis 2014, "High Quality Temporal Supersampling", SIGGRAPH Advances in Real-Time
  // Rendering), with WOLF_SLOT_ALPHA the new sample's share: the noise's variance falls to alpha / (2 - alpha) = 1/7 (its
  // deviation to 0.38), and a change reaches 1 - 1/e in 1 / alpha = 4 samples, 64 frames - the clip box (this frame's
  // neighbourhood, gamma 2) still bounds any lag. At an edge, on a thin near feature and off-screen history the sample is taken
  // whole, as before (the edge and mast rules below). A design value, not a measurement.
  const float WOLF_SLOT_ALPHA = 0.16;
  vec4 centerDV = texelFetch(depthVelocityBuffer, lowResCoord, 0);
  bool centerSame = wolfSameSurface(wolfTexelDepth(centerDV), sceneDepth);
  if (currentFrame && centerSame) {
    vec2 slotPrevUv = vUv - centerDV.gb;
    bool slotHistory = sameCount == 9 && slotPrevUv.x >= 0.0 && slotPrevUv.x <= 1.0 && slotPrevUv.y >= 0.0 && slotPrevUv.y <= 1.0;
    // [WolfViewer 2026-11-11] nor is history of another surface blended in (the ghost, the note above wolfHistoryOtherSurface)
    slotHistory = slotHistory && !wolfHistoryOtherSurface(slotPrevUv, sceneDepth);
    if (slotHistory) {
      vec4 curP = wolfHdrToPerceptual(currentColor);
      vec4 histP = wolfHdrToPerceptual(texture(colorHistoryBuffer, slotPrevUv));
      vec4 clippedP = wolfPerceptualClip3x3(lowResCoord, lowResMax, histP, varianceGamma);
      outputColor = wolfPerceptualToHdr(mix(clippedP, curP, WOLF_SLOT_ALPHA));
    } else {
      outputColor = currentColor;
    }
    #ifdef SHADOW_LENGTH
    outputShadowLength = currentShadowLength.r;
    #endif // SHADOW_LENGTH
    return;
  }
  if (sameCount == 0 && sceneDepth > 0.0 && sceneDepth < WOLF_THIN_NEAR_M) {
    outputColor = vec4(0.0);
    #ifdef SHADOW_LENGTH
    outputShadowLength = 0.0;
    #endif // SHADOW_LENGTH
    return;
  }
  if (sameCount == 0 && sceneDepth <= 0.0) {
    // Full-res sky pixel peeking through fine foliage / stippled alpha-mask prims where all 9 low-res rays hit the foreground surface:
    // preserve valid sky history rather than clipping to the foreground surface's zero cloud overlay.
    if (!wolfHistoryOtherSurface(vUv, 0.0)) {
      outputColor = texture(colorHistoryBuffer, vUv);
      #ifdef SHADOW_LENGTH
      outputShadowLength = texture(shadowLengthHistoryBuffer, vUv).r;
      #endif // SHADOW_LENGTH
      return;
    }
  }

  // an edge: some texels saw this pixel's surface and some another. With none (a far feature thinner than the 4-pixel
  // texels that no texel landed on this frame) there is nothing of this surface to clip to, and takram's resolve runs as it is.
  bool edge = sameCount > 0 && sameCount < 9;

  // the clip box of this pixel's surface at an edge: the mean and deviation of its own texels (varianceClipping's moments,
  // texelFetch'd as cloudsResolve.frag's getClosestFragment fetches); its mean is also this surface's current value, the
  // nearest-surface upsample used where takram uses the pixel's own texel
  vec4 sameMean = wolfHdrToPerceptual(currentColor);
  vec4 sameMin = sameMean;
  vec4 sameMax = sameMean;
  #ifdef SHADOW_LENGTH
  vec4 sameShadowMean = currentShadowLength;
  vec4 sameShadowMin = currentShadowLength;
  vec4 sameShadowMax = currentShadowLength;
  #endif // SHADOW_LENGTH
  if (edge) {
    vec4 moment1 = vec4(0.0);
    vec4 moment2 = vec4(0.0);
    #ifdef SHADOW_LENGTH
    vec4 shadowMoment1 = vec4(0.0);
    vec4 shadowMoment2 = vec4(0.0);
    #endif // SHADOW_LENGTH
    for (int i = 0; i < 9; ++i) {
      if ((sameMask & (1 << i)) != 0) {
        ivec2 c = clamp(lowResCoord + neighborOffsets[i], ivec2(0), lowResMax);
        vec4 neighbor = wolfHdrToPerceptual(texelFetch(colorBuffer, c, 0));
        moment1 += neighbor;
        moment2 += neighbor * neighbor;
        #ifdef SHADOW_LENGTH
        vec4 shadowNeighbor = vec4(texelFetch(shadowLengthBuffer, c, 0).rgb, 1.0);
        shadowMoment1 += shadowNeighbor;
        shadowMoment2 += shadowNeighbor * shadowNeighbor;
        #endif // SHADOW_LENGTH
      }
    }
    // Source: three-geospatial packages/clouds/src/shaders/varianceClipping.glsl:42-68 varianceClipping (the box from the moments)
    float N = float(sameCount);
    sameMean = moment1 / N;
    vec4 deviation = sqrt(max(moment2 / N - sameMean * sameMean, 0.0)) * varianceGamma;
    sameMin = sameMean - deviation;
    sameMax = sameMean + deviation;
    #ifdef SHADOW_LENGTH
    sameShadowMean = shadowMoment1 / N;
    vec4 shadowDeviation = sqrt(max(shadowMoment2 / N - sameShadowMean * sameShadowMean, 0.0)) * varianceGamma;
    sameShadowMin = sameShadowMean - shadowDeviation;
    sameShadowMax = sameShadowMean + shadowDeviation;
    #endif // SHADOW_LENGTH
  }

  vec4 depthVelocity = edge ? closestSame : closestAll;
  vec2 velocity = depthVelocity.gb;
  vec2 prevUv = vUv - velocity;
  // [WolfViewer 2026-11-11] history that belonged to another surface is rejected as history from off the screen is (the
  // ghost, the note above wolfHistoryOtherSurface)
  if (prevUv.x < 0.0 || prevUv.x > 1.0 || prevUv.y < 0.0 || prevUv.y > 1.0 || wolfHistoryOtherSurface(prevUv, sceneDepth)) {
    outputColor = edge ? wolfPerceptualToHdr(sameMean) : currentColor;
    #ifdef SHADOW_LENGTH
    outputShadowLength = edge ? sameShadowMean.r : currentShadowLength.r;
    #endif // SHADOW_LENGTH
    return; // Rejection
  }

  // Variance clipping with a large variance gamma seems to work fine for
  // upsampling. This increases ghosting, of course, but it's hard to notice on
  // clouds.
  // vec4 historyColor = textureCatmullRom(colorHistoryBuffer, prevUv);
  vec4 historyColor = texture(colorHistoryBuffer, prevUv);
  if (edge) {
    // Source: varianceClipping.glsl:42-68 (its last line, with this surface's box)
    vec4 historyP = wolfHdrToPerceptual(historyColor);
    outputColor = wolfPerceptualToHdr(clipAABB(clamp(sameMean, sameMin, sameMax), historyP, sameMin, sameMax));
  } else if (sameCount == 9) {
    vec4 historyP = wolfHdrToPerceptual(historyColor);
    outputColor = wolfPerceptualToHdr(wolfPerceptualClip3x3(lowResCoord, lowResMax, historyP, varianceGamma * 1.35));
  } else {
    vec4 histP = wolfHdrToPerceptual(historyColor);
    outputColor = wolfPerceptualToHdr(wolfPerceptualClip3x3(lowResCoord, lowResMax, histP, varianceGamma));
  }

  #ifdef SHADOW_LENGTH
  // Sampling the shadow length history using scene depth doesn't make much
  // sense, but it's too hard to derive it properly. At least this approach
  // resolves the edges of scene objects.
  // vec4 historyShadowLength = vec4(textureCatmullRom(shadowLengthHistoryBuffer, prevUv).rgb, 1.0);
  vec4 historyShadowLength = vec4(texture(shadowLengthHistoryBuffer, prevUv).rgb, 1.0);
  vec4 clippedShadowLength;
  if (edge) {
    clippedShadowLength = clipAABB(clamp(sameShadowMean, sameShadowMin, sameShadowMax), historyShadowLength, sameShadowMin, sameShadowMax);
  } else {
    clippedShadowLength = varianceClipping(
      shadowLengthBuffer,
      vUv,
      currentShadowLength,
      historyShadowLength,
      varianceGamma
    );
  }
  outputShadowLength = clippedShadowLength.r;
  #endif // SHADOW_LENGTH
}

// Source: three-geospatial packages/clouds/src/shaders/cloudsResolve.frag:120-152 temporalAntialiasing
void temporalAntialiasing(const ivec2 coord, out vec4 outputColor, out float outputShadowLength) {
  vec4 currentColor = texelFetch(colorBuffer, coord, 0);
  #ifdef SHADOW_LENGTH
  vec4 currentShadowLength = vec4(texelFetch(shadowLengthBuffer, coord, 0).rgb, 1.0);
  #endif // SHADOW_LENGTH

  vec4 depthVelocity = getClosestFragment(coord);
  vec2 velocity = depthVelocity.gb;

  vec2 prevUv = vUv - velocity;
  if (prevUv.x < 0.0 || prevUv.x > 1.0 || prevUv.y < 0.0 || prevUv.y > 1.0) {
    outputColor = currentColor;
    #ifdef SHADOW_LENGTH
    outputShadowLength = currentShadowLength.r;
    #endif // SHADOW_LENGTH
    return; // Rejection
  }

  vec4 historyColor = texture(colorHistoryBuffer, prevUv);
  vec4 curP = wolfHdrToPerceptual(currentColor);
  vec4 histP = wolfHdrToPerceptual(historyColor);
  ivec2 maxCoord = textureSize(colorBuffer, 0) - ivec2(1);
  vec4 m1 = curP;
  vec4 m2 = curP * curP;
  for (int i = 0; i < VARIANCE_OFFSET_COUNT; ++i) {
    vec4 nb = wolfHdrToPerceptual(texelFetch(colorBuffer, clamp(coord + varianceOffsets[i], ivec2(0), maxCoord), 0));
    m1 += nb;
    m2 += nb * nb;
  }
  vec4 meanP = m1 / float(VARIANCE_OFFSET_COUNT + 1);
  vec4 devP = sqrt(max(m2 / float(VARIANCE_OFFSET_COUNT + 1) - meanP * meanP, vec4(0.0)));
  vec4 clippedP = clipAABB(meanP, histP, meanP - devP, meanP + devP);
  outputColor = wolfPerceptualToHdr(mix(clippedP, curP, temporalAlpha));

  #ifdef SHADOW_LENGTH
  vec4 historyShadowLength = vec4(texture(shadowLengthHistoryBuffer, prevUv).rgb, 1.0);
  vec4 clippedShadowLength = varianceClipping(
    shadowLengthBuffer,
    coord,
    currentShadowLength,
    historyShadowLength
  );
  outputShadowLength = mix(clippedShadowLength.r, currentShadowLength.r, temporalAlpha);
  #endif // SHADOW_LENGTH
}

// [WolfViewer 2026-10-21] Maximus Lear (AMD Radeon RX 7800 XT, driver 26.10.1, High 5/7): the Wolf sky's dome went black
// a moment after login and the clouds had black blotches - skyF.glsl turns a NaN / inf sky colour into black, so the dome's
// inputs were not finite on his GPU. A NaN written here would be read by every later pass (the LUTs by every sky pixel, the
// clouds' history by the next frame), so nothing that is not finite leaves this pass. Finite values are unchanged.
// [WolfViewer 2026-11-01 ticket 436] isnan()/isinf() are not a reliable test: GLSL 4.60 s8.3 "isnan ... Always returns
// false if NaNs are not implemented" and s4.7.1 "NaNs are not required to be generated". The IEEE 754 bits are: an
// exponent of all ones (0x7F800000) is an infinity or a NaN, whatever the compiler assumes about NaNs.
#if __VERSION__ >= 330
vec4 wolfFiniteOrZero(vec4 v) { return mix(v, vec4(0.0), equal(floatBitsToUint(v) & uvec4(0x7F800000u), uvec4(0x7F800000u))); }
vec3 wolfFiniteOrZero(vec3 v) { return mix(v, vec3(0.0), equal(floatBitsToUint(v) & uvec3(0x7F800000u), uvec3(0x7F800000u))); }
#else
vec4 wolfFiniteOrZero(vec4 v) { return mix(v, vec4(0.0), greaterThan(vec4(isnan(v)) + vec4(isinf(v)), vec4(0.0))); }
vec3 wolfFiniteOrZero(vec3 v) { return mix(v, vec3(0.0), greaterThan(vec3(isnan(v)) + vec3(isinf(v)), vec3(0.0))); }
#endif

// Source: three-geospatial packages/clouds/src/shaders/cloudsResolve.frag:154-177 main
void main() {
  ivec2 coord = ivec2(gl_FragCoord.xy);

  #if !defined(SHADOW_LENGTH)
  float outputShadowLength;
  #endif // !defined(SHADOW_LENGTH)

  #ifdef TEMPORAL_UPSCALE
  ivec2 lowResCoord = coord / 4;
  int bayerValue = bayerIndices[coord.x % 4][coord.y % 4];
  bool currentFrame = bayerValue == frame % 16;
  temporalUpscale(coord, lowResCoord, currentFrame, outputColor, outputShadowLength);
  #else // TEMPORAL_UPSCALE
  temporalAntialiasing(coord, outputColor, outputShadowLength);
  #endif // TEMPORAL_UPSCALE
  // [WolfViewer 2026-11-11] finite and 0..cameraFar by construction; fp16 holds 65504 (as the colour below): a far clip
  // beyond that would store +inf, which wolfSameSurface never matches - those pixels would lose their history every frame
  outputSurfaceDepth = min(wolfSceneDepth(coord), 65504.0);
  // [WolfViewer 2026-10-21] this pass's output is next frame's history: one NaN here would spread through the clipping
  // (mean / variance of the neighbourhood) frame after frame - the black blotches. fp16 holds 65504.
  outputColor = clamp(wolfFiniteOrZero(outputColor), vec4(-65504.0), vec4(65504.0));
  #ifdef SHADOW_LENGTH
  outputShadowLength = clamp(wolfFiniteOrZero(vec4(outputShadowLength)).r, 0.0, 65504.0);
  #endif // SHADOW_LENGTH

  #if defined(SHADOW_LENGTH) && defined(DEBUG_SHOW_SHADOW_LENGTH)
  outputColor = vec4(turbo(outputShadowLength * 0.05), 1.0);
  #endif // defined(SHADOW_LENGTH) && defined(DEBUG_SHOW_SHADOW_LENGTH)

  #ifdef DEBUG_SHOW_VELOCITY
  outputColor.rgb = outputColor.rgb + vec3(abs(texture(depthVelocityBuffer, vUv).gb) * 10.0, 0.0);
  #endif // DEBUG_SHOW_VELOCITY
}
