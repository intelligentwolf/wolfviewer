/**
 * @file llvorbisencode.cpp
 * @brief Multi-format sound validator and Vorbis encoder for WolfViewer.
 *
 * Supports WAV (8/16/24/32-bit PCM, 32/64-bit IEEE float, WAVE_FORMAT_EXTENSIBLE),
 * MP3 (dr_mp3), FLAC (dr_flac), and Ogg Vorbis (.ogg/.oga via libvorbisfile),
 * resampling cleanly to 44.1 kHz before encoding.
 *
 * On Second Life, keeps the 30s duration cap and q=0.05 quality.
 * On Wolf Territories / other grids, allows up to 300s (5 minutes) at q=0.4 (~128 kbps VBR).
 *
 * $LicenseInfo:firstyear=2000&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 * $/LicenseInfo$
 */

#include "linden_common.h"

#include "vorbis/vorbisenc.h"
#define OV_EXCLUDE_STATIC_CALLBACKS
#include "vorbis/vorbisfile.h"

#define DR_MP3_NO_STDIO
#include "dr_mp3.h"
#define DR_FLAC_NO_STDIO
#include "dr_flac.h"

#include "llvorbisencode.h"
#include "llerror.h"
#include "llfile.h"
#include "llrand.h"
#include "llmath.h"
#include "llapr.h"
#include "llstring.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    enum class AudioFormat
    {
        UNKNOWN,
        WAV,
        MP3,
        FLAC,
        OGG
    };

    std::string lower_extension(const std::string& path)
    {
        const size_t dot = path.find_last_of('.');
        const size_t slash = path.find_last_of("/\\");
        if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
        {
            return std::string();
        }
        std::string ext = path.substr(dot + 1);
        LLStringUtil::toLower(ext);
        return ext;
    }

    U16 read_le16(const U8* p)
    {
        return (U16)p[0] | ((U16)p[1] << 8);
    }

    U32 read_le32(const U8* p)
    {
        return (U32)p[0] | ((U32)p[1] << 8) | ((U32)p[2] << 16) | ((U32)p[3] << 24);
    }

    AudioFormat detect_format(const std::string& path)
    {
        LLFILE* fp = LLFile::fopen(path, "rb");
        if (fp)
        {
            U8 head[12] = {};
            const size_t n = fread(head, 1, sizeof(head), fp);
            LLFile::close(fp);
            if (n >= 12 && memcmp(head, "RIFF", 4) == 0 && memcmp(head + 8, "WAVE", 4) == 0)
            {
                return AudioFormat::WAV;
            }
            if (n >= 4 && memcmp(head, "OggS", 4) == 0)
            {
                return AudioFormat::OGG;
            }
            if (n >= 4 && memcmp(head, "fLaC", 4) == 0)
            {
                return AudioFormat::FLAC;
            }
            if (n >= 3 && memcmp(head, "ID3", 3) == 0)
            {
                return AudioFormat::MP3;
            }
            if (n >= 2 && head[0] == 0xFF && (head[1] & 0xE0) == 0xE0)
            {
                return AudioFormat::MP3;
            }
        }
        const std::string ext = lower_extension(path);
        if (ext == "wav") return AudioFormat::WAV;
        if (ext == "mp3") return AudioFormat::MP3;
        if (ext == "flac") return AudioFormat::FLAC;
        if (ext == "ogg" || ext == "oga") return AudioFormat::OGG;
        return AudioFormat::UNKNOWN;
    }

    // ---- LLFile stdio callbacks for dr_mp3 / dr_flac / libvorbisfile (UTF-8 safe on Windows) ----

    size_t mp3_read(void* pUserData, void* pBufferOut, size_t bytesToRead)
    {
        return fread(pBufferOut, 1, bytesToRead, static_cast<LLFILE*>(pUserData));
    }

    drmp3_bool32 mp3_seek(void* pUserData, int offset, drmp3_seek_origin origin)
    {
        int whence = SEEK_SET;
        if (origin == DRMP3_SEEK_CUR) whence = SEEK_CUR;
        else if (origin == DRMP3_SEEK_END) whence = SEEK_END;
        return fseek(static_cast<LLFILE*>(pUserData), offset, whence) == 0 ? DRMP3_TRUE : DRMP3_FALSE;
    }

    drmp3_bool32 mp3_tell(void* pUserData, drmp3_int64* pCursor)
    {
        const long pos = ftell(static_cast<LLFILE*>(pUserData));
        if (pos < 0) return DRMP3_FALSE;
        *pCursor = (drmp3_int64)pos;
        return DRMP3_TRUE;
    }

    size_t flac_read(void* pUserData, void* pBufferOut, size_t bytesToRead)
    {
        return fread(pBufferOut, 1, bytesToRead, static_cast<LLFILE*>(pUserData));
    }

    drflac_bool32 flac_seek(void* pUserData, int offset, drflac_seek_origin origin)
    {
        int whence = SEEK_SET;
        if (origin == DRFLAC_SEEK_CUR) whence = SEEK_CUR;
        else if (origin == DRFLAC_SEEK_END) whence = SEEK_END;
        return fseek(static_cast<LLFILE*>(pUserData), offset, whence) == 0 ? DRFLAC_TRUE : DRFLAC_FALSE;
    }

    drflac_bool32 flac_tell(void* pUserData, drflac_int64* pCursor)
    {
        const long pos = ftell(static_cast<LLFILE*>(pUserData));
        if (pos < 0) return DRFLAC_FALSE;
        *pCursor = (drflac_int64)pos;
        return DRFLAC_TRUE;
    }

    size_t ogg_read(void* ptr, size_t size, size_t nmemb, void* datasource)
    {
        return fread(ptr, size, nmemb, static_cast<LLFILE*>(datasource));
    }

    int ogg_seek(void* datasource, ogg_int64_t offset, int whence)
    {
        return fseek(static_cast<LLFILE*>(datasource), (long)offset, whence);
    }

    long ogg_tell(void* datasource)
    {
        return ftell(static_cast<LLFILE*>(datasource));
    }

    int ogg_close(void*)
    {
        return 0; // caller closes LLFILE*
    }

    struct WavInfo
    {
        U16 format_tag = 0;      // 1 = PCM, 3 = IEEE float
        U16 channels = 0;
        U32 sample_rate = 0;
        U16 bits_per_sample = 0;
        U16 block_align = 0;
        U64 data_offset = 0;
        U64 data_size = 0;
        bool has_fmt = false;
        bool has_data = false;
    };

    S32 parse_wav_header(LLFILE* fp, WavInfo& info, std::string& error_msg)
    {
        fseek(fp, 0, SEEK_END);
        const long file_size_l = ftell(fp);
        if (file_size_l < 12)
        {
            error_msg = "SoundFileNotRIFF";
            return LLVORBISENC_WAV_FORMAT_ERR;
        }
        const U64 file_size = (U64)file_size_l;
        fseek(fp, 0, SEEK_SET);

        U8 riff[12] = {};
        if (fread(riff, 1, 12, fp) != 12 || memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0)
        {
            error_msg = "SoundFileNotRIFF";
            return LLVORBISENC_WAV_FORMAT_ERR;
        }

        U64 pos = 12;
        while (pos + 8 <= file_size)
        {
            if (fseek(fp, (long)pos, SEEK_SET) != 0) break;
            U8 hdr[8] = {};
            if (fread(hdr, 1, 8, fp) != 8) break;
            const U32 chunk_size = read_le32(hdr + 4);
            if ((U64)chunk_size > file_size - pos - 8)
            {
                // Tolerate truncated final data chunk if RIFF header over-reported size? No: reject invalid chunk.
                error_msg = "SoundFileInvalidChunkSize";
                return LLVORBISENC_CHUNK_SIZE_ERR;
            }
            if (memcmp(hdr, "fmt ", 4) == 0 && chunk_size >= 16)
            {
                std::vector<U8> fmt(chunk_size);
                if (fread(fmt.data(), 1, chunk_size, fp) != chunk_size)
                {
                    error_msg = "SoundFileInvalidHeader";
                    return LLVORBISENC_WAV_FORMAT_ERR;
                }
                const U16 tag = read_le16(fmt.data());
                info.channels = read_le16(fmt.data() + 2);
                info.sample_rate = read_le32(fmt.data() + 4);
                info.block_align = read_le16(fmt.data() + 12);
                info.bits_per_sample = read_le16(fmt.data() + 14);
                if (tag == 0xFFFE && chunk_size >= 40)
                {
                    static const U8 kSubPcm[16]   = { 0x01,0x00,0x00,0x00, 0x00,0x00,0x10,0x00, 0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71 };
                    static const U8 kSubFloat[16] = { 0x03,0x00,0x00,0x00, 0x00,0x00,0x10,0x00, 0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71 };
                    const U8* sub = fmt.data() + 24;
                    if (memcmp(sub, kSubPcm, 16) == 0) info.format_tag = 1;
                    else if (memcmp(sub, kSubFloat, 16) == 0) info.format_tag = 3;
                    else info.format_tag = 0;
                }
                else
                {
                    info.format_tag = tag;
                }
                info.has_fmt = true;
            }
            else if (memcmp(hdr, "data", 4) == 0)
            {
                info.data_offset = pos + 8;
                info.data_size = chunk_size;
                info.has_data = true;
            }
            // RIFF chunks are padded to even byte boundaries.
            pos += 8 + (U64)chunk_size + (chunk_size & 1u);
            if (info.has_fmt && info.has_data) break;
        }

        if (!info.has_fmt || (info.format_tag != 1 && info.format_tag != 3))
        {
            error_msg = "SoundFileNotPCM";
            return LLVORBISENC_PCM_FORMAT_ERR;
        }
        if (info.channels < 1 || info.channels > 8)
        {
            error_msg = "SoundFileInvalidChannelCount";
            return LLVORBISENC_MULTICHANNEL_ERR;
        }
        if (info.sample_rate < 8000 || info.sample_rate > 192000)
        {
            error_msg = "SoundFileInvalidSampleRate";
            return LLVORBISENC_UNSUPPORTED_SAMPLE_RATE;
        }
        const bool valid_bits = (info.format_tag == 1 && (info.bits_per_sample == 8 || info.bits_per_sample == 16 || info.bits_per_sample == 24 || info.bits_per_sample == 32))
                             || (info.format_tag == 3 && (info.bits_per_sample == 32 || info.bits_per_sample == 64));
        if (!valid_bits)
        {
            error_msg = "SoundFileInvalidWordSize";
            return LLVORBISENC_UNSUPPORTED_WORD_SIZE;
        }
        if (!info.has_data || info.data_size == 0 || info.block_align == 0)
        {
            error_msg = "SoundFileInvalidHeader";
            return LLVORBISENC_CLIP_TOO_LONG;
        }
        return LLVORBISENC_NOERR;
    }

    F32 wav_sample_to_float(const U8* p, U16 format_tag, U16 bits)
    {
        if (format_tag == 1)
        {
            switch (bits)
            {
            case 8:
                return ((F32)p[0] - 128.f) / 128.f;
            case 16:
            {
                const S16 v = (S16)read_le16(p);
                return (F32)v / 32768.f;
            }
            case 24:
            {
                S32 v = (S32)p[0] | ((S32)p[1] << 8) | ((S32)p[2] << 16);
                if (v & 0x00800000) v |= (S32)0xFF000000;
                return (F32)v / 8388608.f;
            }
            case 32:
            {
                const S32 v = (S32)read_le32(p);
                return (F32)((F64)v / 2147483648.0);
            }
            default:
                return 0.f;
            }
        }
        if (format_tag == 3)
        {
            if (bits == 32)
            {
                F32 v = 0.f;
                memcpy(&v, p, 4);
                return std::isfinite(v) ? llclamp(v, -1.f, 1.f) : 0.f;
            }
            if (bits == 64)
            {
                F64 v = 0.0;
                memcpy(&v, p, 8);
                return std::isfinite(v) ? llclamp((F32)v, -1.f, 1.f) : 0.f;
            }
        }
        return 0.f;
    }

    bool decode_to_mono_float(const std::string& in_fname,
                              AudioFormat fmt,
                              std::vector<F32>& out_mono,
                              U32& out_rate,
                              F32 max_seconds,
                              std::string& error_msg,
                              S32& error_code)
    {
        out_mono.clear();
        out_rate = LLVORBIS_CLIP_SAMPLE_RATE;
        LLFILE* fp = LLFile::fopen(in_fname, "rb");
        if (!fp)
        {
            error_msg = "CannotUploadSoundFile";
            error_code = LLVORBISENC_SOURCE_OPEN_ERR;
            return false;
        }

        if (fmt == AudioFormat::WAV)
        {
            WavInfo info;
            error_code = parse_wav_header(fp, info, error_msg);
            if (error_code != LLVORBISENC_NOERR)
            {
                LLFile::close(fp);
                return false;
            }
            const U64 frames = info.data_size / info.block_align;
            const F64 duration = (F64)frames / (F64)info.sample_rate;
            if (duration > (F64)max_seconds + 0.001)
            {
                LLFile::close(fp);
                error_msg = "SoundFileInvalidTooLong";
                error_code = LLVORBISENC_CLIP_TOO_LONG;
                return false;
            }
            out_rate = info.sample_rate;
            out_mono.reserve((size_t)frames);
            fseek(fp, (long)info.data_offset, SEEK_SET);
            const U32 bytes_per_sample = info.bits_per_sample / 8;
            const size_t chunk_frames = 4096;
            std::vector<U8> buf(chunk_frames * info.block_align);
            U64 remaining = frames;
            while (remaining > 0)
            {
                const size_t want = (size_t)std::min<U64>(remaining, chunk_frames);
                const size_t got_bytes = fread(buf.data(), 1, want * info.block_align, fp);
                const size_t got_frames = got_bytes / info.block_align;
                if (got_frames == 0) break;
                for (size_t f = 0; f < got_frames; ++f)
                {
                    F32 sum = 0.f;
                    const U8* fp_frame = buf.data() + f * info.block_align;
                    for (U16 c = 0; c < info.channels; ++c)
                    {
                        sum += wav_sample_to_float(fp_frame + c * bytes_per_sample, info.format_tag, info.bits_per_sample);
                    }
                    out_mono.push_back(llclamp(sum / (F32)info.channels, -1.f, 1.f));
                }
                remaining -= got_frames;
            }
            LLFile::close(fp);
            return !out_mono.empty();
        }

        if (fmt == AudioFormat::MP3)
        {
            drmp3 mp3;
            if (!drmp3_init(&mp3, mp3_read, mp3_seek, mp3_tell, nullptr, fp, nullptr))
            {
                LLFile::close(fp);
                error_msg = "SoundFileNotPCM";
                error_code = LLVORBISENC_WAV_FORMAT_ERR;
                return false;
            }
            if (mp3.channels < 1 || mp3.channels > 8)
            {
                drmp3_uninit(&mp3);
                LLFile::close(fp);
                error_msg = "SoundFileInvalidChannelCount";
                error_code = LLVORBISENC_MULTICHANNEL_ERR;
                return false;
            }
            if (mp3.sampleRate < 8000 || mp3.sampleRate > 192000)
            {
                drmp3_uninit(&mp3);
                LLFile::close(fp);
                error_msg = "SoundFileInvalidSampleRate";
                error_code = LLVORBISENC_UNSUPPORTED_SAMPLE_RATE;
                return false;
            }
            out_rate = mp3.sampleRate;
            const size_t max_frames = (size_t)std::ceil((F64)max_seconds * (F64)out_rate) + (size_t)(out_rate / 10);
            constexpr size_t CHUNK = 4096;
            std::vector<F32> interleaved(CHUNK * mp3.channels);
            for (;;)
            {
                const drmp3_uint64 got = drmp3_read_pcm_frames_f32(&mp3, CHUNK, interleaved.data());
                if (got == 0) break;
                if (out_mono.size() + (size_t)got > max_frames)
                {
                    drmp3_uninit(&mp3);
                    LLFile::close(fp);
                    out_mono.clear();
                    error_msg = "SoundFileInvalidTooLong";
                    error_code = LLVORBISENC_CLIP_TOO_LONG;
                    return false;
                }
                for (drmp3_uint64 f = 0; f < got; ++f)
                {
                    F32 sum = 0.f;
                    for (drmp3_uint32 c = 0; c < mp3.channels; ++c)
                    {
                        sum += interleaved[(size_t)f * mp3.channels + c];
                    }
                    out_mono.push_back(llclamp(sum / (F32)mp3.channels, -1.f, 1.f));
                }
            }
            drmp3_uninit(&mp3);
            LLFile::close(fp);
            if (out_mono.empty())
            {
                error_msg = "SoundFileInvalidHeader";
                error_code = LLVORBISENC_WAV_FORMAT_ERR;
                return false;
            }
            return true;
        }

        if (fmt == AudioFormat::FLAC)
        {
            drflac* flac = drflac_open(flac_read, flac_seek, flac_tell, fp, nullptr);
            if (!flac)
            {
                LLFile::close(fp);
                error_msg = "SoundFileNotPCM";
                error_code = LLVORBISENC_WAV_FORMAT_ERR;
                return false;
            }
            if (flac->channels < 1 || flac->channels > 8)
            {
                drflac_close(flac);
                LLFile::close(fp);
                error_msg = "SoundFileInvalidChannelCount";
                error_code = LLVORBISENC_MULTICHANNEL_ERR;
                return false;
            }
            if (flac->sampleRate < 8000 || flac->sampleRate > 192000)
            {
                drflac_close(flac);
                LLFile::close(fp);
                error_msg = "SoundFileInvalidSampleRate";
                error_code = LLVORBISENC_UNSUPPORTED_SAMPLE_RATE;
                return false;
            }
            out_rate = flac->sampleRate;
            if (flac->totalPCMFrameCount > 0 && (F64)flac->totalPCMFrameCount / (F64)out_rate > (F64)max_seconds + 0.001)
            {
                drflac_close(flac);
                LLFile::close(fp);
                error_msg = "SoundFileInvalidTooLong";
                error_code = LLVORBISENC_CLIP_TOO_LONG;
                return false;
            }
            const size_t max_frames = (size_t)std::ceil((F64)max_seconds * (F64)out_rate) + (size_t)(out_rate / 10);
            constexpr size_t CHUNK = 4096;
            std::vector<F32> interleaved(CHUNK * flac->channels);
            for (;;)
            {
                const drflac_uint64 got = drflac_read_pcm_frames_f32(flac, CHUNK, interleaved.data());
                if (got == 0) break;
                if (out_mono.size() + (size_t)got > max_frames)
                {
                    drflac_close(flac);
                    LLFile::close(fp);
                    out_mono.clear();
                    error_msg = "SoundFileInvalidTooLong";
                    error_code = LLVORBISENC_CLIP_TOO_LONG;
                    return false;
                }
                for (drflac_uint64 f = 0; f < got; ++f)
                {
                    F32 sum = 0.f;
                    for (drflac_uint32 c = 0; c < flac->channels; ++c)
                    {
                        sum += interleaved[(size_t)f * flac->channels + c];
                    }
                    out_mono.push_back(llclamp(sum / (F32)flac->channels, -1.f, 1.f));
                }
            }
            drflac_close(flac);
            LLFile::close(fp);
            if (out_mono.empty())
            {
                error_msg = "SoundFileInvalidHeader";
                error_code = LLVORBISENC_WAV_FORMAT_ERR;
                return false;
            }
            return true;
        }

        if (fmt == AudioFormat::OGG)
        {
            ov_callbacks cb = { ogg_read, ogg_seek, ogg_close, ogg_tell };
            OggVorbis_File vf;
            memset(&vf, 0, sizeof(vf));
            if (ov_open_callbacks(fp, &vf, nullptr, 0, cb) < 0)
            {
                LLFile::close(fp);
                error_msg = "SoundFileNotPCM";
                error_code = LLVORBISENC_WAV_FORMAT_ERR;
                return false;
            }
            vorbis_info* vi = ov_info(&vf, -1);
            if (!vi || vi->channels < 1 || vi->channels > 8)
            {
                ov_clear(&vf);
                LLFile::close(fp);
                error_msg = "SoundFileInvalidChannelCount";
                error_code = LLVORBISENC_MULTICHANNEL_ERR;
                return false;
            }
            if (vi->rate < 8000 || vi->rate > 192000)
            {
                ov_clear(&vf);
                LLFile::close(fp);
                error_msg = "SoundFileInvalidSampleRate";
                error_code = LLVORBISENC_UNSUPPORTED_SAMPLE_RATE;
                return false;
            }
            out_rate = (U32)vi->rate;
            const ogg_int64_t total = ov_pcm_total(&vf, -1);
            if (total > 0 && (F64)total / (F64)out_rate > (F64)max_seconds + 0.001)
            {
                ov_clear(&vf);
                LLFile::close(fp);
                error_msg = "SoundFileInvalidTooLong";
                error_code = LLVORBISENC_CLIP_TOO_LONG;
                return false;
            }
            const size_t max_frames = (size_t)std::ceil((F64)max_seconds * (F64)out_rate) + (size_t)(out_rate / 10);
            int current_section = 0;
            for (;;)
            {
                float** pcm = nullptr;
                const long got = ov_read_float(&vf, &pcm, 4096, &current_section);
                if (got <= 0) break;
                if (out_mono.size() + (size_t)got > max_frames)
                {
                    ov_clear(&vf);
                    LLFile::close(fp);
                    out_mono.clear();
                    error_msg = "SoundFileInvalidTooLong";
                    error_code = LLVORBISENC_CLIP_TOO_LONG;
                    return false;
                }
                const int ch = vi->channels;
                for (long f = 0; f < got; ++f)
                {
                    F32 sum = 0.f;
                    for (int c = 0; c < ch; ++c)
                    {
                        sum += pcm[c][f];
                    }
                    out_mono.push_back(llclamp(sum / (F32)ch, -1.f, 1.f));
                }
            }
            ov_clear(&vf);
            LLFile::close(fp);
            if (out_mono.empty())
            {
                error_msg = "SoundFileInvalidHeader";
                error_code = LLVORBISENC_WAV_FORMAT_ERR;
                return false;
            }
            return true;
        }

        LLFile::close(fp);
        error_msg = "SoundFileNotRIFF";
        error_code = LLVORBISENC_WAV_FORMAT_ERR;
        return false;
    }

    // Resample mono float audio cleanly to target_rate using Catmull-Rom interpolation
    // (with simple anti-aliasing box average when downsampling significantly).
    std::vector<F32> resample_mono(const std::vector<F32>& in, U32 in_rate, U32 out_rate)
    {
        if (in.empty() || in_rate == out_rate)
        {
            return in;
        }
        const F64 ratio = (F64)in_rate / (F64)out_rate;
        const size_t out_len = (size_t)std::max<S64>(1, (S64)std::llround((F64)in.size() / ratio));
        std::vector<F32> out(out_len);
        const size_t n = in.size();
        auto sample_at = [&](S64 idx) -> F32 {
            if (idx < 0) return in[0];
            if ((size_t)idx >= n) return in[n - 1];
            return in[(size_t)idx];
        };

        if (ratio > 1.05)
        {
            // Downsampling: average a small anti-aliasing window centered around src_pos.
            const F64 half_w = 0.5 * ratio;
            for (size_t i = 0; i < out_len; ++i)
            {
                const F64 center = (F64)i * ratio;
                const S64 lo = (S64)std::floor(center - half_w);
                const S64 hi = (S64)std::ceil(center + half_w);
                F64 sum = 0.0;
                F64 wsum = 0.0;
                for (S64 j = lo; j <= hi; ++j)
                {
                    const F64 d = std::fabs((F64)j - center);
                    const F64 w = std::max(0.0, 1.0 - d / (half_w + 1.0));
                    if (w > 0.0)
                    {
                        sum += (F64)sample_at(j) * w;
                        wsum += w;
                    }
                }
                out[i] = wsum > 0.0 ? llclamp((F32)(sum / wsum), -1.f, 1.f) : sample_at((S64)center);
            }
        }
        else
        {
            // Upsampling / slight ratio change: 4-tap Catmull-Rom cubic interpolation.
            for (size_t i = 0; i < out_len; ++i)
            {
                const F64 src = (F64)i * ratio;
                const S64 ix = (S64)std::floor(src);
                const F32 t = (F32)(src - (F64)ix);
                const F32 p0 = sample_at(ix - 1);
                const F32 p1 = sample_at(ix);
                const F32 p2 = sample_at(ix + 1);
                const F32 p3 = sample_at(ix + 2);
                const F32 t2 = t * t;
                const F32 t3 = t2 * t;
                const F32 v = 0.5f * ((2.f * p1)
                    + (-p0 + p2) * t
                    + (2.f * p0 - 5.f * p1 + 4.f * p2 - p3) * t2
                    + (-p0 + 3.f * p1 - 3.f * p2 + p3) * t3);
                out[i] = llclamp(v, -1.f, 1.f);
            }
        }
        return out;
    }
}

