/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* mfdecoder: a Media Foundation media source for MP4/MOV (H.264 + AAC) built on FFmpeg, for Wine
 * builds that have no GStreamer/FFmpeg on the host side (such as prospero-win on the PS5).
 *
 * Wine's source resolver falls back to the class {317df618-5e5a-468a-9f15-d827a9a08162} (its
 * GStreamer byte stream handler) for any byte stream no registered handler can open. This DLL is
 * registered under that class ID. Its media source demuxes and decodes with FFmpeg and hands out
 * uncompressed frames (NV12, YV12, IYUV, I420, YUY2, RGB32, ARGB32) and PCM audio (float or 16-bit),
 * so the source reader needs no decoder transform.
 *
 * Set the environment variable MFDECODER_LOG to a file path to get a log.
 *
 * Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
 *
 * This library is free software; you can redistribute it and/or modify it under the terms of
 * the GNU Lesser General Public License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 * This library is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU Lesser General Public License (LICENSE) for more details.
 *
 * mfdecoder.dll links FFmpeg n7.1.1 statically (LGPL-2.1-or-later; see LICENSES/ffmpeg and
 * mfdecoder/build-ffmpeg.sh, which builds it). */
#define COBJMACROS
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <stdio.h>
#include <stdarg.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/opt.h>
#include <libavutil/imgutils.h>

DEFINE_GUID(MY_GUID_NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
#undef GUID_NULL
#define GUID_NULL MY_GUID_NULL
DEFINE_GUID(CLSID_FallbackByteStreamHandler, 0x317df618, 0x5e5a, 0x468a, 0x9f, 0x15, 0xd8, 0x27, 0xa9, 0xa0, 0x81, 0x62);

/* ---------------------------------------------------------------- logging */
static CRITICAL_SECTION log_cs;
static char log_path[MAX_PATH];

static void lg(const char *fmt, ...)
{
    FILE *f;
    va_list ap;
    if (!log_path[0]) return;
    EnterCriticalSection(&log_cs);
    if ((f = fopen(log_path, "a")))
    {
        fprintf(f, "[%5lu %04lx] ", GetTickCount() % 100000, GetCurrentThreadId());
        va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
        fputc('\n', f);
        fclose(f);
    }
    LeaveCriticalSection(&log_cs);
}

static void av_log_cb(void *avcl, int level, const char *fmt, va_list vl)
{
    char line[1024];
    if (level > AV_LOG_WARNING || !log_path[0]) return;
    vsnprintf(line, sizeof(line), fmt, vl);
    line[strcspn(line, "\n")] = 0;
    lg("ffmpeg: %s", line);
}

static LONG object_count;

/* ---------------------------------------------------------------- formats */
enum vfmt { VF_NV12, VF_YV12, VF_IYUV, VF_I420, VF_YUY2, VF_RGB32, VF_ARGB32, VF_COUNT };
static const GUID *const vfmt_guid[VF_COUNT] = {
    &MFVideoFormat_NV12, &MFVideoFormat_YV12, &MFVideoFormat_IYUV, &MFVideoFormat_I420,
    &MFVideoFormat_YUY2, &MFVideoFormat_RGB32, &MFVideoFormat_ARGB32 };
static const char *const vfmt_name[VF_COUNT] = { "NV12", "YV12", "IYUV", "I420", "YUY2", "RGB32", "ARGB32" };

enum afmt { AF_FLOAT, AF_PCM16, AF_COUNT };

/* ---------------------------------------------------------------- objects */
struct packet_node { AVPacket *pkt; struct packet_node *next; };

struct source;

struct stream
{
    IMFMediaStream IMFMediaStream_iface;
    struct source *source;
    IMFMediaEventQueue *queue;
    IMFStreamDescriptor *descriptor;
    int index;                   /* FFmpeg stream index */
    BOOL video;
    BOOL selected, started_once, eos, flushed;
    AVCodecContext *dec;
    struct packet_node *pkt_head, *pkt_tail;
    /* requests (guarded by source->req_cs) */
    IUnknown **tokens;
    int ntokens, cap_tokens;
    /* output */
    int out_fmt;                 /* enum vfmt / enum afmt */
    struct SwsContext *sws;
    SwrContext *swr;
    int sws_src_fmt;
    LONGLONG skip_until;         /* drop frames ending before this time (100 ns) after a seek */
    BOOL discontinuity;
    LONGLONG next_audio_time;
    int nrequests, nsamples;
};

enum state { ST_STOPPED, ST_PAUSED, ST_RUNNING, ST_SHUTDOWN };

struct source
{
    IMFMediaSource IMFMediaSource_iface;
    LONG refcount;
    IMFMediaEventQueue *queue;
    IMFPresentationDescriptor *pd;
    IMFByteStream *bytestream;
    AVFormatContext *fc;
    AVIOContext *avio;
    struct stream *streams[2];
    int nstreams;
    int width, height;
    AVRational fps;
    BOOL bt601, full_range;
    LONGLONG duration;
    enum state state;
    CRITICAL_SECTION cs;        /* FFmpeg state, state changes */
    CRITICAL_SECTION req_cs;    /* request lists */
    HANDLE wake, thread;
    BOOL quit;
    BOOL eop_sent;
};

static inline struct source *impl_from_IMFMediaSource(IMFMediaSource *iface)
{ return CONTAINING_RECORD(iface, struct source, IMFMediaSource_iface); }
static inline struct stream *impl_from_IMFMediaStream(IMFMediaStream *iface)
{ return CONTAINING_RECORD(iface, struct stream, IMFMediaStream_iface); }

/* ---------------------------------------------------------------- AVIO over IMFByteStream */
static int bs_read(void *opaque, uint8_t *buf, int size)
{
    struct source *s = opaque;
    ULONG read = 0;
    HRESULT hr = IMFByteStream_Read(s->bytestream, buf, size, &read);
    if (FAILED(hr)) { lg("bytestream read failed %#lx", hr); return AVERROR(EIO); }
    return read ? (int)read : AVERROR_EOF;
}

static int64_t bs_seek(void *opaque, int64_t offset, int whence)
{
    struct source *s = opaque;
    QWORD pos = 0, len = 0;
    whence &= ~AVSEEK_FORCE;
    if (whence == AVSEEK_SIZE)
        return SUCCEEDED(IMFByteStream_GetLength(s->bytestream, &len)) ? (int64_t)len : -1;
    if (whence == SEEK_CUR) { IMFByteStream_GetCurrentPosition(s->bytestream, &pos); offset += pos; }
    else if (whence == SEEK_END) { if (FAILED(IMFByteStream_GetLength(s->bytestream, &len))) return -1; offset += len; }
    if (FAILED(IMFByteStream_SetCurrentPosition(s->bytestream, offset))) return -1;
    return offset;
}

/* ---------------------------------------------------------------- media types */
static HRESULT make_video_type(struct source *s, int f, IMFMediaType **out)
{
    IMFMediaType *t;
    UINT32 stride, size;
    HRESULT hr;
    int w = s->width, h = s->height;

    switch (f)
    {
    case VF_YUY2: stride = w * 2; size = stride * h; break;
    case VF_RGB32: case VF_ARGB32: stride = w * 4; size = stride * h; break;
    default: stride = w; size = w * h + 2 * ((w + 1) / 2) * ((h + 1) / 2); break;
    }
    if (FAILED(hr = MFCreateMediaType(&t))) return hr;
    IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, vfmt_guid[f]);
    IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, ((UINT64)w << 32) | h);
    IMFMediaType_SetUINT64(t, &MF_MT_FRAME_RATE, ((UINT64)s->fps.num << 32) | s->fps.den);
    IMFMediaType_SetUINT64(t, &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)1 << 32) | 1);
    IMFMediaType_SetUINT32(t, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    IMFMediaType_SetUINT32(t, &MF_MT_ALL_SAMPLES_INDEPENDENT, 1);
    IMFMediaType_SetUINT32(t, &MF_MT_FIXED_SIZE_SAMPLES, 1);
    IMFMediaType_SetUINT32(t, &MF_MT_DEFAULT_STRIDE, stride);
    IMFMediaType_SetUINT32(t, &MF_MT_SAMPLE_SIZE, size);
    IMFMediaType_SetUINT32(t, &MF_MT_VIDEO_PRIMARIES, s->bt601 ? MFVideoPrimaries_SMPTE170M : MFVideoPrimaries_BT709);
    IMFMediaType_SetUINT32(t, &MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    IMFMediaType_SetUINT32(t, &MF_MT_YUV_MATRIX, s->bt601 ? MFVideoTransferMatrix_BT601 : MFVideoTransferMatrix_BT709);
    IMFMediaType_SetUINT32(t, &MF_MT_VIDEO_NOMINAL_RANGE, s->full_range ? MFNominalRange_0_255 : MFNominalRange_16_235);
    *out = t;
    return S_OK;
}

static HRESULT make_audio_type(AVCodecParameters *par, int f, IMFMediaType **out)
{
    IMFMediaType *t;
    UINT32 ch = par->ch_layout.nb_channels, rate = par->sample_rate;
    UINT32 bits = f == AF_FLOAT ? 32 : 16;
    HRESULT hr;
    if (FAILED(hr = MFCreateMediaType(&t))) return hr;
    IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, f == AF_FLOAT ? &MFAudioFormat_Float : &MFAudioFormat_PCM);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_NUM_CHANNELS, ch);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BITS_PER_SAMPLE, bits);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BLOCK_ALIGNMENT, ch * bits / 8);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * ch * bits / 8);
    IMFMediaType_SetUINT32(t, &MF_MT_ALL_SAMPLES_INDEPENDENT, 1);
    *out = t;
    return S_OK;
}

