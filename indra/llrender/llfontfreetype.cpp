/**
 * @file llfontfreetype.cpp
 * @brief Freetype font library wrapper
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "linden_common.h"

#include "llfontfreetype.h"
#include "llfontgl.h"

// Freetype stuff
#include <ft2build.h>
#ifdef LL_WINDOWS
#include <freetype2\freetype\ftsystem.h>
#endif
#include "llfontfreetypesvg.h"

// For some reason, this won't work if it's not wrapped in the ifdef
#ifdef FT_FREETYPE_H
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#endif

#include "lldir.h"
#include "llerror.h"
#include "llimage.h"
#include "llimagepng.h"
//#include "llimagej2c.h"
#include "llmath.h" // Linden math
#include "llstring.h"
//#include "imdebug.h"
#include "llfontbitmapcache.h"
#include "llgl.h"

#define ENABLE_OT_SVG_SUPPORT

FT_Render_Mode gFontRenderMode = FT_RENDER_MODE_NORMAL;

LLFontManager *gFontManagerp = nullptr;

FT_Library gFTLibrary = nullptr;

//static
void LLFontManager::initClass()
{
    if (!gFontManagerp)
    {
        gFontManagerp = new LLFontManager;
    }
}

//static
void LLFontManager::cleanupClass()
{
    delete gFontManagerp;
    gFontManagerp = nullptr;
}

LLFontManager::LLFontManager()
{
    int error;
    error = FT_Init_FreeType(&gFTLibrary);
    if (error)
    {
        // Clean up freetype libs.
        LL_ERRS() << "Freetype initialization failure!" << LL_ENDL;
        FT_Done_FreeType(gFTLibrary);
    }

#ifdef ENABLE_OT_SVG_SUPPORT
    SVG_RendererHooks hooks = {
        LLFontFreeTypeSvgRenderer::OnInit,
        LLFontFreeTypeSvgRenderer::OnFree,
        LLFontFreeTypeSvgRenderer::OnRender,
        LLFontFreeTypeSvgRenderer::OnPresetGlypthSlot,
    };
    FT_Property_Set(gFTLibrary, "ot-svg", "svg-hooks", &hooks);
#endif
}

LLFontManager::~LLFontManager()
{
    FT_Done_FreeType(gFTLibrary);
    unloadAllFonts();
}


LLFontGlyphInfo::LLFontGlyphInfo(U32 index, EFontGlyphType glyph_type)
:   mGlyphIndex(index),
    mGlyphType(glyph_type),
    mChar(0),
    mWidth(0),          // In pixels
    mHeight(0),         // In pixels
    mXAdvanceRaw(0.f),  // In pixels
    mYAdvance(0.f),     // In pixels
    mXBitmapOffset(0),  // Offset to the origin in the bitmap
    mYBitmapOffset(0),  // Offset to the origin in the bitmap
    mXBearing(0),       // Distance from baseline to left in pixels
    mYBearing(0),       // Distance from baseline to top in pixels
    mLsbDelta(0),
    mRsbDelta(0),
    mBitmapEntry(std::make_pair(EFontGlyphType::Unspecified, -1)) // Which bitmap in the bitmap cache contains this glyph
{
}

LLFontGlyphInfo::LLFontGlyphInfo(const LLFontGlyphInfo& fgi)
    : mGlyphIndex(fgi.mGlyphIndex)
    , mGlyphType(fgi.mGlyphType)
    , mChar(fgi.mChar)
    , mWidth(fgi.mWidth)
    , mHeight(fgi.mHeight)
    , mXAdvanceRaw(fgi.mXAdvanceRaw)
    , mYAdvance(fgi.mYAdvance)
    , mXBitmapOffset(fgi.mXBitmapOffset)
    , mYBitmapOffset(fgi.mYBitmapOffset)
    , mXBearing(fgi.mXBearing)
    , mYBearing(fgi.mYBearing)
    , mLsbDelta(fgi.mLsbDelta)
    , mRsbDelta(fgi.mRsbDelta)
{
    mBitmapEntry = fgi.mBitmapEntry;
}

LLFontFreetype::LLFontFreetype()
:   mFontBitmapCachep(new LLFontBitmapCache),
    mAscender(0.f),
    mDescender(0.f),
    mLineHeight(0.f),
    mIsFallback(false),
    mHinting(EFontHinting::FORCE_AUTOHINT),
    mFTFace(nullptr),
    mRenderGlyphCount(0),
    mStyle(0),
    mPointSize(0),
    mMaxDigitWidth(0.0f)
{
}


LLFontFreetype::~LLFontFreetype()
{
    // Clean up freetype libs.
    if (mFTFace)
        FT_Done_Face(mFTFace);
    mFTFace = nullptr;

    // Delete glyph info
    std::for_each(mCharGlyphInfoMap.begin(), mCharGlyphInfoMap.end(), DeletePairedPointer());
    mCharGlyphInfoMap.clear();

    delete mFontBitmapCachep;
    // mFallbackFonts cleaned up by LLPointer destructor
}

// <FS:Ansariel> Optional tabular numeric font rendering
//bool LLFontFreetype::loadFace(const std::string& filename, F32 point_size, F32 vert_dpi, F32 horz_dpi, S32 weight, bool is_fallback, S32 face_n, EFontHinting hinting, S32 flags)
bool LLFontFreetype::loadFace(const std::string & filename, F32 point_size, F32 vert_dpi, F32 horz_dpi, S32 weight, bool is_fallback, S32 face_n, EFontHinting hinting, S32 flags, bool tabnum)
{
    // Don't leak face objects.  This is also needed to deal with
    // changed font file names.
    if (mFTFace)
    {
        FT_Done_Face(mFTFace);
        mFTFace = nullptr;
    }

    FT_Open_Args openArgs;
    memset( &openArgs, 0, sizeof( openArgs ) );
    openArgs.memory_base = gFontManagerp->loadFont( filename, openArgs.memory_size );

    if( !openArgs.memory_base )
        return false;

    openArgs.flags = FT_OPEN_MEMORY;
    int error = FT_Open_Face( gFTLibrary, &openArgs, 0, &mFTFace );

    if (error)
        return false;

    mIsFallback = is_fallback;
    mHinting = hinting;
    mFontFlags = flags;
    mWeight = weight;
    mTabnum = tabnum; // <FS:Ansariel> Optional tabular numeric font rendering

    bool variable_font = false;
    if (weight >= 0)
    {
        variable_font = setVariationAxis("wght", static_cast<F32>(weight));

        // For Inter, also set optical size based on point size
        // This makes text look better at different sizes
        setVariationAxis("opsz", point_size);
    }

    F32 pixels_per_em = (point_size / 72.f)*vert_dpi; // Size in inches * dpi

    error = FT_Set_Char_Size(mFTFace,    /* handle to face object           */
                            0,       /* char_width in 1/64th of points  */
                            (S32)(point_size*64),   /* char_height in 1/64th of points */
                            (U32)horz_dpi,     /* horizontal device resolution    */
                            (U32)vert_dpi);   /* vertical device resolution      */

    if (error)
    {
        // Clean up freetype libs.
        FT_Done_Face(mFTFace);

        mFTFace = nullptr;
        return false;
    }

    F32 y_max, y_min, x_max, x_min;
    F32 ems_per_unit = 1.f/ mFTFace->units_per_EM;
    F32 pixels_per_unit = pixels_per_em * ems_per_unit;

    // Get size of bbox in pixels
    y_max = mFTFace->bbox.yMax * pixels_per_unit;
    y_min = mFTFace->bbox.yMin * pixels_per_unit;
    x_max = mFTFace->bbox.xMax * pixels_per_unit;
    x_min = mFTFace->bbox.xMin * pixels_per_unit;
    mAscender = mFTFace->ascender * pixels_per_unit;
    mDescender = -mFTFace->descender * pixels_per_unit;
    mLineHeight = mFTFace->height * pixels_per_unit;

    S32 max_char_width = ll_round(0.5f + (x_max - x_min));
    S32 max_char_height = ll_round(0.5f + (y_max - y_min));

    mFontBitmapCachep->init(max_char_width, max_char_height);

    if (!mFTFace->charmap)
    {
        //LL_INFOS() << " no unicode encoding, set whatever encoding there is..." << LL_ENDL;
        FT_Set_Charmap(mFTFace, mFTFace->charmaps[0]);
    }

    if (!mIsFallback)
    {
        // Add the default glyph
        addGlyphFromFont(this, 0, 0, EFontGlyphType::Grayscale);
    }

    mName = filename;
    mPointSize = point_size;

    mStyle = LLFontGL::NORMAL;
    if(mFTFace->style_flags & FT_STYLE_FLAG_BOLD)
    {
        mStyle |= LLFontGL::BOLD;
    }
    else if (flags & LLFontGL::BOLD)
    {
        // FontGL applies programmatic bolding to fonts that are a part of 'bold' descriptor but don't have the bold style set.
        // Ex: Inter SemiBold doesn't have FT_STYLE_FLAG_BOLD and without this style it would be bolded programmatically.
        mStyle |= LLFontGL::BOLD;
    }
    else if (weight >= 600 && variable_font)
    {
        // If the font is heavy enough, consider it bold and avoid programmatic bolding
        // even if it doesn't have the bold style set.
        mStyle |= LLFontGL::BOLD;
    }

    if(mFTFace->style_flags & FT_STYLE_FLAG_ITALIC)
    {
        mStyle |= LLFontGL::ITALIC;
    }

    return true;
}

