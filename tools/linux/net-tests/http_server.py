#!/usr/bin/env python3
"""A small HTTP/1.1 server for the Linux net tests: what httpbin.org is to net_win32_dtest, on 127.0.0.1.

    http_server.py --port 18080 [--tls cert.pem key.pem] [--log requests.log] [--seconds 300]

Endpoints (any method unless noted):

  /echo            JSON: method, path, headers, body_len, body (text, first 64 KB), chunked (the request was)
  /headers         the same
  /status/<n>      that status, a short body
  /redirect/<n>    302 to /redirect/<n-1>; /redirect/0 is /echo
  /gzip            a gzipped JSON body, Content-Encoding: gzip
  /delay/<sec>     waits, then 200
  /bytes/<n>       n bytes (byte i is i % 251) with a Content-Length
  /stream/<n>      n bytes, chunked, in 4 KB pieces
  /stall/<n>       sends n/2 bytes, goes silent for 3 s, then the rest
  /port            the client's port: the same number twice is a reused connection
  /cookies/set?a=b sets a cookie; /cookies shows the Cookie header
  /basic-auth/<u>/<p>   200 for those credentials, 401 otherwise
  /nobody          204
"""
import argparse
import gzip
import json
import socketserver
import ssl
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, HTTPServer

LOG = [None]
LOCK = threading.Lock()


def note(line):
    if LOG[0]:
        with LOCK:
            with open(LOG[0], 'a') as f:
                f.write(line + '\n')


PATTERN = bytes(range(251))


def pattern(n, offset=0):
    """Byte i is (i + offset) % 251, built a block at a time."""
    start = offset % 251
    reps = (n + start) // 251 + 2
    return (PATTERN * reps)[start:start + n]


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    server_version = 'dil-test'

    def log_message(self, *a):
        pass

    def read_body(self):
        te = self.headers.get('Transfer-Encoding', '').lower()
        if 'chunked' in te:
            out = b''
            while True:
                size = int(self.rfile.readline().split(b';')[0].strip() or b'0', 16)
                if size == 0:
                    while self.rfile.readline().strip():
                        pass
                    break
                out += self.rfile.read(size)
                self.rfile.readline()
            return out, True
        n = int(self.headers.get('Content-Length', '0') or 0)
        return (self.rfile.read(n) if n else b''), False

    def send(self, status, body=b'', ctype='text/plain', extra=None, head=False, length=None):
        self.send_response(status)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body) if length is None else length))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if not head:
            try:
                self.wfile.write(body)
            except OSError:
                pass

    def handle_any(self):
        body, chunked = self.read_body()
        u = urllib.parse.urlsplit(self.path)
        path = u.path
        head = self.command == 'HEAD'
        note('%s %s' % (self.command, self.path))
        if path in ('/echo', '/headers', '/'):
            doc = {'method': self.command, 'path': self.path, 'headers': {k: v for k, v in self.headers.items()},
                   'body_len': len(body), 'body': body[:65536].decode('utf-8', 'replace'), 'chunked': chunked}
            self.send(200, json.dumps(doc, indent=2).encode(), 'application/json', head=head)
        elif path.startswith('/status/'):
            n = int(path.split('/')[2])
            self.send(n, b'status %d' % n if n not in (204, 304) else b'', head=head)
        elif path.startswith('/redirect/'):
            n = int(path.split('/')[2])
            self.send(302, b'', extra={'Location': '/redirect/%d' % (n - 1) if n > 0 else '/echo'})
        elif path == '/gzip':
            raw = gzip.compress(json.dumps({'gzipped': True}).encode())
            self.send(200, raw, 'application/json', extra={'Content-Encoding': 'gzip'}, head=head)
        elif path.startswith('/delay/'):
            time.sleep(float(path.split('/')[2]))
            self.send(200, b'late', head=head)
        elif path.startswith('/bytes/'):
            n = int(path.split('/')[2])
            self.send(200, pattern(n), 'application/octet-stream', head=head)
        elif path.startswith('/stream/'):
            n = int(path.split('/')[2])
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Transfer-Encoding', 'chunked')
            self.end_headers()
            sent = 0
            while sent < n:
                k = min(4096, n - sent)
                self.wfile.write(b'%x\r\n' % k + pattern(k, sent) + b'\r\n')
                sent += k
            self.wfile.write(b'0\r\n\r\n')
        elif path.startswith('/stall/'):
            n = int(path.split('/')[2])
            data = pattern(n)
            self.send_response(200)
            self.send_header('Content-Length', str(n))
            self.end_headers()
            self.wfile.write(data[: n // 2])
            self.wfile.flush()
            time.sleep(3)
            try:
                self.wfile.write(data[n // 2:])
            except OSError:
                pass
        elif path == '/port':
            self.send(200, str(self.client_address[1]).encode(), head=head)
        elif path == '/cookies/set':
            q = urllib.parse.parse_qsl(u.query)
            self.send_response(302)
            for k, v in q:
                self.send_header('Set-Cookie', '%s=%s; Path=/' % (k, v))
            self.send_header('Location', '/cookies')
            self.send_header('Content-Length', '0')
            self.end_headers()
        elif path == '/cookies':
            self.send(200, json.dumps({'cookies': self.headers.get('Cookie', '')}).encode(), 'application/json',
                      head=head)
        elif path.startswith('/basic-auth/'):
            _, _, user, pw = path.split('/')
            import base64
            want = 'Basic ' + base64.b64encode(('%s:%s' % (user, pw)).encode()).decode()
            if self.headers.get('Authorization') == want:
                self.send(200, b'{"authenticated": true}', 'application/json', head=head)
            else:
                self.send(401, b'', extra={'WWW-Authenticate': 'Basic realm="dil"'})
        elif path == '/nobody':
            self.send(204, b'')
        else:
            self.send(404, b'not found', head=head)

    do_GET = do_POST = do_PUT = do_DELETE = do_PATCH = do_HEAD = do_OPTIONS = handle_any


class Server(socketserver.ThreadingMixIn, HTTPServer):
    daemon_threads = True
    allow_reuse_address = True
    request_queue_size = 64


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', type=int, required=True)
    ap.add_argument('--tls', nargs=2, metavar=('CERT', 'KEY'))
    ap.add_argument('--log')
    ap.add_argument('--seconds', type=int, default=300)
    a = ap.parse_args()
    LOG[0] = a.log
    srv = Server(('127.0.0.1', a.port), Handler)
    if a.tls:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(a.tls[0], a.tls[1])
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    print('ready', flush=True)
    time.sleep(a.seconds)


if __name__ == '__main__':
    sys.exit(main())