/* which of our formats did the reader pick for this stream */
static void read_current_type(struct stream *st)
{
    IMFMediaTypeHandler *h;
    IMFMediaType *t;
    GUID sub;
    int i;

    if (FAILED(IMFStreamDescriptor_GetMediaTypeHandler(st->descriptor, &h))) return;
    if (SUCCEEDED(IMFMediaTypeHandler_GetCurrentMediaType(h, &t)))
    {
        if (SUCCEEDED(IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &sub)))
        {
            if (st->video)
            {
                for (i = 0; i < VF_COUNT; ++i)
                    if (IsEqualGUID(&sub, vfmt_guid[i])) { st->out_fmt = i; break; }
            }
            else
                st->out_fmt = IsEqualGUID(&sub, &MFAudioFormat_Float) ? AF_FLOAT : AF_PCM16;
        }
        IMFMediaType_Release(t);
    }
    IMFMediaTypeHandler_Release(h);
    lg("stream %d output %s", st->index, st->video ? vfmt_name[st->out_fmt] : (st->out_fmt == AF_FLOAT ? "float" : "pcm16"));
}

/* ---------------------------------------------------------------- demux / decode */
static void packet_queue_clear(struct stream *st)
{
    while (st->pkt_head)
    {
        struct packet_node *n = st->pkt_head;
        st->pkt_head = n->next;
        av_packet_free(&n->pkt);
        free(n);
    }
    st->pkt_tail = NULL;
}

static struct stream *stream_for_index(struct source *s, int index)
{
    int i;
    for (i = 0; i < s->nstreams; ++i)
        if (s->streams[i]->index == index) return s->streams[i];
    return NULL;
}

/* next packet for stream st; others are queued for their streams. Returns 0, or AVERROR_EOF */
static int next_packet(struct source *s, struct stream *st, AVPacket **out)
{
    for (;;)
    {
        AVPacket *pkt;
        struct stream *other;
        int ret;

        if (st->pkt_head)
        {
            struct packet_node *n = st->pkt_head;
            if (!(st->pkt_head = n->next)) st->pkt_tail = NULL;
            *out = n->pkt;
            free(n);
            return 0;
        }
        pkt = av_packet_alloc();
        if ((ret = av_read_frame(s->fc, pkt)) < 0)
        {
            av_packet_free(&pkt);
            return ret == AVERROR_EOF ? ret : AVERROR_EOF;
        }
        if (pkt->stream_index == st->index) { *out = pkt; return 0; }
        other = stream_for_index(s, pkt->stream_index);
        if (other && other->selected && !other->eos)
        {
            struct packet_node *n = malloc(sizeof(*n));
            n->pkt = pkt; n->next = NULL;
            if (other->pkt_tail) other->pkt_tail->next = n; else other->pkt_head = n;
            other->pkt_tail = n;
        }
        else av_packet_free(&pkt);
    }
}

/* decodes the next frame of st. Returns 0, or AVERROR_EOF at the end */
static int decode_frame(struct source *s, struct stream *st, AVFrame *frame)
{
    for (;;)
    {
        AVPacket *pkt;
        int ret = avcodec_receive_frame(st->dec, frame);
        if (ret == 0) return 0;
        if (ret == AVERROR_EOF) return ret;
        if (ret != AVERROR(EAGAIN)) { lg("receive_frame %d", ret); return AVERROR_EOF; }
        if (st->flushed) return AVERROR_EOF;
        if (next_packet(s, st, &pkt) < 0)
        {
            avcodec_send_packet(st->dec, NULL);
            st->flushed = TRUE;
            continue;
        }
        ret = avcodec_send_packet(st->dec, pkt);
        av_packet_free(&pkt);
        if (ret < 0 && ret != AVERROR(EAGAIN)) lg("send_packet %d (skipped)", ret);
    }
}