S32 LLFontFreetype::getNumFaces(const std::string& filename)
{
    if (mFTFace)
    {
        FT_Done_Face(mFTFace);
        mFTFace = nullptr;
    }

    S32 num_faces = 1;

    FT_Open_Args openArgs;
    memset( &openArgs, 0, sizeof( openArgs ) );
    openArgs.memory_base = gFontManagerp->loadFont( filename, openArgs.memory_size );
    if( !openArgs.memory_base )
        return 0;
    openArgs.flags = FT_OPEN_MEMORY;
    int error = FT_Open_Face( gFTLibrary, &openArgs, 0, &mFTFace );

    if (error)
        return 0;
    else
        num_faces = mFTFace->num_faces;

    FT_Done_Face(mFTFace);
    mFTFace = nullptr;

    return num_faces;
}

void LLFontFreetype::addFallbackFont(const LLPointer<LLFontFreetype>& fallback_font,
                                     const char_functor_t& functor)
{
    mFallbackFonts.emplace_back(fallback_font, functor);
}

F32 LLFontFreetype::getLineHeight() const
{
    return mLineHeight;
}

F32 LLFontFreetype::getAscenderHeight() const
{
    return mAscender;
}

F32 LLFontFreetype::getDescenderHeight() const
{
    return mDescender;
}

F32 LLFontFreetype::getXAdvance(llwchar wch) const
{
    if (mFTFace == nullptr)
        return 0.0;

    // Return existing info only if it is current
    LLFontGlyphInfo* gi = getGlyphInfo(wch, EFontGlyphType::Unspecified);
    if (gi)
    {
        // <FS:Ansariel> Optional tabular numeric font rendering
        //if (wch >= '0' && wch <= '9' && mMaxDigitWidth > 0.0f)
        if (mTabnum && wch >= '0' && wch <= '9' && mMaxDigitWidth > 0.0f)
        {
            return mMaxDigitWidth;
        }
        return gi->mXAdvanceRaw;
    }
    else
    {
        char_glyph_info_map_t::iterator found_it = mCharGlyphInfoMap.find((llwchar)0);
        if (found_it != mCharGlyphInfoMap.end())
        {
            return found_it->second->mXAdvanceRaw;
        }
    }

    // Last ditch fallback - no glyphs defined at all.
    return (F32)mFontBitmapCachep->getMaxCharWidth();
}

F32 LLFontFreetype::getXAdvance(const LLFontGlyphInfo* glyph) const
{
    if (mFTFace == nullptr)
        return 0.0;

    // Use max digit width for tabular numbers
    // <FS:Ansariel> Optional tabular numeric font rendering
    //if (mWeight > 0 && glyph->mChar >= '0' && glyph->mChar <= '9' && mMaxDigitWidth > 0.0f)
    if (mTabnum && mWeight > 0 && glyph->mChar >= '0' && glyph->mChar <= '9' && mMaxDigitWidth > 0.0f)
    {
        return mMaxDigitWidth;
    }

    return glyph->mXAdvanceRaw;
}

F32 LLFontFreetype::getXKerning(llwchar char_left, llwchar char_right) const
{
    if (mFTFace == nullptr)
        return 0.0;

    //llassert(!mIsFallback);
    LLFontGlyphInfo* left_glyph_info = getGlyphInfo(char_left, EFontGlyphType::Unspecified);;
    // Kern this puppy.
    LLFontGlyphInfo* right_glyph_info = getGlyphInfo(char_right, EFontGlyphType::Unspecified);

    return getXKerning(left_glyph_info, right_glyph_info);
}

