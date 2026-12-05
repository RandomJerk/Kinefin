#!/bin/sh
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Checks https against a local server with a CA made for this check, through FFmpeg and, when the path of the mpv binary of the libmpv build is given, through mpv
# mpv opens http(s) with its libcurl stream, and nested HLS and DASH connections too (stream/stream.c, demux/demux_lavf.c): playback and clip export use libcurl's TLS, and FFmpeg's is only the fallback for a URL libcurl does not take
set -eu

fail() { echo "check-tls: $*" >&2; exit 1; }

mpv=${1-}
[ $# -le 1 ] || fail "usage: check-tls.sh [mpv-binary]"
[ -z "$mpv" ] || [ -x "$mpv" ] || fail "$mpv is not an executable"

work=$(mktemp -d)
server=
trap 'if [ -n "$server" ]; then kill "$server" 2>/dev/null; fi; rm -rf "$work"' EXIT
cd "$work"
unset SSL_CERT_FILE SSL_CERT_DIR
ca="-x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -noenc -days 2 -addext basicConstraints=critical,CA:TRUE -addext keyUsage=keyCertSign"
# shellcheck disable=SC2086
openssl req $ca -keyout ca.key -out ca.pem -subj /CN=check-ca 2>/dev/null
# shellcheck disable=SC2086
openssl req $ca -keyout other.key -out other.pem -subj /CN=other-ca 2>/dev/null
openssl req -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -noenc -keyout server.key -out server.csr -subj /CN=localhost 2>/dev/null
# Only DNS:localhost, so the same server reached as 127.0.0.1 is a host-name mismatch
printf 'subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth\n' >server.ext
openssl x509 -req -in server.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out server.pem -days 2 -extfile server.ext 2>/dev/null
mkdir www
ffmpeg -hide_banner -loglevel error -f lavfi -i sine=duration=1 www/tone.wav
cat >serve.py <<'EOF'
import functools
import http.server
import ssl


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain("server.pem", "server.key")
server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory="www"))
server.socket = context.wrap_socket(server.socket, server_side=True)
with open("port", "w") as port:
    port.write(str(server.server_address[1]))
server.serve_forever()
EOF
python3 -I serve.py &
server=$!
for _ in $(seq 50); do [ -s port ] && break; sleep 0.2; done
[ -s port ] || fail "the HTTPS server did not start"
url=https://localhost:$(cat port)/tone.wav
ip_url=https://127.0.0.1:$(cat port)/tone.wav

# The URL comes first, then the options of the tool
fetch() { u=$1; shift; timeout 60 ffmpeg -hide_banner -loglevel error "$@" -i "$u" -f null -; }
play() { u=$1; shift; timeout 60 "$mpv" --no-config --vo=null --ao=null --really-quiet --msg-level=all=error --tls-verify=yes "$@" "$u"; }

fetch "$url" -tls_verify 1 -ca_file ca.pem || fail "FFmpeg: tls_verify with the CA in ca_file did not fetch"
! fetch "$url" -tls_verify 1 2>/dev/null || fail "FFmpeg: tls_verify without a CA fetched a server of an unknown CA"
! fetch "$url" -tls_verify 1 -ca_file other.pem 2>/dev/null || fail "FFmpeg: ca_file of another CA fetched the server"
fetch "$url" -tls_verify 0 || fail "FFmpeg: tls_verify 0 did not fetch"
SSL_CERT_FILE=$work/ca.pem fetch "$url" -tls_verify 1 || fail "FFmpeg: OpenSSL's default verify paths ignore SSL_CERT_FILE"
# Between two fetches that work, so a server that died cannot make the refusal pass
fetch "$url" -tls_verify 1 -ca_file ca.pem || fail "FFmpeg: the fetch before the host-name mismatch failed"
! fetch "$ip_url" -tls_verify 1 -ca_file ca.pem 2>/dev/null || fail "FFmpeg: a certificate for localhost was accepted for 127.0.0.1"
fetch "$url" -tls_verify 1 -ca_file ca.pem || fail "FFmpeg: the fetch after the host-name mismatch failed"
echo "check-tls: FFmpeg's https honours tls_verify, ca_file, SSL_CERT_FILE and the host name"

[ -n "$mpv" ] || exit 0
ldd "$mpv" | grep -q 'libcurl\.so' || fail "mpv does not link libcurl"
play "$url" --tls-ca-file=ca.pem || fail "mpv: tls-ca-file with the CA did not play"
! play "$url" 2>/dev/null || fail "mpv: tls-verify without a CA played a server of an unknown CA"
! play "$url" --tls-ca-file=other.pem 2>/dev/null || fail "mpv: tls-ca-file of another CA played the server"
play "$url" --tls-verify=no || fail "mpv: tls-verify=no did not play"
play "$url" --tls-ca-file=ca.pem || fail "mpv: the play before the host-name mismatch failed"
! play "$ip_url" --tls-ca-file=ca.pem 2>/dev/null || fail "mpv: a certificate for localhost was accepted for 127.0.0.1"
play "$url" --tls-ca-file=ca.pem || fail "mpv: the play after the host-name mismatch failed"
echo "check-tls: mpv's https honours tls-verify, tls-ca-file and the host name"