S32 check_for_invalid_wav_formats(const std::string& in_fname, std::string& error_msg, bool is_in_secondlife)
{
    error_msg.clear();
    const F32 max_time = is_in_secondlife ? LLVORBIS_CLIP_MAX_TIME : LLVORBIS_CLIP_MAX_TIME_OPENSIM;

    LLFILE* fp = LLFile::fopen(in_fname, "rb");
    if (!fp)
    {
        error_msg = "CannotUploadSoundFile";
        return LLVORBISENC_SOURCE_OPEN_ERR;
    }
    LLFile::close(fp);

    const AudioFormat fmt = detect_format(in_fname);
    if (fmt == AudioFormat::UNKNOWN)
    {
        error_msg = "SoundFileNotRIFF";
        return LLVORBISENC_WAV_FORMAT_ERR;
    }

    fp = LLFile::fopen(in_fname, "rb");
    if (!fp)
    {
        error_msg = "CannotUploadSoundFile";
        return LLVORBISENC_SOURCE_OPEN_ERR;
    }

    if (fmt == AudioFormat::WAV)
    {
        WavInfo info;
        const S32 rc = parse_wav_header(fp, info, error_msg);
        LLFile::close(fp);
        if (rc != LLVORBISENC_NOERR) return rc;
        const U64 frames = info.data_size / info.block_align;
        const F64 clip_length = (F64)frames / (F64)info.sample_rate;
        if (clip_length > (F64)max_time + 0.001)
        {
            error_msg = "SoundFileInvalidTooLong";
            return LLVORBISENC_CLIP_TOO_LONG;
        }
        return LLVORBISENC_NOERR;
    }

    if (fmt == AudioFormat::MP3)
    {
        drmp3 mp3;
        if (!drmp3_init(&mp3, mp3_read, mp3_seek, mp3_tell, nullptr, fp, nullptr))
        {
            LLFile::close(fp);
            error_msg = "SoundFileNotPCM";
            return LLVORBISENC_WAV_FORMAT_ERR;
        }
        const drmp3_uint32 ch = mp3.channels;
        const drmp3_uint32 sr = mp3.sampleRate;
        const drmp3_uint64 frames = drmp3_get_pcm_frame_count(&mp3);
        drmp3_uninit(&mp3);
        LLFile::close(fp);
        if (ch < 1 || ch > 8)
        {
            error_msg = "SoundFileInvalidChannelCount";
            return LLVORBISENC_MULTICHANNEL_ERR;
        }
        if (sr < 8000 || sr > 192000)
        {
            error_msg = "SoundFileInvalidSampleRate";
            return LLVORBISENC_UNSUPPORTED_SAMPLE_RATE;
        }
        if (frames > 0 && (F64)frames / (F64)sr > (F64)max_time + 0.001)
        {
            error_msg = "SoundFileInvalidTooLong";
            return LLVORBISENC_CLIP_TOO_LONG;
        }
        return LLVORBISENC_NOERR;
    }

    if (fmt == AudioFormat::FLAC)
    {
        drflac* flac = drflac_open(flac_read, flac_seek, flac_tell, fp, nullptr);
        if (!flac)
        {
            LLFile::close(fp);
            error_msg = "SoundFileNotPCM";
            return LLVORBISENC_WAV_FORMAT_ERR;
        }
        const drflac_uint32 ch = flac->channels;
        const drflac_uint32 sr = flac->sampleRate;
        const drflac_uint64 frames = flac->totalPCMFrameCount;
        drflac_close(flac);
        LLFile::close(fp);
        if (ch < 1 || ch > 8)
        {
            error_msg = "SoundFileInvalidChannelCount";
            return LLVORBISENC_MULTICHANNEL_ERR;
        }
        if (sr < 8000 || sr > 192000)
        {
            error_msg = "SoundFileInvalidSampleRate";
            return LLVORBISENC_UNSUPPORTED_SAMPLE_RATE;
        }
        if (frames > 0 && (F64)frames / (F64)sr > (F64)max_time + 0.001)
        {
            error_msg = "SoundFileInvalidTooLong";
            return LLVORBISENC_CLIP_TOO_LONG;
        }
        return LLVORBISENC_NOERR;
    }

    if (fmt == AudioFormat::OGG)
    {
        ov_callbacks cb = { ogg_read, ogg_seek, ogg_close, ogg_tell };
        OggVorbis_File vf;
        memset(&vf, 0, sizeof(vf));
        if (ov_open_callbacks(fp, &vf, nullptr, 0, cb) < 0)
        {
            LLFile::close(fp);
            error_msg = "SoundFileNotPCM";
            return LLVORBISENC_WAV_FORMAT_ERR;
        }
        vorbis_info* vi = ov_info(&vf, -1);
        const ogg_int64_t frames = ov_pcm_total(&vf, -1);
        const int ch = vi ? vi->channels : 0;
        const long sr = vi ? vi->rate : 0;
        ov_clear(&vf);
        LLFile::close(fp);
        if (ch < 1 || ch > 8)
        {
            error_msg = "SoundFileInvalidChannelCount";
            return LLVORBISENC_MULTICHANNEL_ERR;
        }
        if (sr < 8000 || sr > 192000)
        {
            error_msg = "SoundFileInvalidSampleRate";
            return LLVORBISENC_UNSUPPORTED_SAMPLE_RATE;
        }
        if (frames > 0 && (F64)frames / (F64)sr > (F64)max_time + 0.001)
        {
            error_msg = "SoundFileInvalidTooLong";
            return LLVORBISENC_CLIP_TOO_LONG;
        }
        return LLVORBISENC_NOERR;
    }

    LLFile::close(fp);
    error_msg = "SoundFileNotRIFF";
    return LLVORBISENC_WAV_FORMAT_ERR;
}