F32 LLFontFreetype::getXKerning(const LLFontGlyphInfo* left_glyph_info, const LLFontGlyphInfo* right_glyph_info) const
{
    if (mFTFace == nullptr)
        return 0.0;

    U32 left_glyph = 0;
    U32 right_glyph = 0;

    if (left_glyph_info)
    {
        // <FS:Ansariel> Optional tabular numeric font rendering
        //if (mWeight > 0 && left_glyph_info->mChar >= '0' && left_glyph_info->mChar <= '9')
        if (mTabnum && mWeight > 0 && left_glyph_info->mChar >= '0' && left_glyph_info->mChar <= '9')
        {
            // Disable kerning for digits when using tabular numbers
            return 0.0;
        }
        left_glyph = left_glyph_info->mGlyphIndex;
    }
    if (right_glyph_info)
    {
        // <FS:Ansariel> Optional tabular numeric font rendering
        //if (mWeight > 0 && right_glyph_info->mChar >= '0' && right_glyph_info->mChar <= '9')
        if (mTabnum && mWeight > 0 && right_glyph_info->mChar >= '0' && right_glyph_info->mChar <= '9')
        {
            // Disable kerning for digits when using tabular numbers
            return 0.0;
        }
        right_glyph = right_glyph_info->mGlyphIndex;
    }

    FT_Vector  delta;

    llverify(!FT_Get_Kerning(mFTFace, left_glyph, right_glyph, FT_KERNING_UNFITTED, &delta));

    // Apply the FreeType auto-hinter's subpixel side-bearing correction between
    // adjacent glyphs. When the hinter has shifted the right side of the left
    // glyph or the left side of the right glyph, (rsb_delta - lsb_delta) is the
    // sub-pixel nudge that keeps spacing visually even.
    F32 delta_correction = 0.0f;
    if (left_glyph_info && right_glyph_info)
    {
        // According to FreeType docs, these delta values should only trigger
        // discrete ±1 pixel adjustments when they cross certain thresholds.
        // Substructing delta_diff from delta.x doesn't work as well as treating
        // it as a thresholds
        S32 delta_diff = left_glyph_info->mRsbDelta - right_glyph_info->mLsbDelta;
        if (delta_diff > 32)
            delta_correction = -1.0f;
        else if (delta_diff < -31)
            delta_correction = 1.0f;
    }

    // ft_kerning_unfitted mode always returns 26.6 fixed-point values
    return (F32)(delta.x * (1.f / 64.f)) + delta_correction;
}

bool LLFontFreetype::hasGlyph(llwchar wch) const
{
    llassert(!mIsFallback);
    return(mCharGlyphInfoMap.find(wch) != mCharGlyphInfoMap.end());
}

LLFontGlyphInfo* LLFontFreetype::addGlyph(llwchar wch, EFontGlyphType glyph_type) const
{
    if (!mFTFace)
    {
        return nullptr;
    }

    llassert(!mIsFallback);
    llassert(glyph_type < EFontGlyphType::Count);
    //LL_DEBUGS() << "Adding new glyph for " << wch << " to font" << LL_ENDL;

    // Initialize char to glyph map
    FT_UInt glyph_index = FT_Get_Char_Index(mFTFace, wch);
    if (glyph_index == 0)
    {
        // No corresponding glyph in this font: look for a glyph in fallback
        // fonts.
        size_t count = mFallbackFonts.size();
        if (LLStringOps::isEmoji(wch))
        {
            // This is a "genuine" emoji (in the range 0x1f000-0x20000): print
            // it using the emoji font(s) if possible. HB
            for (size_t i = 0; i < count; ++i)
            {
                const fallback_font_t& pair = mFallbackFonts[i];
                if (!pair.second || !pair.second(wch))
                {
                    // If this font does not have a functor, or the character
                    // does not pass the functor, reject it. Note: we keep the
                    // functor test (despite the fact we already tested for
                    // LLStringOps::isEmoji(wch) above), in case we would use
                    // different, more restrictive or partionned functors in
                    // the future with several different emoji fonts. HB
                    continue;
                }
                glyph_index = FT_Get_Char_Index(pair.first->mFTFace, wch);
                if (glyph_index)
                {
                    return addGlyphFromFont(pair.first, wch, glyph_index,
                                            glyph_type);
                }
            }
        }
        // Then try and find a monochrome fallback font that could print this
        // glyph: such fonts do *not* have a functor. We give priority to
        // monochrome fonts for non-genuine emojis so that UI elements which
        // used to render with them before the emojis font introduction (e.g.
        // check marks in menus, or LSL dialogs text and buttons) do render the
        // same way as they always did. HB
        std::vector<size_t> emoji_fonts_idx;
        for (size_t i = 0; i < count; ++i)
        {
            const fallback_font_t& pair = mFallbackFonts[i];
            if (pair.second)
            {
                // If this font got a functor, remember the index for later and
                // try the next fallback font. HB
                emoji_fonts_idx.push_back(i);
                continue;
            }
            glyph_index = FT_Get_Char_Index(pair.first->mFTFace, wch);
            if (glyph_index)
            {
                return addGlyphFromFont(pair.first, wch, glyph_index,
                                        glyph_type);
            }
        }
        // Everything failed so far: this character is not a genuine emoji,
        // neither a special character known from our monochrome fallback
        // fonts: make a last try, using the emoji font(s), but ignoring the
        // functor to render using whatever (colorful) glyph that might be
        // available in such fonts for this character. HB
        for (size_t j = 0, count2 = emoji_fonts_idx.size(); j < count2; ++j)
        {
            const fallback_font_t& pair = mFallbackFonts[emoji_fonts_idx[j]];
            glyph_index = FT_Get_Char_Index(pair.first->mFTFace, wch);
            if (glyph_index)
            {
                return addGlyphFromFont(pair.first, wch, glyph_index,
                                        glyph_type);
            }
        }
    }

    auto range_it = mCharGlyphInfoMap.equal_range(wch);
    char_glyph_info_map_t::iterator iter =
        std::find_if(range_it.first, range_it.second,
                     [&glyph_type](const char_glyph_info_map_t::value_type& entry)
                     {
                        return entry.second->mGlyphType == glyph_type;
                     });
    if (iter == range_it.second)
    {
        return addGlyphFromFont(this, wch, glyph_index, glyph_type);
    }
    return nullptr;
}

