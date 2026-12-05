#!/bin/sh
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Checks the FFmpeg that build-appimage.sh installed in /usr, which libmpv links and the AppImage bundles: its license, its libraries, the codecs Kinefin needs and its TLS (through check-tls.sh)
# Runs in the build container and needs openssl and python3 there
set -eu

fail() { echo "check-ffmpeg: $*" >&2; exit 1; }
listed() { ffmpeg -hide_banner "-$1" | awk -v name="$2" '{ count = split($2, names, ","); for (i = 1; i <= count; i++) if (names[i] == name) found = 1 } END { exit !found }'; }

! ffmpeg -hide_banner -version | grep -q -e '--enable-nonfree' || fail "FFmpeg was built with --enable-nonfree"
ffmpeg -hide_banner -L | grep -q 'either version 3 of the License' || fail "FFmpeg is not GPL version 3 or later"
! ffmpeg -hide_banner -L | grep -qi 'unredistributable' || fail "FFmpeg says it is unredistributable"

for library in /usr/lib/libavformat.so /usr/lib/libavcodec.so /usr/lib/libavfilter.so /usr/lib/libavdevice.so /usr/lib/libswscale.so /usr/lib/libswresample.so /usr/bin/ffmpeg; do
    linked=$(ldd "$library")
    case $linked in
        *gnutls* | *p11-kit* | *libzmq* | *libx265* | *librsvg* | *libgcrypt*) fail "$library links a library that is not allowed: $linked" ;;
    esac
done
ldd /usr/lib/libavformat.so | grep -q 'libssl\.so' || fail "libavformat does not link OpenSSL"

# What Kinefin needs: the codecs the device profile declares as direct play (it names no codec, so every video, audio and subtitle format FFmpeg decodes natively, with libdav1d for AV1), the codecs of its transcoding profile, the encoders of clip export and VA-API decoding
for name in h264 hevc av1 libdav1d vp8 vp9 mpeg2video mpeg4 vc1 theora mjpeg aac aac_latm ac3 eac3 truehd mlp dca flac alac opus libopus vorbis mp3 pcm_s16le pcm_s24le wmav2 subrip ass ssa microdvd sami webvtt mov_text pgssub dvdsub dvbsub; do
    listed decoders "$name" || fail "no $name decoder"
done
for name in libx264 libvpx-vp9 libopus aac gif; do
    listed encoders "$name" || fail "no $name encoder"
done
for name in matroska mov mpegts hls dash avi flv ogg; do
    listed demuxers "$name" || fail "no $name demuxer"
done
for name in file http https tls; do
    ffmpeg -hide_banner -protocols | grep -qx "  $name" || fail "no $name protocol"
done
ffmpeg -hide_banner -hwaccels | grep -qx 'vaapi' || fail "no vaapi hwaccel"
ffmpeg -hide_banner -hwaccels | grep -qx 'drm' || fail "no drm hwaccel"
# NVDEC for mpv's hwdec=auto-copy: FFmpeg loads libcuda and libnvcuvid from the host driver at run time, so nothing links them
ffmpeg -hide_banner -hwaccels | grep -qx 'cuda' || fail "no cuda hwaccel"
ffmpeg -hide_banner -init_hw_device list | grep -q '^[[:space:]]*cuda$' || fail "no cuda hardware device type"
for name in h264 hevc av1 vp9 mpeg2 vc1; do
    strings -a /usr/lib/libavcodec.so | grep -qx "${name}_nvdec" || fail "no ${name}_nvdec hwaccel"
done
for name in h264_cuvid hevc_cuvid av1_cuvid vp9_cuvid; do
    listed decoders "$name" || fail "no $name decoder"
done
! listed encoders h264_nvenc || fail "FFmpeg has NVENC, which clip export does not use"
echo "check-ffmpeg: license, libraries and codecs are as expected"

"$(dirname "$0")/check-tls.sh"
