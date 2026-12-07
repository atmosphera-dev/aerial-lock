// Only this executable loads FFmpeg. It receives an already-open, read-only
// completed local object on FD 3; demuxers can never open nested resources.
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QScopeGuard>
#include "poster-format.h"
#include "poster-frame.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <numeric>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/mem.h>
#include <libswscale/swscale.h>
}

namespace {
struct Input { int fd; qint64 read = 0; };
int readPacket(void *opaque, uint8_t *buffer, int size)
{
    auto &in = *static_cast<Input *>(opaque);
    if (in.read >= 128 * 1024 * 1024) return AVERROR(EIO);
    const auto count = ::read(in.fd, buffer, std::min<qint64>(size, 128 * 1024 * 1024 - in.read));
    if (count < 0) return AVERROR(errno);
    in.read += count;
    return count ? int(count) : AVERROR_EOF;
}
int64_t seekPacket(void *opaque, int64_t offset, int whence)
{
    const int fd = static_cast<Input *>(opaque)->fd;
    if (whence == AVSEEK_SIZE) { struct stat st{}; return fstat(fd, &st) ? AVERROR(errno) : st.st_size; }
    const auto pos = lseek(fd, offset, whence & ~AVSEEK_FORCE);
    return pos < 0 ? AVERROR(errno) : pos;
}
int denyOpen(AVFormatContext *, AVIOContext **, const char *, int, AVDictionary **) { return AVERROR(EACCES); }
int interrupted(void *opaque)
{
    return std::chrono::steady_clock::now() >= *static_cast<std::chrono::steady_clock::time_point *>(opaque);
}
void bound(int resource, rlim_t value) { const rlimit limit{value, value}; if (setrlimit(resource, &limit)) _exit(1); }

bool writablePipe(int fd)
{
    struct stat st{};
    const auto flags = fcntl(fd, F_GETFL);
    return flags >= 0 && (flags & O_ACCMODE) != O_RDONLY && fstat(fd, &st) == 0 && S_ISFIFO(st.st_mode);
}

bool scale(const AVFrame *source, AVFrame *target, int width, int height, AVPixelFormat format)
{
    av_frame_unref(target);
    target->width = width;
    target->height = height;
    target->format = format;
    if (av_frame_get_buffer(target, 0) < 0) return false;
    auto *sws = sws_getContext(source->width, source->height, AVPixelFormat(source->format),
                               width, height, format, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!sws) return false;
    const auto cleanup = qScopeGuard([&] { sws_freeContext(sws); });
    return sws_scale(sws, source->data, source->linesize, 0, source->height, target->data, target->linesize) == height;
}

double meanLuma(const AVFrame *source, AVFrame *gray)
{
    if (!scale(source, gray, source->width, source->height, AV_PIX_FMT_GRAY8)) return 0;
    qint64 sum = 0;
    for (int row = 0; row < gray->height; ++row) {
        const auto *pixels = gray->data[0] + ptrdiff_t(row) * gray->linesize[0];
        sum += std::accumulate(pixels, pixels + gray->width, qint64(0));
    }
    av_frame_unref(gray);
    return double(sum) / (qint64(source->width) * source->height);
}

bool writeJpeg(const AVFrame *source, int fd)
{
    const auto *codec = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
    if (!codec) return false;
    auto *encoder = avcodec_alloc_context3(codec);
    auto *frame = av_frame_alloc();
    auto *packet = av_packet_alloc();
    const auto cleanup = qScopeGuard([&] { av_packet_free(&packet); av_frame_free(&frame); avcodec_free_context(&encoder); });
    if (!encoder || !frame || !packet) return false;
    const auto longest = std::max(source->width, source->height);
    const auto extent = [](int length, int longest) {
        return std::max<qint64>(1, (qint64(length) * Aerial::posterExtent + longest / 2) / longest);
    };
    encoder->width = extent(source->width, longest);
    encoder->height = extent(source->height, longest);
    encoder->pix_fmt = AV_PIX_FMT_YUVJ444P;
    encoder->color_range = AVCOL_RANGE_JPEG;
    encoder->time_base = {1, 1};
    encoder->thread_count = 1;
    encoder->flags |= AV_CODEC_FLAG_QSCALE;
    constexpr int quality = 4 * FF_QP2LAMBDA;
    encoder->global_quality = quality;
    if (avcodec_open2(encoder, codec, nullptr) < 0
        || !scale(source, frame, encoder->width, encoder->height, encoder->pix_fmt)) return false;
    frame->pts = 0;
    frame->quality = quality;
    frame->color_range = AVCOL_RANGE_JPEG;
    if (avcodec_send_frame(encoder, frame) < 0 || avcodec_receive_packet(encoder, packet) < 0
        || packet->size <= 0 || packet->size > Aerial::maximumPosterBytes) return false;
    int offset = 0;
    while (offset < packet->size) {
        const auto count = write(fd, packet->data + offset, packet->size - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += int(count);
    }
    return true;
}
}

int main(int argc, char **argv)
{
    bound(RLIMIT_AS, 1024ULL * 1024 * 1024);
    bound(RLIMIT_CPU, 15);
    bound(RLIMIT_CORE, 0);
    bound(RLIMIT_FSIZE, 0);
    QCoreApplication app(argc, argv);
    if (argc != 1) return 2;
    struct stat st{};
    if (fstat(3, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || (fcntl(3, F_GETFL) & O_ACCMODE) != O_RDONLY) return 1;
    const bool posterPipe = writablePipe(4);
    if (posterPipe) std::signal(SIGPIPE, SIG_IGN);
    av_log_set_level(AV_LOG_QUIET);
    av_max_alloc(256 * 1024 * 1024);
    Input input{3};
    auto *buffer = static_cast<unsigned char *>(av_malloc(32768));
    if (!buffer) return 1;
    AVIOContext *io = avio_alloc_context(buffer, 32768, 0, &input, readPacket, nullptr, seekPacket);
    if (!io) { av_free(buffer); return 1; }
    AVFormatContext *format = avformat_alloc_context();
    if (!format) { av_freep(&io->buffer); avio_context_free(&io); return 1; }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    format->pb = io;
    format->flags |= AVFMT_FLAG_CUSTOM_IO;
    format->io_open = denyOpen;
    format->interrupt_callback = {interrupted, &deadline};
    format->probesize = 8 * 1024 * 1024;
    format->max_analyze_duration = 3 * AV_TIME_BASE;
    AVDictionary *options = nullptr;
    av_dict_set(&options, "format_whitelist", "mov,matroska,webm,avi,mpegts,ogg", 0);
    av_dict_set(&options, "protocol_whitelist", "", 0);
    bool success = avformat_open_input(&format, nullptr, nullptr, &options) >= 0;
    av_dict_free(&options);
    AVCodecContext *decoder = nullptr;
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    int stream = -1;
    if (success && packet && frame && avformat_find_stream_info(format, nullptr) >= 0)
        stream = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (stream >= 0) {
        auto *parameters = format->streams[stream]->codecpar;
        const auto *codec = avcodec_find_decoder(parameters->codec_id);
        if (codec) decoder = avcodec_alloc_context3(codec);
        if (decoder) {
            decoder->thread_count = 1;
            decoder->max_pixels = 8192 * 4320;
            if (avcodec_parameters_to_context(decoder, parameters) < 0 || avcodec_open2(decoder, codec, nullptr) < 0)
                avcodec_free_context(&decoder);
        }
    }
    success = false;
    int width = 0, height = 0;
    auto *poster = posterPipe ? av_frame_alloc() : nullptr;
    auto *gray = poster ? av_frame_alloc() : nullptr;
    QList<double> lumas;
    if (decoder) {
        for (int i = 0; i < 4096 && !interrupted(&deadline); ++i) {
            if (av_read_frame(format, packet) < 0) break;
            bool selected = false;
            if (packet->stream_index == stream && avcodec_send_packet(decoder, packet) >= 0) {
                while (!interrupted(&deadline) && avcodec_receive_frame(decoder, frame) >= 0) {
                    if (frame->width <= 0 || frame->height <= 0) continue;
                    if (!success) { width = frame->width; height = frame->height; success = true; }
                    if (!poster || !gray) { selected = true; break; }
                    lumas.append(meanLuma(frame, gray));
                    const auto index = Aerial::posterFrameIndex(lumas);
                    if (lumas.size() == 1 || index > 0) {
                        av_frame_unref(poster);
                        if (av_frame_ref(poster, frame) < 0) { selected = true; break; }
                    }
                    if (lumas.at(index) > 16) { selected = true; break; }
                }
            }
            av_packet_unref(packet);
            if (selected) break;
        }
    }
    const bool hasPoster = success && poster && poster->data[0] && writeJpeg(poster, 4);
    const auto posterPts = hasPoster ? poster->best_effort_timestamp : AV_NOPTS_VALUE;
    av_frame_free(&gray); av_frame_free(&poster);
    if (success) {
        QJsonObject result{{"container", QString::fromUtf8(format->iformat->name)},
            {"codec", QString::fromUtf8(avcodec_get_name(decoder->codec_id))}, {"width", width},
            {"height", height}, {"initialFrameDecoded", true}, {"poster", hasPoster}};
        if (posterPts != AV_NOPTS_VALUE) {
            const auto *video = format->streams[stream];
            const double seconds = posterPts * av_q2d(video->time_base);
            const double start = format->start_time != AV_NOPTS_VALUE ? double(format->start_time) / AV_TIME_BASE
                : video->start_time != AV_NOPTS_VALUE ? video->start_time * av_q2d(video->time_base) : 0.;
            result["posterTime"] = std::max(0., seconds - start);
        }
        QFile output;
        const auto json = QJsonDocument(result).toJson(QJsonDocument::Compact);
        success = output.open(1, QIODevice::WriteOnly) && output.write(json) == json.size() && output.flush();
    }
    av_frame_free(&frame); av_packet_free(&packet); avcodec_free_context(&decoder);
    avformat_close_input(&format);
    av_freep(&io->buffer); avio_context_free(&io);
    return success ? 0 : 1;
}
