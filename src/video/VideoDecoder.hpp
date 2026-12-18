#pragma once
#include <cstdint>
#include <memory>
#include <span>

namespace video {
    // Decodes a Bink (or any FFmpeg-supported) video stream from an in-memory
    // buffer into BGRA8 frames. The original engine drives binkw32.dll (Bink 1);
    // FFmpeg's bink decoder reads exactly those streams. This wrapper keeps all
    // FFmpeg types behind a pimpl so non-video modules (ui) can hold a decoder
    // without pulling libav* into their include path.
    class VideoDecoder {
    public:
        VideoDecoder();
        ~VideoDecoder();
        VideoDecoder(VideoDecoder &&) noexcept;
        VideoDecoder &operator=(VideoDecoder &&) noexcept;
        VideoDecoder(const VideoDecoder &) = delete;
        VideoDecoder &operator=(const VideoDecoder &) = delete;

        // Open from an in-memory buffer (the .movie bundle bytes). The buffer is
        // copied internally, so the source span need not outlive the call.
        // Returns false if the stream could not be opened/decoded.
        bool open(std::span<const uint8_t> data);
        void close();
        [[nodiscard]] bool valid() const;

        [[nodiscard]] int width() const;
        [[nodiscard]] int height() const;
        [[nodiscard]] int frameCount() const;  // 0 if unknown
        [[nodiscard]] double duration() const;  // seconds, 0 if unknown
        [[nodiscard]] double fps() const;       // frames per second

        // Make the frame for playback time `t` (seconds) current, decoding forward
        // as needed. Returns true if the visible frame changed (caller should
        // re-upload rgba()). Decoding is constant-frame-rate indexed (Bink is CFR).
        bool frameAt(double t);

        // Reset decoding to the start (used by rewind / loop wrap).
        void rewind();

        [[nodiscard]] int currentFrame() const;
        // BGRA8 pixels, width()*height()*4 bytes. Null until the first successful
        // frameAt(). Valid until the next frameAt()/rewind()/close().
        [[nodiscard]] const uint8_t *rgba() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