LLFontGlyphInfo* LLFontFreetype::addGlyphFromFont(const LLFontFreetype *fontp, llwchar wch, U32 glyph_index, EFontGlyphType requested_glyph_type) const
{
    LL_PROFILE_ZONE_SCOPED;
    if (mFTFace == nullptr)
        return nullptr;

    llassert(!mIsFallback);
    fontp->renderGlyph(requested_glyph_type, glyph_index, wch);

    EFontGlyphType bitmap_glyph_type = EFontGlyphType::Unspecified;
    switch (fontp->mFTFace->glyph->bitmap.pixel_mode)
    {
        case FT_PIXEL_MODE_MONO:
        case FT_PIXEL_MODE_GRAY:
            bitmap_glyph_type = EFontGlyphType::Grayscale;
            break;
        case FT_PIXEL_MODE_BGRA:
            bitmap_glyph_type = EFontGlyphType::Color;
            break;
        default:
            llassert_always(true);
            break;
    }
    S32 width = fontp->mFTFace->glyph->bitmap.width;
    S32 height = fontp->mFTFace->glyph->bitmap.rows;

    S32 pos_x, pos_y;
    U32 bitmap_num;
    mFontBitmapCachep->nextOpenPos(width, pos_x, pos_y, bitmap_glyph_type, bitmap_num);

    LLFontGlyphInfo* gi = new LLFontGlyphInfo(glyph_index, requested_glyph_type);
    gi->mChar = wch;
    gi->mXBitmapOffset = pos_x;
    gi->mYBitmapOffset = pos_y;
    gi->mBitmapEntry = std::make_pair(bitmap_glyph_type, bitmap_num);
    gi->mWidth = width;
    gi->mHeight = height;
    gi->mXBearing = fontp->mFTFace->glyph->bitmap_left;
    gi->mYBearing = fontp->mFTFace->glyph->bitmap_top;
    // FreeType fills these when the glyph has been auto-hinted; they describe how
    // much the hinter nudged the left/right side bearings (in 26.6 pixels). Keep
    // them so inter-glyph spacing can be corrected in getXKerning().
    gi->mLsbDelta = (S32)fontp->mFTFace->glyph->lsb_delta;
    gi->mRsbDelta = (S32)fontp->mFTFace->glyph->rsb_delta;
    // Convert these from 26.6 units to float pixels.
    gi->mXAdvanceRaw = fontp->mFTFace->glyph->advance.x / 64.f;
    gi->mYAdvance = fontp->mFTFace->glyph->advance.y / 64.f;

    // <FS:Ansariel> Optional tabular numeric font rendering
    //if (mWeight > 0 && wch >= '0' && wch <= '9')
    if (mTabnum && mWeight > 0 && wch >= '0' && wch <= '9')
    {
        // Digits are supposed to be preloaded, and buffers
        // refresh when new chars get added (mGeneration),
        // so this lazy load should not cause any issues.
        mMaxDigitWidth = llmax(mMaxDigitWidth, gi->mXAdvanceRaw);
    }

    insertGlyphInfo(wch, gi);

    if (requested_glyph_type != bitmap_glyph_type)
    {
        LLFontGlyphInfo* gi_temp = new LLFontGlyphInfo(*gi);
        gi_temp->mGlyphType = bitmap_glyph_type;
        insertGlyphInfo(wch, gi_temp);
    }

    if (fontp->mFTFace->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_MONO
        || fontp->mFTFace->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY)
    {
        U8 *buffer_data = fontp->mFTFace->glyph->bitmap.buffer;
        S32 buffer_row_stride = fontp->mFTFace->glyph->bitmap.pitch;
        U8 *tmp_graydata = nullptr;

        if (fontp->mFTFace->glyph->bitmap.pixel_mode
            == FT_PIXEL_MODE_MONO)
        {
            // need to expand 1-bit bitmap to 8-bit graymap.
            tmp_graydata = new U8[width * height];
            S32 xpos, ypos;
            for (ypos = 0; ypos < height; ++ypos)
            {
                S32 bm_row_offset = buffer_row_stride * ypos;
                for (xpos = 0; xpos < width; ++xpos)
                {
                    U32 bm_col_offsetbyte = xpos / 8;
                    U32 bm_col_offsetbit = 7 - (xpos % 8);
                    U32 bit =
                    !!(buffer_data[bm_row_offset
                               + bm_col_offsetbyte
                       ] & (1 << bm_col_offsetbit) );
                    tmp_graydata[width*ypos + xpos] =
                        255 * bit;
                }
            }
            // use newly-built graymap.
            buffer_data = tmp_graydata;
            buffer_row_stride = width;
        }

        setSubImageLuminanceAlpha(pos_x,
                                    pos_y,
                                    bitmap_num,
                                    width,
                                    height,
                                    buffer_data,
                                    buffer_row_stride);

        if (tmp_graydata)
            delete[] tmp_graydata;
    }
    else if (fontp->mFTFace->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA)
    {
        setSubImageBGRA(pos_x,
                        pos_y,
                        bitmap_num,
                        fontp->mFTFace->glyph->bitmap.width,
                        fontp->mFTFace->glyph->bitmap.rows,
                        fontp->mFTFace->glyph->bitmap.buffer,
                        llabs(fontp->mFTFace->glyph->bitmap.pitch));
    } else {
        llassert(false);
    }

    LLImageGL *image_gl = mFontBitmapCachep->getImageGL(bitmap_glyph_type, bitmap_num);
    LLImageRaw *image_raw = mFontBitmapCachep->getImageRaw(bitmap_glyph_type, bitmap_num);
    if (image_gl && image_raw)
    {
        image_gl->setSubImage(image_raw, 0, 0, image_gl->getWidth(), image_gl->getHeight());
    }
    else
    {
        llassert(false); //images were just inserted by nextOpenPos, they shouldn't be missing
    }

    return gi;
}

LLFontGlyphInfo* LLFontFreetype::getGlyphInfo(llwchar wch, EFontGlyphType glyph_type) const
{
    std::pair<char_glyph_info_map_t::iterator, char_glyph_info_map_t::iterator> range_it = mCharGlyphInfoMap.equal_range(wch);

    char_glyph_info_map_t::iterator iter = (EFontGlyphType::Unspecified != glyph_type)
        ? std::find_if(range_it.first, range_it.second, [&glyph_type](const char_glyph_info_map_t::value_type& entry) { return entry.second->mGlyphType == glyph_type; })
        : range_it.first;
    if (iter != range_it.second)
    {
        return iter->second;
    }
    else
    {
        // this glyph doesn't yet exist, so render it and return the result
        return addGlyph(wch, (EFontGlyphType::Unspecified != glyph_type) ? glyph_type : EFontGlyphType::Grayscale);
    }
}