static LONGLONG frame_time(struct source *s, struct stream *st, AVFrame *f)
{
    AVStream *as = s->fc->streams[st->index];
    int64_t pts = f->best_effort_timestamp;
    if (pts == AV_NOPTS_VALUE) pts = f->pts;
    if (pts == AV_NOPTS_VALUE) return -1;
    if (as->start_time != AV_NOPTS_VALUE) pts -= as->start_time;
    return av_rescale_q(pts, as->time_base, (AVRational){1, 10000000});
}

static HRESULT video_sample(struct source *s, struct stream *st, AVFrame *f, IMFSample **out)
{
    static const int sws_fmt[VF_COUNT] = { AV_PIX_FMT_NV12, AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUV420P,
        AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUYV422, AV_PIX_FMT_BGR0, AV_PIX_FMT_BGRA };
    int w = s->width, h = s->height, cw = (w + 1) / 2, ch = (h + 1) / 2;
    uint8_t *dst[4] = {0}; int ls[4] = {0};
    IMFMediaBuffer *buf; IMFSample *sample; BYTE *p; DWORD size;
    HRESULT hr;

    static const DWORD fourcc[VF_COUNT] = { MAKEFOURCC('N','V','1','2'), MAKEFOURCC('Y','V','1','2'),
        MAKEFOURCC('I','Y','U','V'), MAKEFOURCC('I','4','2','0'), MAKEFOURCC('Y','U','Y','2'), 22 /* X8R8G8B8 */, 21 /* A8R8G8B8 */ };
    IMF2DBuffer *b2;
    LONG pitch;

    /* a 2D buffer: Unity reads frames through IMF2DBuffer(2) */
    if (FAILED(hr = MFCreate2DMediaBuffer(w, h, fourcc[st->out_fmt], FALSE, &buf))) { lg("MFCreate2DMediaBuffer %#lx", hr); return hr; }
    if (FAILED(hr = IMFMediaBuffer_QueryInterface(buf, &IID_IMF2DBuffer, (void **)&b2))) { IMFMediaBuffer_Release(buf); return hr; }
    if (FAILED(hr = IMF2DBuffer_Lock2D(b2, &p, &pitch))) { IMF2DBuffer_Release(b2); IMFMediaBuffer_Release(buf); return hr; }
    if (!st->nsamples) lg("2D buffer pitch %ld", pitch);
    switch (st->out_fmt)
    {
    case VF_NV12: dst[0] = p; ls[0] = pitch; dst[1] = p + pitch * h; ls[1] = pitch; break;
    case VF_YV12: dst[0] = p; ls[0] = pitch; dst[2] = p + pitch * h; dst[1] = dst[2] + (pitch / 2) * ch; ls[1] = ls[2] = pitch / 2; break;
    case VF_IYUV: case VF_I420: dst[0] = p; ls[0] = pitch; dst[1] = p + pitch * h; dst[2] = dst[1] + (pitch / 2) * ch; ls[1] = ls[2] = pitch / 2; break;
    default: dst[0] = p; ls[0] = pitch; break;
    }
    (void)cw;
    if (!st->sws || st->sws_src_fmt != f->format)
    {
        int cs = f->colorspace == AVCOL_SPC_BT470BG || f->colorspace == AVCOL_SPC_SMPTE170M ? SWS_CS_ITU601 : SWS_CS_ITU709;
        sws_freeContext(st->sws);
        st->sws = sws_getContext(f->width, f->height, f->format, w, h, sws_fmt[st->out_fmt],
                                 SWS_BILINEAR | SWS_ACCURATE_RND, NULL, NULL, NULL);
        st->sws_src_fmt = f->format;
        if (st->sws)
            sws_setColorspaceDetails(st->sws, sws_getCoefficients(cs), f->color_range == AVCOL_RANGE_JPEG,
                                     sws_getCoefficients(cs), f->color_range == AVCOL_RANGE_JPEG, 0, 1 << 16, 1 << 16);
    }
    if (st->sws) sws_scale(st->sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, dst, ls);
    IMF2DBuffer_Unlock2D(b2);
    IMF2DBuffer_Release(b2);
    if (SUCCEEDED(IMFMediaBuffer_GetMaxLength(buf, &size))) IMFMediaBuffer_SetCurrentLength(buf, size);

    MFCreateSample(&sample);
    IMFSample_AddBuffer(sample, buf);
    IMFMediaBuffer_Release(buf);
    *out = sample;
    return S_OK;
}

static HRESULT audio_sample(struct source *s, struct stream *st, AVFrame *f, IMFSample **out)
{
    int ch = f->ch_layout.nb_channels, bps = st->out_fmt == AF_FLOAT ? 4 : 2;
    enum AVSampleFormat ofmt = st->out_fmt == AF_FLOAT ? AV_SAMPLE_FMT_FLT : AV_SAMPLE_FMT_S16;
    IMFMediaBuffer *buf; IMFSample *sample; BYTE *p;
    int n, cap;
    HRESULT hr;

    if (!st->swr)
    {
        swr_alloc_set_opts2(&st->swr, &f->ch_layout, ofmt, f->sample_rate,
                            &f->ch_layout, f->format, f->sample_rate, 0, NULL);
        if (!st->swr || swr_init(st->swr) < 0) { lg("swr init failed"); return E_FAIL; }
    }
    cap = f->nb_samples + 64;
    if (FAILED(hr = MFCreateMemoryBuffer(cap * ch * bps, &buf))) return hr;
    IMFMediaBuffer_Lock(buf, &p, NULL, NULL);
    n = swr_convert(st->swr, &p, cap, (const uint8_t **)f->extended_data, f->nb_samples);
    IMFMediaBuffer_Unlock(buf);
    if (n < 0) n = 0;
    IMFMediaBuffer_SetCurrentLength(buf, n * ch * bps);
    MFCreateSample(&sample);
    IMFSample_AddBuffer(sample, buf);
    IMFMediaBuffer_Release(buf);
    *out = sample;
    return S_OK;
}

