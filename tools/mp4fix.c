/*
 * mp4fix - rewrite fragmented MP4 files as plain MP4 (moov first, real duration).
 *
 * Files recorded before the remux-on-stop change carry duration 0 in mvhd, which
 * makes WeChat refuse to forward them. This rewrites the container only; the
 * H.264 stream is copied untouched.
 *
 *   gcc -O2 -o mp4fix mp4fix.c $(pkg-config --cflags --libs libavformat libavcodec libavutil)
 *   ./mp4fix /home/linaro/linux-app/media/*.mp4
 */
#include <stdio.h>
#include <string.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>

static int fix_one(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);

    AVFormatContext *in = NULL;
    if (avformat_open_input(&in, path, NULL, NULL) < 0) {
        fprintf(stderr, "%s: cannot open\n", path);
        return -1;
    }
    if (avformat_find_stream_info(in, NULL) < 0) {
        avformat_close_input(&in);
        return -1;
    }

    AVFormatContext *out = NULL;
    if (avformat_alloc_output_context2(&out, NULL, "mp4", tmp) < 0 || !out) {
        avformat_close_input(&in);
        return -1;
    }

    int ok = 1;
    for (unsigned i = 0; i < in->nb_streams; i++) {
        AVStream *st = avformat_new_stream(out, NULL);
        if (!st || avcodec_parameters_copy(st->codecpar, in->streams[i]->codecpar) < 0) {
            ok = 0;
            break;
        }
        st->codecpar->codec_tag = 0;
        st->time_base = in->streams[i]->time_base;
    }

    if (ok && avio_open(&out->pb, tmp, AVIO_FLAG_WRITE) >= 0) {
        AVDictionary *opts = NULL;
        av_dict_set(&opts, "movflags", "+faststart", 0);
        if (avformat_write_header(out, &opts) >= 0) {
            AVPacket *pkt = av_packet_alloc();
            while (pkt && av_read_frame(in, pkt) >= 0) {
                if ((unsigned)pkt->stream_index < out->nb_streams) {
                    AVStream *is = in->streams[pkt->stream_index];
                    AVStream *os = out->streams[pkt->stream_index];
                    av_packet_rescale_ts(pkt, is->time_base, os->time_base);
                    pkt->pos = -1;
                    av_interleaved_write_frame(out, pkt);
                }
                av_packet_unref(pkt);
            }
            av_packet_free(&pkt);
            av_write_trailer(out);
        } else {
            ok = 0;
        }
        av_dict_free(&opts);
    } else {
        ok = 0;
    }

    if (out->pb) avio_closep(&out->pb);
    avformat_free_context(out);
    avformat_close_input(&in);

    if (!ok) {
        remove(tmp);
        fprintf(stderr, "%s: failed\n", path);
        return -1;
    }
    if (rename(tmp, path) != 0) {
        remove(tmp);
        fprintf(stderr, "%s: rename failed\n", path);
        return -1;
    }
    printf("%s: fixed\n", path);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s file.mp4 [...]\n", argv[0]);
        return 1;
    }
    int bad = 0;
    for (int i = 1; i < argc; i++) {
        if (strstr(argv[i], ".mp4") == NULL) continue;
        if (fix_one(argv[i]) != 0) bad++;
    }
    return bad ? 1 : 0;
}