void LLFontFreetype::insertGlyphInfo(llwchar wch, LLFontGlyphInfo* gi) const
{
    llassert(gi->mGlyphType < EFontGlyphType::Count);
    std::pair<char_glyph_info_map_t::iterator, char_glyph_info_map_t::iterator> range_it = mCharGlyphInfoMap.equal_range(wch);

    char_glyph_info_map_t::iterator iter =
        std::find_if(range_it.first, range_it.second, [&gi](const char_glyph_info_map_t::value_type& entry) { return entry.second->mGlyphType == gi->mGlyphType; });
    if (iter != range_it.second)
    {
        delete iter->second;
        iter->second = gi;
    }
    else
    {
        mCharGlyphInfoMap.insert(std::make_pair(wch, gi));
    }
}

void LLFontFreetype::renderGlyph(EFontGlyphType bitmap_type, U32 glyph_index, llwchar wch) const
{
    if (mFTFace == nullptr)
        return;

    FT_Int32 load_flags = (FT_Int32)mHinting;
    if (EFontGlyphType::Color == bitmap_type)
    {
        // We may not actually get a color render so our caller should always examine mFTFace->glyph->bitmap.pixel_mode
        load_flags |= FT_LOAD_COLOR;
    }

    FT_Error error = FT_Load_Glyph(mFTFace, glyph_index, load_flags);
    if (FT_Err_Ok != error)
    {
        if (error == FT_Err_Out_Of_Memory)
        {
            LLError::LLUserWarningMsg::showOutOfMemory();
            LL_ERRS() << "Out of memory loading glyph for character " << llformat("U+%xu", U32(wch)) << LL_ENDL;
        }

        std::string message = llformat(
            "Error %d (%s) loading wchar %u glyph %u/%u: bitmap_type=%u, load_flags=%d",
            error, FT_Error_String(error), wch, glyph_index, mFTFace->num_glyphs, bitmap_type, load_flags);
        LL_WARNS_ONCE() << message << LL_ENDL;
        error = FT_Load_Glyph(mFTFace, glyph_index, load_flags ^ FT_LOAD_COLOR);
        if (FT_Err_Invalid_Outline == error
            || FT_Err_Invalid_Composite == error
            || (FT_Err_Ok != error && LLStringOps::isEmoji(wch)))
        {
            // value~0 always corresponds to the 'missing glyph'
            error = FT_Load_Glyph(mFTFace, 0, FT_LOAD_FORCE_AUTOHINT);
            if (FT_Err_Ok != error)
            {
                LL_ERRS() << "Loading fallback for char '" << (U32)wch << "', glyph " << glyph_index << " failed with error : " << (S32)error << LL_ENDL;
            }
        }

        // <FS:ND> try to load given glyph, if that fails, fallback to ?. This can happen with invalid unicode codepoints.
        if (FT_Err_Ok != error)
        {
            glyph_index = FT_Get_Char_Index( mFTFace, L'?');
            error = FT_Load_Glyph(mFTFace, glyph_index, load_flags ^ FT_LOAD_COLOR);
        }
        // </FS:ND>

        llassert_always_msg(FT_Err_Ok == error, message.c_str());
    }

    llassert_always(! FT_Render_Glyph(mFTFace->glyph, gFontRenderMode) );

    mRenderGlyphCount++;
}

void LLFontFreetype::reset(F32 vert_dpi, F32 horz_dpi)
{
    resetBitmapCache();
    // <FS:Ansariel> Optional tabular numeric font rendering
    //loadFace(mName, mPointSize, vert_dpi ,horz_dpi, mWeight, mIsFallback, 0, mHinting, mFontFlags);
    loadFace(mName, mPointSize, vert_dpi, horz_dpi, mWeight, mIsFallback, 0, mHinting, mFontFlags, mTabnum);
    if (!mIsFallback)
    {
        // This is the head of the list - need to rebuild ourself and all fallbacks.
        if (mFallbackFonts.empty())
        {
            LL_WARNS() << "LLFontGL::reset(), no fallback fonts present" << LL_ENDL;
        }
        else
        {
            for (fallback_font_vector_t::iterator it = mFallbackFonts.begin(); it != mFallbackFonts.end(); ++it)
            {
                it->first->reset(vert_dpi, horz_dpi);
            }
        }
    }
}

void LLFontFreetype::resetBitmapCache()
{
    for (char_glyph_info_map_t::iterator it = mCharGlyphInfoMap.begin(), end_it = mCharGlyphInfoMap.end();
        it != end_it;
        ++it)
    {
        delete it->second;
    }
    mCharGlyphInfoMap.clear();
    mFontBitmapCachep->reset();
    mMaxDigitWidth = 0.0f;

    // Adding default glyph is skipped for fallback fonts here as well as in loadFace().
    // This if was added as fix for EXT-4971.
    if(!mIsFallback)
    {
        // Add the empty glyph
        addGlyphFromFont(this, 0, 0, EFontGlyphType::Grayscale);
    }
}

void LLFontFreetype::destroyGL()
{
    mFontBitmapCachep->destroyGL();
}

const std::string &LLFontFreetype::getName() const
{
    return mName;
}

static void dumpFontBitmap(const LLImageRaw* image_raw, const std::string& file_name)
{
    LLPointer<LLImagePNG> tmpImage = new LLImagePNG();
    if ( (tmpImage->encode(image_raw, 0.0f)) && (tmpImage->save(gDirUtilp->getExpandedFilename(LL_PATH_LOGS, file_name))) )
    {
        LL_INFOS("Font") << "Successfully saved " << file_name << LL_ENDL;
    }
    else
    {
        LL_WARNS("Font") << "Failed to save " << file_name << LL_ENDL;
    }
}

void LLFontFreetype::dumpFontBitmaps() const
{
    // Dump all the regular bitmaps (if any)
    for (int idx = 0, cnt = mFontBitmapCachep->getNumBitmaps(EFontGlyphType::Grayscale); idx < cnt; idx++)
    {
        dumpFontBitmap(mFontBitmapCachep->getImageRaw(EFontGlyphType::Grayscale, idx), llformat("%s_%d_%d_%d.png", mFTFace->family_name, (int)(mPointSize * 10), mStyle, idx));
    }

    // Dump all the color bitmaps (if any)
    for (int idx = 0, cnt = mFontBitmapCachep->getNumBitmaps(EFontGlyphType::Color); idx < cnt; idx++)
    {
        dumpFontBitmap(mFontBitmapCachep->getImageRaw(EFontGlyphType::Color, idx), llformat("%s_%d_%d_%d_clr.png", mFTFace->family_name, (int)(mPointSize * 10), mStyle, idx));
    }
}