/* produces the next sample of st, or S_FALSE at the end of the stream. Called with s->cs held. */
static HRESULT produce_sample(struct source *s, struct stream *st, IMFSample **out)
{
    AVFrame *f = av_frame_alloc();
    HRESULT hr = S_FALSE;

    while (decode_frame(s, st, f) == 0)
    {
        LONGLONG t = frame_time(s, st, f), d;
        if (st->video)
        {
            d = f->duration > 0 ? av_rescale_q(f->duration, s->fc->streams[st->index]->time_base, (AVRational){1, 10000000})
                                : av_rescale(10000000, s->fps.den, s->fps.num);
        }
        else
        {
            d = av_rescale(f->nb_samples, 10000000, f->sample_rate);
            if (t < 0) t = st->next_audio_time;
            st->next_audio_time = t + d;
        }
        if (t >= 0 && t + d <= st->skip_until) { av_frame_unref(f); continue; }
        st->skip_until = 0;
        hr = st->video ? video_sample(s, st, f, out) : audio_sample(s, st, f, out);
        if (SUCCEEDED(hr))
        {
            IMFSample_SetSampleTime(*out, t < 0 ? 0 : t);
            IMFSample_SetSampleDuration(*out, d);
            IMFSample_SetUINT32(*out, &MFSampleExtension_CleanPoint, 1);
            if (st->discontinuity) { IMFSample_SetUINT32(*out, &MFSampleExtension_Discontinuity, 1); st->discontinuity = FALSE; }
        }
        break;
    }
    av_frame_free(&f);
    return hr;
}

static void seek_to(struct source *s, LONGLONG pos)
{
    int i, ret;
    ret = avformat_seek_file(s->fc, -1, INT64_MIN, pos / 10, pos / 10, 0);
    if (ret < 0) ret = av_seek_frame(s->fc, -1, pos / 10, AVSEEK_FLAG_BACKWARD);
    lg("seek to %lld ms: %d", pos / 10000, ret);
    for (i = 0; i < s->nstreams; ++i)
    {
        struct stream *st = s->streams[i];
        avcodec_flush_buffers(st->dec);
        packet_queue_clear(st);
        st->flushed = st->eos = FALSE;
        st->skip_until = pos;
        st->discontinuity = TRUE;
        st->next_audio_time = pos;
        if (st->swr) { swr_free(&st->swr); }
    }
    s->eop_sent = FALSE;
}

/* ---------------------------------------------------------------- worker thread */
static IUnknown *take_token(struct source *s, struct stream **which)
{
    static int rr;
    IUnknown *token = NULL;
    int i;

    EnterCriticalSection(&s->req_cs);
    *which = NULL;
    if (s->state == ST_RUNNING)
    {
        for (i = 0; i < s->nstreams; ++i)
        {
            struct stream *st = s->streams[(rr + i) % s->nstreams];
            if (st->ntokens)
            {
                token = st->tokens[0];
                memmove(st->tokens, st->tokens + 1, --st->ntokens * sizeof(*st->tokens));
                *which = st;
                rr = (rr + i + 1) % s->nstreams;
                break;
            }
        }
    }
    LeaveCriticalSection(&s->req_cs);
    return token;
}

static void drop_tokens(struct source *s, struct stream *st)
{
    EnterCriticalSection(&s->req_cs);
    while (st->ntokens) { IUnknown *t = st->tokens[--st->ntokens]; if (t) IUnknown_Release(t); }
    LeaveCriticalSection(&s->req_cs);
}

