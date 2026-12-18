#include "VideoDecoder.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace video {
    // In-memory read cursor handed to FFmpeg's custom AVIO. Owns a copy of the
    // .movie bytes; FFmpeg pulls from it through read/seek callbacks.
    struct MemoryBuffer {
        std::vector<uint8_t> data;
        size_t pos = 0;
    };

    static int memRead(void *opaque, uint8_t *buf, int bufSize) {
        auto *mb = static_cast<MemoryBuffer *>(opaque);
        const size_t remaining = mb->data.size() - mb->pos;
        if (remaining == 0) return AVERROR_EOF;
        const int n = static_cast<int>(std::min<size_t>(bufSize, remaining));
        std::memcpy(buf, mb->data.data() + mb->pos, n);
        mb->pos += n;
        return n;
    }

    static int64_t memSeek(void *opaque, int64_t offset, int whence) {
        auto *mb = static_cast<MemoryBuffer *>(opaque);
        if (whence == AVSEEK_SIZE) return static_cast<int64_t>(mb->data.size());
        int64_t target;
        switch (whence & ~AVSEEK_FORCE) {
            case SEEK_SET: target = offset; break;
            case SEEK_CUR: target = static_cast<int64_t>(mb->pos) + offset; break;
            case SEEK_END: target = static_cast<int64_t>(mb->data.size()) + offset; break;
            default: return -1;
        }
        if (target < 0 || target > static_cast<int64_t>(mb->data.size())) return -1;
        mb->pos = static_cast<size_t>(target);
        return target;
    }

    struct VideoDecoder::Impl {
        MemoryBuffer mem;
        AVIOContext *avio = nullptr;
        AVFormatContext *fmt = nullptr;
        AVCodecContext *codec = nullptr;
        SwsContext *sws = nullptr;
        AVPacket *pkt = nullptr;
        AVFrame *frame = nullptr;
        int streamIndex = -1;

        int width = 0;
        int height = 0;
        int frameCount = 0;
        double fps = 0.0;
        double duration = 0.0;

        std::vector<uint8_t> rgba; // BGRA8, width*height*4
        int curIndex = -1;         // index of the frame currently in `rgba`
        bool eof = false;

        ~Impl() { teardown(); }

        void teardown() {
            if (sws) { sws_freeContext(sws); sws = nullptr; }
            if (frame) { av_frame_free(&frame); }
            if (pkt) { av_packet_free(&pkt); }
            if (codec) { avcodec_free_context(&codec); }
            if (fmt) { avformat_close_input(&fmt); }
            // avio buffer is owned by the AVIOContext; free it last.
            if (avio) {
                if (avio->buffer) av_freep(&avio->buffer);
                avio_context_free(&avio);
            }
            streamIndex = -1;
            curIndex = -1;
            eof = false;
        }

        // Read packets and decode until one frame is produced, convert it to BGRA
        // and bump curIndex. Returns false at end of stream / on error.
        bool decodeNext() {
            if (!codec) return false;
            for (;;) {
                int ret = avcodec_receive_frame(codec, frame);
                if (ret == 0) {
                    convertCurrent();
                    ++curIndex;
                    return true;
                }
                if (ret == AVERROR_EOF) { eof = true; return false; }
                if (ret != AVERROR(EAGAIN)) return false;

                // Need more input: pull the next packet for our stream.
                bool sent = false;
                while (!sent) {
                    int pr = av_read_frame(fmt, pkt);
                    if (pr < 0) {
                        // Flush the decoder so any buffered frames drain out.
                        avcodec_send_packet(codec, nullptr);
                        sent = true;
                        break;
                    }
                    if (pkt->stream_index == streamIndex) {
                        avcodec_send_packet(codec, pkt);
                        sent = true;
                    }
                    av_packet_unref(pkt);
                }
            }
        }

        void convertCurrent() {
            sws = sws_getCachedContext(sws, width, height,
                                       static_cast<AVPixelFormat>(frame->format),
                                       width, height, AV_PIX_FMT_BGRA,
                                       SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!sws) return;
            uint8_t *dst[4] = {rgba.data(), nullptr, nullptr, nullptr};
            int dstStride[4] = {width * 4, 0, 0, 0};
            sws_scale(sws, frame->data, frame->linesize, 0, height, dst, dstStride);
        }
    };

    VideoDecoder::VideoDecoder() = default;
    VideoDecoder::~VideoDecoder() = default;
    VideoDecoder::VideoDecoder(VideoDecoder &&) noexcept = default;
    VideoDecoder &VideoDecoder::operator=(VideoDecoder &&) noexcept = default;

    bool VideoDecoder::open(std::span<const uint8_t> data) {
        close();
        if (data.empty()) return false;

        auto impl = std::make_unique<Impl>();
        impl->mem.data.assign(data.begin(), data.end());

        constexpr int kBufSize = 32 * 1024;
        auto *ioBuf = static_cast<uint8_t *>(av_malloc(kBufSize));
        if (!ioBuf) return false;
        impl->avio = avio_alloc_context(ioBuf, kBufSize, 0, &impl->mem,
                                        &memRead, nullptr, &memSeek);
        if (!impl->avio) { av_free(ioBuf); return false; }

        impl->fmt = avformat_alloc_context();
        if (!impl->fmt) return false;
        impl->fmt->pb = impl->avio;
        impl->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;

        if (avformat_open_input(&impl->fmt, nullptr, nullptr, nullptr) < 0) return false;
        if (avformat_find_stream_info(impl->fmt, nullptr) < 0) return false;

        impl->streamIndex = av_find_best_stream(impl->fmt, AVMEDIA_TYPE_VIDEO,
                                                -1, -1, nullptr, 0);
        if (impl->streamIndex < 0) return false;

        AVStream *st = impl->fmt->streams[impl->streamIndex];
        const AVCodec *dec = avcodec_find_decoder(st->codecpar->codec_id);
        if (!dec) return false;
        impl->codec = avcodec_alloc_context3(dec);
        if (!impl->codec) return false;
        if (avcodec_parameters_to_context(impl->codec, st->codecpar) < 0) return false;
        if (avcodec_open2(impl->codec, dec, nullptr) < 0) return false;

        impl->width = impl->codec->width;
        impl->height = impl->codec->height;
        if (impl->width <= 0 || impl->height <= 0) return false;

        // Frame rate: prefer the stream's average, fall back to r_frame_rate.
        AVRational r = st->avg_frame_rate.num ? st->avg_frame_rate : st->r_frame_rate;
        impl->fps = (r.num && r.den) ? av_q2d(r) : 30.0;
        if (impl->fps <= 0.0) impl->fps = 30.0;

        if (st->nb_frames > 0) {
            impl->frameCount = static_cast<int>(st->nb_frames);
        } else if (st->duration > 0 && st->time_base.den) {
            impl->frameCount = static_cast<int>(av_q2d(st->time_base) * st->duration * impl->fps + 0.5);
        }
        if (st->duration > 0 && st->time_base.den) {
            impl->duration = av_q2d(st->time_base) * st->duration;
        } else if (impl->frameCount > 0) {
            impl->duration = impl->frameCount / impl->fps;
        }

        impl->pkt = av_packet_alloc();
        impl->frame = av_frame_alloc();
        if (!impl->pkt || !impl->frame) return false;
        impl->rgba.assign(static_cast<size_t>(impl->width) * impl->height * 4, 0);

        m_impl = std::move(impl);
        return true;
    }

    void VideoDecoder::close() { m_impl.reset(); }

    bool VideoDecoder::valid() const { return m_impl && m_impl->codec; }

    int VideoDecoder::width() const { return m_impl ? m_impl->width : 0; }
    int VideoDecoder::height() const { return m_impl ? m_impl->height : 0; }
    int VideoDecoder::frameCount() const { return m_impl ? m_impl->frameCount : 0; }
    double VideoDecoder::duration() const { return m_impl ? m_impl->duration : 0.0; }
    double VideoDecoder::fps() const { return m_impl ? m_impl->fps : 0.0; }
    int VideoDecoder::currentFrame() const { return m_impl ? m_impl->curIndex : -1; }

    const uint8_t *VideoDecoder::rgba() const {
        return (m_impl && m_impl->curIndex >= 0) ? m_impl->rgba.data() : nullptr;
    }

    void VideoDecoder::rewind() {
        if (!valid()) return;
        av_seek_frame(m_impl->fmt, m_impl->streamIndex, 0, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(m_impl->codec);
        m_impl->curIndex = -1;
        m_impl->eof = false;
    }

    bool VideoDecoder::frameAt(double t) {
        if (!valid()) return false;
        if (t < 0.0) t = 0.0;

        int target = static_cast<int>(t * m_impl->fps);
        if (target < 0) target = 0;
        if (m_impl->frameCount > 0 && target >= m_impl->frameCount)
            target = m_impl->frameCount - 1;

        // Going backwards (rewind/loop wrap): restart from the beginning.
        if (target < m_impl->curIndex) rewind();

        if (m_impl->curIndex == target && m_impl->curIndex >= 0) return false;

        bool changed = false;
        while (m_impl->curIndex < target) {
            if (!m_impl->decodeNext()) break;
            changed = true;
        }
        // First frame when nothing decoded yet.
        if (m_impl->curIndex < 0 && m_impl->decodeNext()) changed = true;
        return changed;
    }
}