const LLFontBitmapCache* LLFontFreetype::getFontBitmapCache() const
{
    return mFontBitmapCachep;
}

void LLFontFreetype::setStyle(U8 style)
{
    mStyle = style;
}

U8 LLFontFreetype::getStyle() const
{
    return mStyle;
}

bool LLFontFreetype::setSubImageBGRA(U32 x, U32 y, U32 bitmap_num, U16 width, U16 height, const U8* data, U32 stride) const
{
    LLImageRaw* image_raw = mFontBitmapCachep->getImageRaw(EFontGlyphType::Color, bitmap_num);
    llassert(!mIsFallback);
    if (!image_raw)
    {
        llassert(false);
        return false;
    }
    llassert(image_raw->getComponents() == 4);

    // NOTE: inspired by LLImageRaw::setSubImage()
    U32* image_data = (U32*)image_raw->getData();
    if (!image_data)
    {
        return false;
    }

    for (U32 idxRow = 0; idxRow < height; idxRow++)
    {
        const U32 nSrcRow = height - 1 - idxRow;
        const U32 nSrcOffset = nSrcRow * width * image_raw->getComponents();
        const U32 nDstOffset = (y + idxRow) * image_raw->getWidth() + x;

        for (U32 idxCol = 0; idxCol < width; idxCol++)
        {
            U32 nTemp = nSrcOffset + idxCol * 4;
            image_data[nDstOffset + idxCol] = data[nTemp + 3] << 24 | data[nTemp] << 16 | data[nTemp + 1] << 8 | data[nTemp + 2];
        }
    }

    return true;
}

void LLFontFreetype::setSubImageLuminanceAlpha(U32 x, U32 y, U32 bitmap_num, U32 width, U32 height, U8 *data, S32 stride) const
{
    LLImageRaw *image_raw = mFontBitmapCachep->getImageRaw(EFontGlyphType::Grayscale, bitmap_num);

    llassert(!mIsFallback);
    if (!image_raw)
    {
        llassert(false);
        return;
    }

    LLImageDataLock lock(image_raw);

    llassert(image_raw->getComponents() == 2);

    U8 *target = image_raw->getData();
    llassert(target);

    if (!data || !target)
    {
        return;
    }

    if (0 == stride)
        stride = width;

    U32 i, j;
    U32 to_offset;
    U32 from_offset;
    U32 target_width = image_raw->getWidth();
    for (i = 0; i < height; i++)
    {
        to_offset = (y + i)*target_width + x;
        from_offset = (height - 1 - i)*stride;
        for (j = 0; j < width; j++)
        {
            *(target + to_offset*2 + 1) = *(data + from_offset);
            to_offset++;
            from_offset++;
        }
    }
}

bool LLFontFreetype::setVariationAxis(const std::string& axis_tag, F32 value)
{
    if (!mFTFace)
        return false;

    // Check if this is a variable font
    FT_MM_Var* master = nullptr;
    if (FT_Get_MM_Var(mFTFace, &master) != 0)
    {
        // Not a variable font - this is not an error, just silently skip
        return false;
    }

    // Find the axis by tag (e.g., "wght" for weight)
    FT_UInt axis_index = 0;
    bool found = false;
    for (FT_UInt i = 0; i < master->num_axis; i++)
    {
        // Compare the 4-byte tag
        if (master->axis[i].tag == FT_MAKE_TAG(axis_tag[0], axis_tag[1], axis_tag[2], axis_tag[3]))
        {
            axis_index = i;
            found = true;

            // Clamp value to valid range for this axis
            F32 min_val = master->axis[i].minimum / 65536.0f;
            F32 max_val = master->axis[i].maximum / 65536.0f;
            value = llclamp(value, min_val, max_val);

            break;
        }
    }

    if (!found)
    {
        FT_Done_MM_Var(gFTLibrary, master);
        LL_WARNS_ONCE("Font") << "Axis '" << axis_tag << "' not found in font: " << mName << LL_ENDL;
        return false;
    }

    FT_UInt num_coords = master->num_axis;
    FT_Fixed* coords = new FT_Fixed[num_coords];

    // Get current coordinates
    FT_Get_Var_Design_Coordinates(mFTFace, num_coords, coords);

    // Update the specific axis
    coords[axis_index] = (FT_Fixed)(value * 65536.0f);

    // Set all coordinates
    int error = FT_Set_Var_Design_Coordinates(mFTFace, num_coords, coords);

    delete[] coords;
    FT_Done_MM_Var(gFTLibrary, master);

    if (error != 0)
    {
        LL_WARNS() << "Failed to set variation coordinates for " << axis_tag
            << " = " << value << " in font: " << mName << LL_ENDL;
        return false;
    }

    LL_DEBUGS("Font") << "Set " << axis_tag << " = " << value
        << " for font: " << mName << LL_ENDL;
    return true;
}


namespace ll
{
    namespace fonts
    {
        class LoadedFont
        {
            public:
            LoadedFont( std::string aName , std::string const &aAddress, std::size_t aSize )
            : mAddress( aAddress )
            {
                mName = aName;
                mSize = aSize;
                mRefs = 1;
            }
            std::string mName;
            std::string mAddress;
            std::size_t mSize;
            U32  mRefs;
        };
    }
}

U8 const* LLFontManager::loadFont( std::string const &aFilename, long &a_Size)
{
    try
    {
        a_Size = 0;
        std::map< std::string, std::shared_ptr<ll::fonts::LoadedFont> >::iterator itr = m_LoadedFonts.find(aFilename);
        if (itr != m_LoadedFonts.end())
        {
            ++itr->second->mRefs;
            // A possible overflow cannot happen here, as it is asserted that the size is less than std::numeric_limits<long>::max() a few lines below.
            a_Size = static_cast<long>(itr->second->mSize);
            return reinterpret_cast<U8 const*>(itr->second->mAddress.c_str());
        }

        auto strContent = LLFile::getContents(aFilename);

        if (strContent.empty())
            return nullptr;

        // For fontconfig a type of long is required, std::string::size() returns size_t. I think it is safe to limit this to 2GiB and not support fonts that huge (can that even be a thing?)
        llassert_always(strContent.size() < std::numeric_limits<long>::max());

        a_Size = static_cast<long>(strContent.size());

        auto pCache = std::make_shared<ll::fonts::LoadedFont>(aFilename, strContent, a_Size);
        itr = m_LoadedFonts.insert(std::make_pair(aFilename, pCache)).first;

        return reinterpret_cast<U8 const*>(itr->second->mAddress.c_str());
    }
    catch (const std::bad_alloc&)
    {
        LLError::LLUserWarningMsg::showOutOfMemory();
        LL_ERRS() << "Failed to load font. Out of memory." << LL_ENDL;
    }
    return nullptr;
}

