// Makes tests/td/data/rotated-clip.mp4 for attach-test: a second of 160x96 MPEG-4 video in MP4, its matrix
// turning it a quarter clockwise as a phone held upright does. The test can't make it itself: it links the
// app's small FFmpeg, which reads MP4 and MPEG-4 but has no muxer or encoder for them. Built against a full
// FFmpeg, for example in the contrail-desktop container:
//   g++ -std=c++20 tests/td/data/make-rotated-clip.cpp $(pkg-config --cflags --libs libavformat libavcodec \
//     libavutil glib-2.0) -o /tmp/make-clip && /tmp/make-clip tests/td/data/rotated-clip.mp4
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
}
#include <glib.h>

#include <cstdint>
#include <string>

namespace {

// A second of 160x96 MPEG-4 video in MP4, its matrix turning it a quarter clockwise as a phone held upright does.
std::string Video(const char *name) {
  const auto path = std::string(name);
  auto *format = static_cast<AVFormatContext *>(nullptr);
  g_assert_cmpint(avformat_alloc_output_context2(&format, nullptr, "mp4", path.c_str()), >=, 0);
  const auto *encoder = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
  g_assert_nonnull(encoder);
  auto *stream = avformat_new_stream(format, nullptr);
  auto *codec = avcodec_alloc_context3(encoder);
  codec->width = 160;
  codec->height = 96;
  codec->pix_fmt = AV_PIX_FMT_YUV420P;
  codec->time_base = {1, 10};
  codec->framerate = {10, 1};
  if (format->oformat->flags & AVFMT_GLOBALHEADER) codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  g_assert_cmpint(avcodec_open2(codec, encoder, nullptr), >=, 0);
  g_assert_cmpint(avcodec_parameters_from_context(stream->codecpar, codec), >=, 0);
  stream->time_base = codec->time_base;
  auto *side = av_packet_side_data_new(&stream->codecpar->coded_side_data, &stream->codecpar->nb_coded_side_data,
                                       AV_PKT_DATA_DISPLAYMATRIX, 9 * sizeof(std::int32_t), 0);
  g_assert_nonnull(side);
  // The matrix turns counterclockwise: -90 is a quarter clockwise.
  av_display_rotation_set(reinterpret_cast<std::int32_t *>(side->data), -90);
  g_assert_cmpint(avio_open(&format->pb, path.c_str(), AVIO_FLAG_WRITE), >=, 0);
  g_assert_cmpint(avformat_write_header(format, nullptr), >=, 0);
  auto *frame = av_frame_alloc();
  frame->format = codec->pix_fmt;
  frame->width = codec->width;
  frame->height = codec->height;
  g_assert_cmpint(av_frame_get_buffer(frame, 0), >=, 0);
  auto *packet = av_packet_alloc();
  const auto drain = [&] {
    while (avcodec_receive_packet(codec, packet) == 0) {
      av_packet_rescale_ts(packet, codec->time_base, stream->time_base);
      packet->stream_index = stream->index;
      g_assert_cmpint(av_interleaved_write_frame(format, packet), >=, 0);
    }
  };
  for (auto i = 0; i < 10; ++i) {
    g_assert_cmpint(av_frame_make_writable(frame), >=, 0);
    for (auto y = 0; y < codec->height; ++y) {
      for (auto x = 0; x < codec->width; ++x) frame->data[0][y * frame->linesize[0] + x] = std::uint8_t(x + i * 3);
    }
    for (auto y = 0; y < codec->height / 2; ++y) {
      for (auto x = 0; x < codec->width / 2; ++x) {
        frame->data[1][y * frame->linesize[1] + x] = 128;
        frame->data[2][y * frame->linesize[2] + x] = 128;
      }
    }
    frame->pts = i;
    g_assert_cmpint(avcodec_send_frame(codec, frame), >=, 0);
    drain();
  }
  avcodec_send_frame(codec, nullptr);
  drain();
  g_assert_cmpint(av_write_trailer(format), >=, 0);
  av_packet_free(&packet);
  av_frame_free(&frame);
  avcodec_free_context(&codec);
  avio_closep(&format->pb);
  avformat_free_context(format);
  return path;
}

}  // namespace

int main(int argc, char **argv) {
  g_assert_cmpint(argc, ==, 2);
  Video(argv[1]);
}