static DWORD WINAPI worker(void *arg)
{
    struct source *s = arg;

    while (!s->quit)
    {
        struct stream *st;
        IUnknown *token;

        WaitForSingleObject(s->wake, INFINITE);
        while (!s->quit)
        {
            IMFSample *sample = NULL;
            HRESULT hr;
            int i;
            BOOL all_eos = TRUE;

            EnterCriticalSection(&s->cs);
            token = take_token(s, &st);
            if (!st) { LeaveCriticalSection(&s->cs); break; }

            if (st->eos) hr = S_FALSE;
            else hr = produce_sample(s, st, &sample);

            if (hr == S_OK)
            {
                if (token) IMFSample_SetUnknown(sample, &MFSampleExtension_Token, token);
                if (st->nsamples++ < 3 || st->nsamples % 240 == 0)
                {
                    LONGLONG t = 0; IMFSample_GetSampleTime(sample, &t);
                    lg("sample %d of stream %d at %lld ms", st->nsamples, st->index, t / 10000);
                }
                IMFMediaEventQueue_QueueEventParamUnk(st->queue, MEMediaSample, &GUID_NULL, S_OK, (IUnknown *)sample);
                IMFSample_Release(sample);
            }
            else if (!st->eos)
            {
                lg("stream %d: end (%#lx)", st->index, hr);
                st->eos = TRUE;
                IMFMediaEventQueue_QueueEventParamVar(st->queue, MEEndOfStream, &GUID_NULL, S_OK, NULL);
                for (i = 0; i < s->nstreams; ++i)
                    if (s->streams[i]->selected && !s->streams[i]->eos) all_eos = FALSE;
                if (all_eos && !s->eop_sent)
                {
                    s->eop_sent = TRUE;
                    IMFMediaEventQueue_QueueEventParamVar(s->queue, MEEndOfPresentation, &GUID_NULL, S_OK, NULL);
                }
            }
            if (token) IUnknown_Release(token);
            LeaveCriticalSection(&s->cs);
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- IMFMediaStream */
static HRESULT WINAPI stream_QueryInterface(IMFMediaStream *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IMFMediaStream) || IsEqualIID(riid, &IID_IMFMediaEventGenerator) || IsEqualIID(riid, &IID_IUnknown))
    {
        *out = iface;
        IMFMediaStream_AddRef(iface);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

/* a stream is part of its source: it shares the source's reference count */
static ULONG WINAPI stream_AddRef(IMFMediaStream *iface)
{ return IMFMediaSource_AddRef(&impl_from_IMFMediaStream(iface)->source->IMFMediaSource_iface); }
static ULONG WINAPI stream_Release(IMFMediaStream *iface)
{ return IMFMediaSource_Release(&impl_from_IMFMediaStream(iface)->source->IMFMediaSource_iface); }

static HRESULT WINAPI stream_GetEvent(IMFMediaStream *iface, DWORD flags, IMFMediaEvent **event)
{ return IMFMediaEventQueue_GetEvent(impl_from_IMFMediaStream(iface)->queue, flags, event); }
static HRESULT WINAPI stream_BeginGetEvent(IMFMediaStream *iface, IMFAsyncCallback *cb, IUnknown *state)
{ return IMFMediaEventQueue_BeginGetEvent(impl_from_IMFMediaStream(iface)->queue, cb, state); }
static HRESULT WINAPI stream_EndGetEvent(IMFMediaStream *iface, IMFAsyncResult *result, IMFMediaEvent **event)
{ return IMFMediaEventQueue_EndGetEvent(impl_from_IMFMediaStream(iface)->queue, result, event); }
static HRESULT WINAPI stream_QueueEvent(IMFMediaStream *iface, MediaEventType type, REFGUID ext, HRESULT hr, const PROPVARIANT *value)
{ return IMFMediaEventQueue_QueueEventParamVar(impl_from_IMFMediaStream(iface)->queue, type, ext, hr, value); }

static HRESULT WINAPI stream_GetMediaSource(IMFMediaStream *iface, IMFMediaSource **source)
{
    struct stream *st = impl_from_IMFMediaStream(iface);
    if (st->source->state == ST_SHUTDOWN) return MF_E_SHUTDOWN;
    *source = &st->source->IMFMediaSource_iface;
    IMFMediaSource_AddRef(*source);
    return S_OK;
}

static HRESULT WINAPI stream_GetStreamDescriptor(IMFMediaStream *iface, IMFStreamDescriptor **sd)
{
    struct stream *st = impl_from_IMFMediaStream(iface);
    if (st->source->state == ST_SHUTDOWN) return MF_E_SHUTDOWN;
    *sd = st->descriptor;
    IMFStreamDescriptor_AddRef(*sd);
    return S_OK;
}

static HRESULT WINAPI stream_RequestSample(IMFMediaStream *iface, IUnknown *token)
{
    struct stream *st = impl_from_IMFMediaStream(iface);
    struct source *s = st->source;
    HRESULT hr = S_OK;

    EnterCriticalSection(&s->req_cs);
    if (s->state == ST_SHUTDOWN) hr = MF_E_SHUTDOWN;
    else if (s->state == ST_STOPPED) hr = MF_E_MEDIA_SOURCE_WRONGSTATE;
    else if (!st->selected) hr = MF_E_INVALIDREQUEST;
    else if (st->eos) hr = MF_E_END_OF_STREAM;
    else
    {
        if (st->ntokens == st->cap_tokens)
        {
            st->cap_tokens = st->cap_tokens ? st->cap_tokens * 2 : 8;
            st->tokens = realloc(st->tokens, st->cap_tokens * sizeof(*st->tokens));
        }
        if (token) IUnknown_AddRef(token);
        st->tokens[st->ntokens++] = token;
    }
    LeaveCriticalSection(&s->req_cs);
    if (st->nrequests++ < 3 || hr != S_OK) lg("RequestSample stream %d token %p -> %#lx", st->index, token, hr);
    if (hr == S_OK) SetEvent(s->wake);
    return hr;
}

static const IMFMediaStreamVtbl stream_vtbl =
{
    stream_QueryInterface, stream_AddRef, stream_Release,
    stream_GetEvent, stream_BeginGetEvent, stream_EndGetEvent, stream_QueueEvent,
    stream_GetMediaSource, stream_GetStreamDescriptor, stream_RequestSample,
};

/* ---------------------------------------------------------------- IMFMediaSource */
static void source_destroy(struct source *s);

static HRESULT WINAPI source_QueryInterface(IMFMediaSource *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IMFMediaSource) || IsEqualIID(riid, &IID_IMFMediaEventGenerator) || IsEqualIID(riid, &IID_IUnknown))
    {
        *out = iface;
        IMFMediaSource_AddRef(iface);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI source_AddRef(IMFMediaSource *iface)
{ return InterlockedIncrement(&impl_from_IMFMediaSource(iface)->refcount); }

static ULONG WINAPI source_Release(IMFMediaSource *iface)
{
    struct source *s = impl_from_IMFMediaSource(iface);
    ULONG ref = InterlockedDecrement(&s->refcount);
    if (!ref) source_destroy(s);
    return ref;
}

static HRESULT WINAPI source_GetEvent(IMFMediaSource *iface, DWORD flags, IMFMediaEvent **event)
{ return IMFMediaEventQueue_GetEvent(impl_from_IMFMediaSource(iface)->queue, flags, event); }
static HRESULT WINAPI source_BeginGetEvent(IMFMediaSource *iface, IMFAsyncCallback *cb, IUnknown *state)
{ return IMFMediaEventQueue_BeginGetEvent(impl_from_IMFMediaSource(iface)->queue, cb, state); }
static HRESULT WINAPI source_EndGetEvent(IMFMediaSource *iface, IMFAsyncResult *result, IMFMediaEvent **event)
{ return IMFMediaEventQueue_EndGetEvent(impl_from_IMFMediaSource(iface)->queue, result, event); }
static HRESULT WINAPI source_QueueEvent(IMFMediaSource *iface, MediaEventType type, REFGUID ext, HRESULT hr, const PROPVARIANT *value)
{ return IMFMediaEventQueue_QueueEventParamVar(impl_from_IMFMediaSource(iface)->queue, type, ext, hr, value); }

static HRESULT WINAPI source_GetCharacteristics(IMFMediaSource *iface, DWORD *flags)
{
    if (impl_from_IMFMediaSource(iface)->state == ST_SHUTDOWN) return MF_E_SHUTDOWN;
    *flags = MFMEDIASOURCE_CAN_SEEK | MFMEDIASOURCE_CAN_PAUSE;
    return S_OK;
}

static HRESULT WINAPI source_CreatePresentationDescriptor(IMFMediaSource *iface, IMFPresentationDescriptor **pd)
{
    struct source *s = impl_from_IMFMediaSource(iface);
    if (s->state == ST_SHUTDOWN) return MF_E_SHUTDOWN;
    return IMFPresentationDescriptor_Clone(s->pd, pd);
}

static HRESULT WINAPI source_Start(IMFMediaSource *iface, IMFPresentationDescriptor *pd, const GUID *time_format,
        const PROPVARIANT *start)
{
    struct source *s = impl_from_IMFMediaSource(iface);
    PROPVARIANT pos;
    BOOL seek, was_running;
    DWORD count, i;
    int k;

    lg("Start vt=%d pos=%lld state=%d", start ? start->vt : -1, start && start->vt == VT_I8 ? start->hVal.QuadPart : -1, s->state);
    if (s->state == ST_SHUTDOWN) return MF_E_SHUTDOWN;
    if (time_format && !IsEqualGUID(time_format, &GUID_NULL)) return MF_E_UNSUPPORTED_TIME_FORMAT;

    EnterCriticalSection(&s->cs);
    was_running = s->state != ST_STOPPED;
    seek = start && start->vt == VT_I8;
    PropVariantInit(&pos);
    pos.vt = VT_I8;
    if (seek) pos.hVal.QuadPart = start->hVal.QuadPart;
    else if (s->state == ST_STOPPED) { seek = TRUE; pos.hVal.QuadPart = 0; }   /* a start from stopped begins at 0 */

    for (k = 0; k < s->nstreams; ++k) s->streams[k]->selected = FALSE;
    IMFPresentationDescriptor_GetStreamDescriptorCount(pd, &count);
    for (i = 0; i < count; ++i)
    {
        IMFStreamDescriptor *sd;
        BOOL selected;
        DWORD id;
        if (FAILED(IMFPresentationDescriptor_GetStreamDescriptorByIndex(pd, i, &selected, &sd))) continue;
        IMFStreamDescriptor_GetStreamIdentifier(sd, &id);
        IMFStreamDescriptor_Release(sd);
        for (k = 0; k < s->nstreams; ++k)
        {
            struct stream *st = s->streams[k];
            if ((DWORD)st->index != id) continue;
            st->selected = selected;
            if (!selected) { drop_tokens(s, st); continue; }
            read_current_type(st);
            IMFMediaEventQueue_QueueEventParamUnk(s->queue, st->started_once ? MEUpdatedStream : MENewStream,
                    &GUID_NULL, S_OK, (IUnknown *)&st->IMFMediaStream_iface);
            IMFMediaEventQueue_QueueEventParamVar(st->queue, was_running && seek ? MEStreamSeeked : MEStreamStarted,
                    &GUID_NULL, S_OK, &pos);
            st->started_once = TRUE;
        }
    }
    if (seek) seek_to(s, pos.hVal.QuadPart);
    else for (k = 0; k < s->nstreams; ++k) if (s->streams[k]->selected && s->streams[k]->eos) s->eop_sent = FALSE;

    EnterCriticalSection(&s->req_cs);
    s->state = ST_RUNNING;
    LeaveCriticalSection(&s->req_cs);
    IMFMediaEventQueue_QueueEventParamVar(s->queue, was_running && seek ? MESourceSeeked : MESourceStarted, &GUID_NULL, S_OK, &pos);
    LeaveCriticalSection(&s->cs);
    SetEvent(s->wake);
    return S_OK;
}

static HRESULT WINAPI source_Stop(IMFMediaSource *iface)
{
    struct source *s = impl_from_IMFMediaSource(iface);
    int k;
    lg("Stop");
    if (s->state == ST_SHUTDOWN) return MF_E_SHUTDOWN;
    EnterCriticalSection(&s->cs);
    EnterCriticalSection(&s->req_cs);
    s->state = ST_STOPPED;
    LeaveCriticalSection(&s->req_cs);
    for (k = 0; k < s->nstreams; ++k)
    {
        struct stream *st = s->streams[k];
        drop_tokens(s, st);
        if (st->selected) IMFMediaEventQueue_QueueEventParamVar(st->queue, MEStreamStopped, &GUID_NULL, S_OK, NULL);
    }
    IMFMediaEventQueue_QueueEventParamVar(s->queue, MESourceStopped, &GUID_NULL, S_OK, NULL);
    LeaveCriticalSection(&s->cs);
    return S_OK;
}

static HRESULT WINAPI source_Pause(IMFMediaSource *iface)
{
    struct source *s = impl_from_IMFMediaSource(iface);
    int k;
    lg("Pause");
    if (s->state == ST_SHUTDOWN) return MF_E_SHUTDOWN;
    if (s->state != ST_RUNNING) return MF_E_INVALID_STATE_TRANSITION;
    EnterCriticalSection(&s->cs);
    EnterCriticalSection(&s->req_cs);
    s->state = ST_PAUSED;
    LeaveCriticalSection(&s->req_cs);
    for (k = 0; k < s->nstreams; ++k)
        if (s->streams[k]->selected)
            IMFMediaEventQueue_QueueEventParamVar(s->streams[k]->queue, MEStreamPaused, &GUID_NULL, S_OK, NULL);
    IMFMediaEventQueue_QueueEventParamVar(s->queue, MESourcePaused, &GUID_NULL, S_OK, NULL);
    LeaveCriticalSection(&s->cs);
    return S_OK;
}

static HRESULT WINAPI source_Shutdown(IMFMediaSource *iface)
{
    struct source *s = impl_from_IMFMediaSource(iface);
    int k;
    lg("Shutdown");
    if (s->state == ST_SHUTDOWN) return MF_E_SHUTDOWN;
    s->quit = TRUE;
    SetEvent(s->wake);
    WaitForSingleObject(s->thread, INFINITE);
    EnterCriticalSection(&s->cs);
    EnterCriticalSection(&s->req_cs);
    s->state = ST_SHUTDOWN;
    LeaveCriticalSection(&s->req_cs);
    for (k = 0; k < s->nstreams; ++k)
    {
        drop_tokens(s, s->streams[k]);
        IMFMediaEventQueue_Shutdown(s->streams[k]->queue);
    }
    IMFMediaEventQueue_Shutdown(s->queue);
    LeaveCriticalSection(&s->cs);
    return S_OK;
}

static const IMFMediaSourceVtbl source_vtbl =
{
    source_QueryInterface, source_AddRef, source_Release,
    source_GetEvent, source_BeginGetEvent, source_EndGetEvent, source_QueueEvent,
    source_GetCharacteristics, source_CreatePresentationDescriptor, source_Start, source_Stop, source_Pause, source_Shutdown,
};

static void source_destroy(struct source *s)
{
    int k;
    lg("source destroyed");
    if (s->state != ST_SHUTDOWN) source_Shutdown(&s->IMFMediaSource_iface);
    if (s->thread) CloseHandle(s->thread);
    for (k = 0; k < s->nstreams; ++k)
    {
        struct stream *st = s->streams[k];
        packet_queue_clear(st);
        avcodec_free_context(&st->dec);
        sws_freeContext(st->sws);
        swr_free(&st->swr);
        if (st->queue) IMFMediaEventQueue_Release(st->queue);
        if (st->descriptor) IMFStreamDescriptor_Release(st->descriptor);
        free(st->tokens);
        free(st);
    }
    if (s->fc) avformat_close_input(&s->fc);
    if (s->avio) { av_freep(&s->avio->buffer); avio_context_free(&s->avio); }
    if (s->pd) IMFPresentationDescriptor_Release(s->pd);
    if (s->queue) IMFMediaEventQueue_Release(s->queue);
    if (s->bytestream) IMFByteStream_Release(s->bytestream);
    if (s->wake) CloseHandle(s->wake);
    DeleteCriticalSection(&s->cs);
    DeleteCriticalSection(&s->req_cs);
    free(s);
    InterlockedDecrement(&object_count);
}

static HRESULT add_stream(struct source *s, int index, BOOL video, IMFStreamDescriptor **sd_out)
{
    AVStream *as = s->fc->streams[index];
    const AVCodec *codec = avcodec_find_decoder(as->codecpar->codec_id);
    IMFMediaType *types[VF_COUNT];
    IMFMediaTypeHandler *h;
    struct stream *st;
    int i, n = 0;
    HRESULT hr;

    if (!codec) { lg("no decoder for stream %d (codec %d)", index, as->codecpar->codec_id); return MF_E_UNSUPPORTED_FORMAT; }
    st = calloc(1, sizeof(*st));
    st->IMFMediaStream_iface.lpVtbl = (IMFMediaStreamVtbl *)&stream_vtbl;
    st->source = s;
    st->index = index;
    st->video = video;
    st->dec = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(st->dec, as->codecpar);
    st->dec->pkt_timebase = as->time_base;
    if (video) { st->dec->thread_count = 0; st->dec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE; }
    if (avcodec_open2(st->dec, codec, NULL) < 0)
    {
        lg("avcodec_open2 failed for stream %d", index);
        avcodec_free_context(&st->dec); free(st);
        return MF_E_UNSUPPORTED_FORMAT;
    }
    s->streams[s->nstreams++] = st;
    MFCreateEventQueue(&st->queue);

    if (video)
        for (i = 0; i < VF_COUNT; ++i) { if (SUCCEEDED(make_video_type(s, i, &types[n]))) ++n; }
    else
        for (i = 0; i < AF_COUNT; ++i) { if (SUCCEEDED(make_audio_type(as->codecpar, i, &types[n]))) ++n; }

    hr = MFCreateStreamDescriptor(index, n, types, &st->descriptor);
    if (SUCCEEDED(hr) && SUCCEEDED(IMFStreamDescriptor_GetMediaTypeHandler(st->descriptor, &h)))
    {
        IMFMediaTypeHandler_SetCurrentMediaType(h, types[0]);
        IMFMediaTypeHandler_Release(h);
    }
    for (i = 0; i < n; ++i) IMFMediaType_Release(types[i]);
    if (SUCCEEDED(hr)) { *sd_out = st->descriptor; IMFStreamDescriptor_AddRef(*sd_out); }
    return hr;
}

static HRESULT source_create(IMFByteStream *bytestream, const WCHAR *url, IMFMediaSource **out)
{
    struct source *s;
    IMFStreamDescriptor *sds[2];
    unsigned char *iobuf;
    int vi, ai, ret, i, nsd = 0;
    HRESULT hr;

    lg("create source for %ls", url ? url : L"(no url)");
    if (!(s = calloc(1, sizeof(*s)))) return E_OUTOFMEMORY;
    s->IMFMediaSource_iface.lpVtbl = (IMFMediaSourceVtbl *)&source_vtbl;
    s->refcount = 1;
    InterlockedIncrement(&object_count);
    InitializeCriticalSection(&s->cs);
    InitializeCriticalSection(&s->req_cs);
    s->bytestream = bytestream;
    IMFByteStream_AddRef(bytestream);
    IMFByteStream_SetCurrentPosition(bytestream, 0);

    iobuf = av_malloc(1 << 16);
    s->avio = avio_alloc_context(iobuf, 1 << 16, 0, s, bs_read, NULL, bs_seek);
    s->fc = avformat_alloc_context();
    s->fc->pb = s->avio;
    if ((ret = avformat_open_input(&s->fc, NULL, NULL, NULL)) < 0)
    {
        lg("not a stream FFmpeg can open (%d)", ret);
        s->fc = NULL;
        hr = MF_E_UNSUPPORTED_BYTESTREAM_TYPE;
        goto fail;
    }
    if ((ret = avformat_find_stream_info(s->fc, NULL)) < 0) lg("find_stream_info %d", ret);

    vi = av_find_best_stream(s->fc, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    ai = av_find_best_stream(s->fc, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    lg("format %s, video stream %d, audio stream %d", s->fc->iformat->name, vi, ai);

    if (vi >= 0)
    {
        AVStream *v = s->fc->streams[vi];
        s->width = v->codecpar->width;
        s->height = v->codecpar->height;
        s->fps = v->avg_frame_rate.num ? v->avg_frame_rate : v->r_frame_rate;
        if (!s->fps.num || !s->fps.den) s->fps = (AVRational){30, 1};
        s->bt601 = v->codecpar->color_space == AVCOL_SPC_BT470BG || v->codecpar->color_space == AVCOL_SPC_SMPTE170M
                || (v->codecpar->color_space == AVCOL_SPC_UNSPECIFIED && s->height < 720);
        s->full_range = v->codecpar->color_range == AVCOL_RANGE_JPEG;
        lg("video %dx%d %d/%d fps codec %s", s->width, s->height, s->fps.num, s->fps.den, avcodec_get_name(v->codecpar->codec_id));
        if (SUCCEEDED(add_stream(s, vi, TRUE, &sds[nsd]))) nsd++;
    }
    if (ai >= 0)
    {
        AVCodecParameters *a = s->fc->streams[ai]->codecpar;
        lg("audio %d Hz %d ch codec %s", a->sample_rate, a->ch_layout.nb_channels, avcodec_get_name(a->codec_id));
        if (SUCCEEDED(add_stream(s, ai, FALSE, &sds[nsd]))) nsd++;
    }
    if (!nsd) { hr = MF_E_UNSUPPORTED_FORMAT; goto fail; }

    if (FAILED(hr = MFCreatePresentationDescriptor(nsd, sds, &s->pd))) goto fail;
    for (i = 0; i < nsd; ++i)
    {
        IMFPresentationDescriptor_SelectStream(s->pd, i);
        IMFStreamDescriptor_Release(sds[i]);
    }
    nsd = 0;
    s->duration = s->fc->duration != AV_NOPTS_VALUE ? s->fc->duration * 10 : 0;
    IMFPresentationDescriptor_SetUINT64(s->pd, &MF_PD_DURATION, s->duration);
    lg("duration %lld ms", s->duration / 10000);

    if (FAILED(hr = MFCreateEventQueue(&s->queue))) goto fail;
    s->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    s->thread = CreateThread(NULL, 0, worker, s, 0, NULL);
    s->state = ST_STOPPED;
    *out = &s->IMFMediaSource_iface;
    return S_OK;

fail:
    for (i = 0; i < nsd; ++i) IMFStreamDescriptor_Release(sds[i]);
    s->state = ST_SHUTDOWN;
    source_destroy(s);
    return hr;
}

/* IMFByteStreamHandler (not in MinGW's mfidl.h) */
DEFINE_GUID(IID_IMFByteStreamHandler, 0xbb420aa4, 0x765b, 0x4a1f, 0x91, 0xfe, 0xd6, 0xa8, 0xa1, 0x43, 0x92, 0x4c);
typedef struct IMFByteStreamHandler IMFByteStreamHandler;
typedef struct IMFByteStreamHandlerVtbl
{
    HRESULT (WINAPI *QueryInterface)(IMFByteStreamHandler *, REFIID, void **);
    ULONG (WINAPI *AddRef)(IMFByteStreamHandler *);
    ULONG (WINAPI *Release)(IMFByteStreamHandler *);
    HRESULT (WINAPI *BeginCreateObject)(IMFByteStreamHandler *, IMFByteStream *, const WCHAR *, DWORD,
            IPropertyStore *, IUnknown **, IMFAsyncCallback *, IUnknown *);
    HRESULT (WINAPI *EndCreateObject)(IMFByteStreamHandler *, IMFAsyncResult *, MF_OBJECT_TYPE *, IUnknown **);
    HRESULT (WINAPI *CancelObjectCreation)(IMFByteStreamHandler *, IUnknown *);
    HRESULT (WINAPI *GetMaxNumberOfBytesRequiredForResolution)(IMFByteStreamHandler *, QWORD *);
} IMFByteStreamHandlerVtbl;
struct IMFByteStreamHandler { IMFByteStreamHandlerVtbl *lpVtbl; };
#define IMFByteStreamHandler_AddRef(p) (p)->lpVtbl->AddRef(p)
#define IMFByteStreamHandler_Release(p) (p)->lpVtbl->Release(p)
#define IMFByteStreamHandler_QueryInterface(p,a,b) (p)->lpVtbl->QueryInterface(p,a,b)

/* ---------------------------------------------------------------- IMFByteStreamHandler */
struct handler { IMFByteStreamHandler IMFByteStreamHandler_iface; LONG refcount; };
static inline struct handler *impl_from_handler(IMFByteStreamHandler *iface)
{ return CONTAINING_RECORD(iface, struct handler, IMFByteStreamHandler_iface); }

static HRESULT WINAPI handler_QueryInterface(IMFByteStreamHandler *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IMFByteStreamHandler) || IsEqualIID(riid, &IID_IUnknown))
    {
        *out = iface;
        IMFByteStreamHandler_AddRef(iface);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI handler_AddRef(IMFByteStreamHandler *iface)
{ return InterlockedIncrement(&impl_from_handler(iface)->refcount); }
static ULONG WINAPI handler_Release(IMFByteStreamHandler *iface)
{
    struct handler *h = impl_from_handler(iface);
    ULONG ref = InterlockedDecrement(&h->refcount);
    if (!ref) { free(h); InterlockedDecrement(&object_count); }
    return ref;
}

static HRESULT WINAPI handler_BeginCreateObject(IMFByteStreamHandler *iface, IMFByteStream *stream, const WCHAR *url,
        DWORD flags, IPropertyStore *props, IUnknown **cancel_cookie, IMFAsyncCallback *callback, IUnknown *state)
{
    IMFMediaSource *source = NULL;
    IMFAsyncResult *result;
    HRESULT hr;

    if (cancel_cookie) *cancel_cookie = NULL;
    if (!stream || !callback) return E_POINTER;
    if (!(flags & MF_RESOLUTION_MEDIASOURCE)) return E_INVALIDARG;

    hr = source_create(stream, url, &source);
    if (FAILED(hr = MFCreateAsyncResult(SUCCEEDED(hr) ? (IUnknown *)source : NULL, callback, state, &result)))
    {
        if (source) IMFMediaSource_Release(source);
        return hr;
    }
    if (!source) IMFAsyncResult_SetStatus(result, MF_E_UNSUPPORTED_BYTESTREAM_TYPE);
    else IMFMediaSource_Release(source);
    MFInvokeCallback(result);
    IMFAsyncResult_Release(result);
    return S_OK;
}

static HRESULT WINAPI handler_EndCreateObject(IMFByteStreamHandler *iface, IMFAsyncResult *result,
        MF_OBJECT_TYPE *type, IUnknown **object)
{
    HRESULT hr;
    *object = NULL;
    *type = MF_OBJECT_INVALID;
    if (FAILED(hr = IMFAsyncResult_GetStatus(result))) return hr;
    if (FAILED(hr = IMFAsyncResult_GetObject(result, object))) return hr;
    *type = MF_OBJECT_MEDIASOURCE;
    return S_OK;
}

static HRESULT WINAPI handler_CancelObjectCreation(IMFByteStreamHandler *iface, IUnknown *cookie)
{ return E_NOTIMPL; }

static HRESULT WINAPI handler_GetMaxNumberOfBytesRequiredForResolution(IMFByteStreamHandler *iface, QWORD *bytes)
{ *bytes = 1 << 16; return S_OK; }

static const IMFByteStreamHandlerVtbl handler_vtbl =
{
    handler_QueryInterface, handler_AddRef, handler_Release,
    handler_BeginCreateObject, handler_EndCreateObject, handler_CancelObjectCreation,
    handler_GetMaxNumberOfBytesRequiredForResolution,
};

/* ---------------------------------------------------------------- class factory / DLL exports */
static HRESULT WINAPI cf_QueryInterface(IClassFactory *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IClassFactory) || IsEqualIID(riid, &IID_IUnknown)) { *out = iface; return S_OK; }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI cf_AddRef(IClassFactory *iface) { return 2; }
static ULONG WINAPI cf_Release(IClassFactory *iface) { return 1; }

static HRESULT WINAPI cf_CreateInstance(IClassFactory *iface, IUnknown *outer, REFIID riid, void **out)
{
    struct handler *h;
    HRESULT hr;
    *out = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    if (!(h = calloc(1, sizeof(*h)))) return E_OUTOFMEMORY;
    h->IMFByteStreamHandler_iface.lpVtbl = (IMFByteStreamHandlerVtbl *)&handler_vtbl;
    h->refcount = 1;
    InterlockedIncrement(&object_count);
    hr = IMFByteStreamHandler_QueryInterface(&h->IMFByteStreamHandler_iface, riid, out);
    IMFByteStreamHandler_Release(&h->IMFByteStreamHandler_iface);
    return hr;
}
static HRESULT WINAPI cf_LockServer(IClassFactory *iface, BOOL lock) { return S_OK; }

static const IClassFactoryVtbl cf_vtbl = { cf_QueryInterface, cf_AddRef, cf_Release, cf_CreateInstance, cf_LockServer };
static IClassFactory class_factory = { (IClassFactoryVtbl *)&cf_vtbl };

HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void **out)
{
    if (!IsEqualCLSID(clsid, &CLSID_FallbackByteStreamHandler)) { *out = NULL; return CLASS_E_CLASSNOTAVAILABLE; }
    return IClassFactory_QueryInterface(&class_factory, riid, out);
}

HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }   /* stays loaded: FFmpeg's statics */

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&log_cs);
        if (!GetEnvironmentVariableA("MFDECODER_LOG", log_path, sizeof(log_path))) log_path[0] = 0;
        av_log_set_callback(av_log_cb);
        lg("mfdecoder loaded (FFmpeg %s)", av_version_info());
    }
    return TRUE;
}