void LLFontManager::unloadAllFonts()
{
    m_LoadedFonts.clear();
}

// static
bool LLFontFreetype::rasterizeTextAlpha(const std::string& utf8_text,
                                        const std::string& primary_font_path,
                                        const std::string& fallback_font_path,
                                        S32 target_cap_px,
                                        std::vector<U8>& out_alpha,
                                        S32& out_width,
                                        S32& out_height,
                                        F32& out_cap_px)
{
    out_alpha.clear();
    out_width = 0;
    out_height = 0;
    out_cap_px = 0.f;

    if (!gFTLibrary || !gFontManagerp || primary_font_path.empty())
    {
        return false;
    }

    LLWString wstr = utf8str_to_wstring(utf8_text);
    for (llwchar& ch : wstr)
    {
        if (ch == '\r' || ch == '\n' || ch == '\t')
        {
            ch = ' ';
        }
    }
    while (!wstr.empty() && wstr.front() == ' ') wstr.erase(wstr.begin());
    while (!wstr.empty() && wstr.back() == ' ')  wstr.pop_back();
    if (wstr.empty())
    {
        return false;
    }
    if (wstr.size() > 120)
    {
        wstr.resize(120);
    }

    struct FaceHolder
    {
        FT_Face mFace = nullptr;
        ~FaceHolder()
        {
            if (mFace)
            {
                FT_Done_Face(mFace);
                mFace = nullptr;
            }
        }
    };

    auto open_face = [](const std::string& path, FaceHolder& holder) -> bool
    {
        if (path.empty()) return false;
        FT_Open_Args args;
        memset(&args, 0, sizeof(args));
        args.memory_base = gFontManagerp->loadFont(path, args.memory_size);
        if (!args.memory_base || args.memory_size <= 0) return false;
        args.flags = FT_OPEN_MEMORY;
        if (FT_Open_Face(gFTLibrary, &args, 0, &holder.mFace) != 0 || !holder.mFace)
        {
            holder.mFace = nullptr;
            return false;
        }
        if (FT_Select_Charmap(holder.mFace, FT_ENCODING_UNICODE) != 0 && holder.mFace->num_charmaps > 0)
        {
            FT_Set_Charmap(holder.mFace, holder.mFace->charmaps[0]);
        }
        return true;
    };

    FaceHolder primary;
    if (!open_face(primary_font_path, primary))
    {
        return false;
    }
    FaceHolder fallback;
    if (!fallback_font_path.empty() && fallback_font_path != primary_font_path)
    {
        open_face(fallback_font_path, fallback);
    }

    auto set_px = [](FT_Face face, S32 px) -> bool
    {
        return face && FT_Set_Pixel_Sizes(face, 0, (FT_UInt)llmax(12, px)) == 0;
    };

    S32 px_h = llclamp(target_cap_px, 24, 160);
    if (!set_px(primary.mFace, px_h))
    {
        return false;
    }
    if (fallback.mFace)
    {
        set_px(fallback.mFace, px_h);
    }

    // Pass 1: measure total horizontal advance so the final POT texture stays <= 2048 px wide.
    auto measure_advance = [&](S32& out_min_x, S32& out_max_x) -> S32
    {
        F32 pen_x = 0.f;
        FT_Face prev_face = nullptr;
        FT_UInt prev_gi = 0;
        bool has_x = false;
        F32 min_x = 0.f, max_x = 0.f;
        for (llwchar wc : wstr)
        {
            FT_Face face = primary.mFace;
            FT_UInt gi = FT_Get_Char_Index(face, (FT_ULong)wc);
            if (gi == 0 && fallback.mFace)
            {
                FT_UInt fgi = FT_Get_Char_Index(fallback.mFace, (FT_ULong)wc);
                if (fgi != 0)
                {
                    face = fallback.mFace;
                    gi = fgi;
                }
            }
            if (prev_face && prev_face == face && prev_gi != 0 && gi != 0 && FT_HAS_KERNING(face))
            {
                FT_Vector kern;
                if (FT_Get_Kerning(face, prev_gi, gi, FT_KERNING_DEFAULT, &kern) == 0)
                {
                    pen_x += (F32)kern.x / 64.f;
                }
            }
            if (FT_Load_Glyph(face, gi, FT_LOAD_DEFAULT) == 0)
            {
                const F32 gx0 = pen_x + (F32)face->glyph->metrics.horiBearingX / 64.f;
                const F32 gx1 = gx0 + (F32)face->glyph->metrics.width / 64.f;
                if (!has_x) { min_x = gx0; max_x = gx1; has_x = true; }
                else { min_x = llmin(min_x, gx0); max_x = llmax(max_x, gx1); }
                pen_x += (F32)face->glyph->advance.x / 64.f;
            }
            prev_face = face;
            prev_gi = gi;
        }
        out_min_x = (S32)floorf(llmin(0.f, min_x));
        out_max_x = (S32)ceilf(llmax(pen_x, max_x));
        return out_max_x - out_min_x;
    };

    S32 est_min_x = 0, est_max_x = 0;
    S32 est_w = measure_advance(est_min_x, est_max_x);
    if (est_w > 2020)
    {
        px_h = llmax(16, (S32)((F64)px_h * 2000.0 / (F64)est_w));
        if (!set_px(primary.mFace, px_h))
        {
            return false;
        }
        if (fallback.mFace)
        {
            set_px(fallback.mFace, px_h);
        }
    }

    // Measure cap height from 'H' or 'M', falling back to font ascender.
    F32 cap_px = 0.f;
    for (FT_ULong ref_ch : { (FT_ULong)'H', (FT_ULong)'M' })
    {
        const FT_UInt rgi = FT_Get_Char_Index(primary.mFace, ref_ch);
        if (rgi != 0 && FT_Load_Glyph(primary.mFace, rgi, FT_LOAD_DEFAULT) == 0 &&
            FT_Render_Glyph(primary.mFace->glyph, FT_RENDER_MODE_NORMAL) == 0 &&
            primary.mFace->glyph->bitmap.rows > 4)
        {
            cap_px = (F32)primary.mFace->glyph->bitmap.rows;
            break;
        }
    }
    if (cap_px <= 4.f)
    {
        const F32 em = primary.mFace->units_per_EM > 0 ? (F32)primary.mFace->units_per_EM : 1000.f;
        const F32 asc = (F32)primary.mFace->ascender * ((F32)px_h / em);
        cap_px = asc > 4.f ? asc : ((F32)px_h * 0.75f);
    }

    // Pass 2: render glyphs into CPU buffers.
    struct RenderedGlyph
    {
        S32 mX = 0;
        S32 mTop = 0;      // Y-up offset from baseline to top bitmap row
        S32 mW = 0;
        S32 mH = 0;
        std::vector<U8> mBuf;
    };
    std::vector<RenderedGlyph> glyphs;
    glyphs.reserve(wstr.size());

    const F32 em = primary.mFace->units_per_EM > 0 ? (F32)primary.mFace->units_per_EM : 1000.f;
    const F32 desc_px = (F32)(-primary.mFace->descender) * ((F32)px_h / em);

    S32 min_x = 0, max_x = 0;
    bool has_x = false;
    S32 min_y = (S32)floorf(-llmax(0.f, desc_px) * 0.35f);
    S32 max_y = (S32)ceilf(cap_px);

    F32 pen_x = 0.f;
    FT_Face prev_face = nullptr;
    FT_UInt prev_gi = 0;
    for (llwchar wc : wstr)
    {
        FT_Face face = primary.mFace;
        FT_UInt gi = FT_Get_Char_Index(face, (FT_ULong)wc);
        if (gi == 0 && fallback.mFace)
        {
            FT_UInt fgi = FT_Get_Char_Index(fallback.mFace, (FT_ULong)wc);
            if (fgi != 0)
            {
                face = fallback.mFace;
                gi = fgi;
            }
        }
        if (prev_face && prev_face == face && prev_gi != 0 && gi != 0 && FT_HAS_KERNING(face))
        {
            FT_Vector kern;
            if (FT_Get_Kerning(face, prev_gi, gi, FT_KERNING_DEFAULT, &kern) == 0)
            {
                pen_x += (F32)kern.x / 64.f;
            }
        }
        if (FT_Load_Glyph(face, gi, FT_LOAD_DEFAULT) == 0 &&
            FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) == 0)
        {
            const FT_Bitmap& bmp = face->glyph->bitmap;
            const S32 bw = (S32)bmp.width;
            const S32 bh = (S32)bmp.rows;
            const S32 gx = ll_round(pen_x) + face->glyph->bitmap_left;
            const S32 gt = face->glyph->bitmap_top;
            if (bw > 0 && bh > 0 && bmp.buffer)
            {
                RenderedGlyph rg;
                rg.mX = gx;
                rg.mTop = gt;
                rg.mW = bw;
                rg.mH = bh;
                rg.mBuf.assign((size_t)bw * (size_t)bh, 0);
                for (S32 row = 0; row < bh; ++row)
                {
                    const U8* src = bmp.pitch >= 0
                        ? (bmp.buffer + (size_t)row * (size_t)bmp.pitch)
                        : (bmp.buffer + (size_t)(bh - 1 - row) * (size_t)(-bmp.pitch));
                    U8* dst = rg.mBuf.data() + (size_t)row * (size_t)bw;
                    if (bmp.pixel_mode == FT_PIXEL_MODE_MONO)
                    {
                        for (S32 col = 0; col < bw; ++col)
                        {
                            const U8 byte = src[col >> 3];
                            const U8 bit = (byte >> (7 - (col & 7))) & 1;
                            dst[col] = bit ? 255 : 0;
                        }
                    }
                    else if (bmp.pixel_mode == FT_PIXEL_MODE_GRAY)
                    {
                        for (S32 col = 0; col < bw; ++col)
                        {
                            dst[col] = src[col];
                        }
                    }
                }
                if (!has_x) { min_x = gx; max_x = gx + bw; has_x = true; }
                else { min_x = llmin(min_x, gx); max_x = llmax(max_x, gx + bw); }
                min_y = llmin(min_y, gt - bh);
                max_y = llmax(max_y, gt);
                glyphs.push_back(std::move(rg));
            }
            pen_x += (F32)face->glyph->advance.x / 64.f;
        }
        prev_face = face;
        prev_gi = gi;
    }

    if (glyphs.empty() || !has_x)
    {
        return false;
    }

    constexpr S32 PAD = 2;
    const S32 crop_min_x = min_x - PAD;
    const S32 crop_min_y = min_y - PAD;
    const S32 raw_w = (max_x - min_x) + PAD * 2;
    const S32 raw_h = (max_y - min_y) + PAD * 2;
    const S32 w = llclamp(raw_w, 4, 2048);
    const S32 h = llclamp(raw_h, 4, 512);

    out_alpha.assign((size_t)w * (size_t)h, 0);
    // Blit with row 0 = bottom (v = 0 in OpenGL/Vulkan LLImageRaw).
    for (const RenderedGlyph& rg : glyphs)
    {
        for (S32 r = 0; r < rg.mH; ++r)
        {
            const S32 gy = rg.mTop - r;
            const S32 dy = gy - crop_min_y;
            if (dy < 0 || dy >= h) continue;
            const U8* src = rg.mBuf.data() + (size_t)r * (size_t)rg.mW;
            U8* dst_row = out_alpha.data() + (size_t)dy * (size_t)w;
            for (S32 c = 0; c < rg.mW; ++c)
            {
                const S32 dx = (rg.mX + c) - crop_min_x;
                if (dx < 0 || dx >= w) continue;
                const U8 a = src[c];
                if (a > dst_row[dx]) dst_row[dx] = a;
            }
        }
    }

    // Gentle edge sharpening so alpha-cutout mipmaps stay crisp at distance.
    for (U8& a : out_alpha)
    {
        if (a > 0 && a < 255)
        {
            a = (U8)llclamp(ll_round(powf((F32)a / 255.f, 0.80f) * 255.f), 0, 255);
        }
    }

    out_width = w;
    out_height = h;
    out_cap_px = cap_px;
    return true;
}