S32 encode_vorbis_file(const std::string& in_fname, const std::string& out_fname, bool is_in_secondlife)
{
    std::string error_msg;
    S32 format_error = check_for_invalid_wav_formats(in_fname, error_msg, is_in_secondlife);
    if (format_error != LLVORBISENC_NOERR)
    {
        LL_WARNS() << error_msg << ": " << in_fname << LL_ENDL;
        return format_error;
    }

    const F32 max_time = is_in_secondlife ? LLVORBIS_CLIP_MAX_TIME : LLVORBIS_CLIP_MAX_TIME_OPENSIM;
    const AudioFormat fmt = detect_format(in_fname);
    std::vector<F32> mono;
    U32 in_rate = LLVORBIS_CLIP_SAMPLE_RATE;
    if (!decode_to_mono_float(in_fname, fmt, mono, in_rate, max_time, error_msg, format_error))
    {
        LL_WARNS() << error_msg << ": " << in_fname << LL_ENDL;
        return format_error != LLVORBISENC_NOERR ? format_error : LLVORBISENC_WAV_FORMAT_ERR;
    }

    if (in_rate != LLVORBIS_CLIP_SAMPLE_RATE)
    {
        mono = resample_mono(mono, in_rate, LLVORBIS_CLIP_SAMPLE_RATE);
    }

    LLAPRFile outfile;
    outfile.open(out_fname, LL_APR_WPB);
    if (!outfile.getFileHandle())
    {
        LL_WARNS() << "Couldn't open temporary ogg file for writing: " << out_fname << LL_ENDL;
        return LLVORBISENC_DEST_OPEN_ERR;
    }

    ogg_stream_state os;
    ogg_page         og;
    ogg_packet       op;
    vorbis_info      vi;
    vorbis_comment   vc;
    vorbis_dsp_state vd;
    vorbis_block     vb;

    vorbis_info_init(&vi);
    // Keep SL's exact quality=0.05; on Wolf Territories / OpenSim use q=0.4 (~128 kbps VBR) for crisp music.
    const F32 quality = is_in_secondlife ? 0.05f : 0.4f;
    if (vorbis_encode_init_vbr(&vi, 1, LLVORBIS_CLIP_SAMPLE_RATE, quality))
    {
        LL_WARNS() << "unable to initialize vorbis codec at quality " << quality << LL_ENDL;
        vorbis_info_clear(&vi);
        return LLVORBISENC_DEST_OPEN_ERR;
    }

    vorbis_comment_init(&vc);
    vorbis_analysis_init(&vd, &vi);
    vorbis_block_init(&vd, &vb);
    ogg_stream_init(&os, ll_rand());

    {
        ogg_packet header;
        ogg_packet header_comm;
        ogg_packet header_code;
        vorbis_analysis_headerout(&vd, &vc, &header, &header_comm, &header_code);
        ogg_stream_packetin(&os, &header);
        ogg_stream_packetin(&os, &header_comm);
        ogg_stream_packetin(&os, &header_code);
        while (ogg_stream_flush(&os, &og) != 0)
        {
            outfile.write(og.header, og.header_len);
            outfile.write(og.body, og.body_len);
        }
    }

    constexpr size_t CHUNK = 1024;
    size_t pos = 0;
    int eos = 0;
    while (!eos)
    {
        if (pos >= mono.size())
        {
            vorbis_analysis_wrote(&vd, 0);
        }
        else
        {
            const size_t n = std::min(CHUNK, mono.size() - pos);
            float** buffer = vorbis_analysis_buffer(&vd, (int)n);
            memcpy(buffer[0], mono.data() + pos, n * sizeof(F32));
            pos += n;
            vorbis_analysis_wrote(&vd, (int)n);
        }

        while (vorbis_analysis_blockout(&vd, &vb) == 1)
        {
            vorbis_analysis(&vb, nullptr);
            vorbis_bitrate_addblock(&vb);
            while (vorbis_bitrate_flushpacket(&vd, &op))
            {
                ogg_stream_packetin(&os, &op);
                while (!eos)
                {
                    if (ogg_stream_pageout(&os, &og) == 0) break;
                    outfile.write(og.header, og.header_len);
                    outfile.write(og.body, og.body_len);
                    if (ogg_page_eos(&og)) eos = 1;
                }
            }
        }
    }

    ogg_stream_clear(&os);
    vorbis_block_clear(&vb);
    vorbis_dsp_clear(&vd);
    vorbis_comment_clear(&vc);
    vorbis_info_clear(&vi);

    LL_INFOS() << "Vorbis encoding done (" << in_rate << " Hz -> " << LLVORBIS_CLIP_SAMPLE_RATE
               << " Hz, q=" << quality << ", " << mono.size() << " samples)." << LL_ENDL;
    return LLVORBISENC_NOERR;
}
