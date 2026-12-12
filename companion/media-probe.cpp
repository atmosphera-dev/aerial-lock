// Only this executable loads FFmpeg. It receives an already-open, read-only
// completed local object on FD 3; demuxers can never open nested resources.
#include <QCoreApplication>
#include <QByteArrayView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QScopeGuard>
#include "daylight-sampling.h"
#include "poster-format.h"
#include "poster-frame.h"
#include "../common/still-record.h"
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
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace {
using Clock = std::chrono::steady_clock;
constexpr qint64 maximumProbeBytes = 128 * 1024 * 1024;
constexpr int maximumProbePackets = 4096;
struct Input { int fd; qint64 read = 0; const Clock::time_point *samplingDeadline = nullptr; };
int readPacket(void *opaque, uint8_t *buffer, int size)
{
    auto &in = *static_cast<Input *>(opaque);
    if (in.samplingDeadline && Clock::now() >= *in.samplingDeadline) return AVERROR_EXIT;
    if (in.read >= maximumProbeBytes) return AVERROR(EIO);
    const auto count = ::read(in.fd, buffer, std::min<qint64>(size, maximumProbeBytes - in.read));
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
    return Clock::now() >= *static_cast<Clock::time_point *>(opaque);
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

bool writeJpeg(const AVFrame *source, int fd, int outputExtent, int quantizer, qsizetype maximumBytes)
{
    const auto *codec = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
    if (!codec) return false;
    auto *encoder = avcodec_alloc_context3(codec);
    auto *frame = av_frame_alloc();
    auto *packet = av_packet_alloc();
    const auto cleanup = qScopeGuard([&] { av_packet_free(&packet); av_frame_free(&frame); avcodec_free_context(&encoder); });
    if (!encoder || !frame || !packet) return false;
    const auto longest = std::max(source->width, source->height);
    const auto extent = [outputExtent, longest](int length) {
        return std::max<qint64>(1, (qint64(length) * outputExtent + longest / 2) / longest);
    };
    encoder->width = extent(source->width);
    encoder->height = extent(source->height);
    encoder->pix_fmt = AV_PIX_FMT_YUVJ444P;
    encoder->color_range = AVCOL_RANGE_JPEG;
    encoder->time_base = {1, 1};
    encoder->thread_count = 1;
    encoder->flags |= AV_CODEC_FLAG_QSCALE;
    const int quality = quantizer * FF_QP2LAMBDA;
    encoder->global_quality = quality;
    if (avcodec_open2(encoder, codec, nullptr) < 0
        || !scale(source, frame, encoder->width, encoder->height, encoder->pix_fmt)) return false;
    frame->pts = 0;
    frame->quality = quality;
    frame->color_range = AVCOL_RANGE_JPEG;
    if (avcodec_send_frame(encoder, frame) < 0 || avcodec_receive_packet(encoder, packet) < 0
        || packet->size <= 0 || packet->size > maximumBytes) return false;
    int offset = 0;
    while (offset < packet->size) {
        const auto count = write(fd, packet->data + offset, packet->size - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += int(count);
    }
    return true;
}

bool hdrTransfer(AVColorTransferCharacteristic transfer)
{
    return transfer == AVCOL_TRC_SMPTE2084 || transfer == AVCOL_TRC_ARIB_STD_B67;
}

std::optional<Aerial::LumaPercentiles> sampledLuma(const AVFrame *frame, const AVCodecParameters *parameters)
{
    if (frame->width <= 0 || frame->height <= 0 || hdrTransfer(frame->color_trc)) return {};
    const auto format = AVPixelFormat(frame->format);
    const auto *descriptor = av_pix_fmt_desc_get(format);
    if (!descriptor) return {};
    const bool rgb = descriptor->flags & AV_PIX_FMT_FLAG_RGB;
    const auto range = frame->color_range == AVCOL_RANGE_UNSPECIFIED ? parameters->color_range : frame->color_range;
    const bool sourceFull = rgb || range == AVCOL_RANGE_JPEG || (range == AVCOL_RANGE_UNSPECIFIED
        && (descriptor->nb_components == 1 || QByteArrayView(descriptor->name).startsWith("yuvj")));
    const bool targetFull = sourceFull && !rgb;
    constexpr int sampleExtent = 160;
    const int longest = std::max(frame->width, frame->height);
    const auto extent = [longest](int length) {
        return longest <= sampleExtent ? length : int(std::max<qint64>(1, (qint64(length) * sampleExtent + longest / 2) / longest));
    };
    const int width = extent(frame->width), height = extent(frame->height);
    auto *scaled = av_frame_alloc();
    if (!scaled) return {};
    const auto freeFrame = qScopeGuard([&] { av_frame_free(&scaled); });
    scaled->format = AV_PIX_FMT_YUV444P;
    scaled->width = width;
    scaled->height = height;
    if (av_frame_get_buffer(scaled, 0) < 0) return {};
    auto *sws = sws_getContext(frame->width, frame->height, format, width, height, AV_PIX_FMT_YUV444P,
                               SWS_AREA, nullptr, nullptr, nullptr);
    if (!sws) return {};
    const auto freeScaler = qScopeGuard([&] { sws_freeContext(sws); });
    const auto *matrix = sws_getCoefficients(frame->colorspace);
    // Keep Y' in the input's range for YUV. The histogram normalizes once,
    // after filtering, rather than clipping limited-range samples beforehand.
    if (sws_setColorspaceDetails(sws, matrix, sourceFull, matrix, targetFull, 0, 1 << 16, 1 << 16) < 0
        || sws_scale(sws, frame->data, frame->linesize, 0, frame->height, scaled->data, scaled->linesize) != height) return {};
    return Aerial::lumaPercentiles(scaled->data[0], width, height, scaled->linesize[0], targetFull);
}

Aerial::Daylight probeDaylight(AVFormatContext *format, int stream, AVCodecContext *decoder,
                              AVPacket *packet, AVFrame *frame, const Input &input, Clock::time_point &deadline)
{
    const auto *video = format->streams[stream];
    if (hdrTransfer(video->codecpar->color_trc)) return Aerial::Daylight::Unknown;
    const int64_t start = video->start_time == AV_NOPTS_VALUE ? 0 : video->start_time;
    int packets = 0;
    const auto withinBudget = [&] { return !interrupted(&deadline) && input.read < maximumProbeBytes; };
    const auto sampleKeyframe = [&](int64_t target) -> std::optional<Aerial::DaylightSample> {
        if (av_seek_frame(format, stream, target, AVSEEK_FLAG_BACKWARD) < 0) return {};
        avcodec_flush_buffers(decoder);
        while (packets < maximumProbePackets && withinBudget()) {
            ++packets;
            if (av_read_frame(format, packet) < 0) return {};
            const auto unref = qScopeGuard([&] { av_packet_unref(packet); });
            if (packet->stream_index != stream || !(packet->flags & AV_PKT_FLAG_KEY)) continue;
            if (!withinBudget() || avcodec_send_packet(decoder, packet) < 0) return {};
            int received = avcodec_receive_frame(decoder, frame);
            // Some decoders delay the frame for reordering. Drain this key
            // packet without decoding the rest of the GOP.
            if (received == AVERROR(EAGAIN) && withinBudget() && avcodec_send_packet(decoder, nullptr) >= 0)
                received = avcodec_receive_frame(decoder, frame);
            if (!withinBudget() || received < 0 || !(frame->flags & AV_FRAME_FLAG_KEY)
                || frame->best_effort_timestamp == AV_NOPTS_VALUE) return {};
            const auto luma = sampledLuma(frame, video->codecpar);
            if (!luma) return {};
            return Aerial::DaylightSample{frame->best_effort_timestamp, *luma};
        }
        return {};
    };
    return Aerial::sampleDaylight(start, video->duration, sampleKeyframe, withinBudget);
}

QString daylightName(Aerial::Daylight daylight)
{
    switch (daylight) {
    case Aerial::Daylight::Day: return QStringLiteral("day");
    case Aerial::Daylight::Night: return QStringLiteral("night");
    case Aerial::Daylight::Mixed: return QStringLiteral("mixed");
    case Aerial::Daylight::Unknown: break;
    }
    return QStringLiteral("unknown");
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
    const bool stillPipe = writablePipe(5);
    if (posterPipe || stillPipe) std::signal(SIGPIPE, SIG_IGN);
    av_log_set_level(AV_LOG_QUIET);
    av_max_alloc(256 * 1024 * 1024);
    Input input{3};
    auto *buffer = static_cast<unsigned char *>(av_malloc(32768));
    if (!buffer) return 1;
    AVIOContext *io = avio_alloc_context(buffer, 32768, 0, &input, readPacket, nullptr, seekPacket);
    if (!io) { av_free(buffer); return 1; }
    AVFormatContext *format = avformat_alloc_context();
    if (!format) { av_freep(&io->buffer); avio_context_free(&io); return 1; }
    auto deadline = Clock::now() + std::chrono::seconds(10);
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
    auto *poster = posterPipe || stillPipe ? av_frame_alloc() : nullptr;
    auto *gray = poster ? av_frame_alloc() : nullptr;
    QList<double> lumas;
    if (decoder) {
        for (int i = 0; i < maximumProbePackets && !interrupted(&deadline); ++i) {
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
    const bool frameSelected = success && poster && poster->data[0];
    const bool hasPoster = frameSelected && posterPipe
        && writeJpeg(poster, 4, Aerial::posterExtent, 4, Aerial::maximumPosterBytes);
    const auto posterPts = frameSelected ? poster->best_effort_timestamp : AV_NOPTS_VALUE;
    const bool hasStill = stillPipe && posterPts != AV_NOPTS_VALUE
        && writeJpeg(poster, 5, std::min(Aerial::stillExtent, std::max(poster->width, poster->height)),
                     3, Aerial::maximumStillBytes);
    av_frame_free(&gray); av_frame_free(&poster);
    if (success) {
        QJsonObject result{{"container", QString::fromUtf8(format->iformat->name)},
            {"codec", QString::fromUtf8(avcodec_get_name(decoder->codec_id))}, {"width", width},
            {"height", height}, {"initialFrameDecoded", true}, {"poster", hasPoster}};
        if (posterPts != AV_NOPTS_VALUE && (hasPoster || hasStill)) {
            const auto *video = format->streams[stream];
            const double seconds = posterPts * av_q2d(video->time_base);
            const double start = format->start_time != AV_NOPTS_VALUE ? double(format->start_time) / AV_TIME_BASE
                : video->start_time != AV_NOPTS_VALUE ? video->start_time * av_q2d(video->time_base) : 0.;
            const double at = std::max(0., seconds - start);
            if (hasPoster) result["posterTime"] = at;
            if (hasStill) result["stillTime"] = at;
        }
        // Spend only the remainder of the original probe window and reserve
        // time for cleanup and the already-valid probe result.
        deadline -= std::chrono::seconds(1);
        input.samplingDeadline = &deadline;
        result["daylight"] = daylightName(probeDaylight(format, stream, decoder, packet, frame, input, deadline));
        input.samplingDeadline = nullptr;
        QFile output;
        const auto json = QJsonDocument(result).toJson(QJsonDocument::Compact);
        success = output.open(1, QIODevice::WriteOnly) && output.write(json) == json.size() && output.flush();
    }
    av_frame_free(&frame); av_packet_free(&packet); avcodec_free_context(&decoder);
    avformat_close_input(&format);
    av_freep(&io->buffer); avio_context_free(&io);
    return success ? 0 : 1;
}
