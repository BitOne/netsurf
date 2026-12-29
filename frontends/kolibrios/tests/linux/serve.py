"""Small HTTP server for the tests: serve.py PORT DIR

A file NAME.headers next to NAME gives response headers. The query
pipe=status(N) sets the status, sleep=MS delays the answer. {{GET[x]}} and
other templates are left alone. POST and other methods get the same file. Data
sent to /log is added to the file named by LOG.
"""
import http.server, os, re, sys, time, urllib.parse, socketserver
TYPES = {'.html': 'text/html', '.htm': 'text/html', '.png': 'image/png', '.css': 'text/css',
    '.js': 'text/javascript', '.mjs': 'text/javascript', '.txt': 'text/plain', '.xml': 'application/xml', '.svg': 'image/svg+xml',
    '.xhtml': 'application/xhtml+xml', '.xht': 'application/xhtml+xml', '.ttf': 'font/ttf', '.woff': 'font/woff',
    '.gif': 'image/gif', '.jpg': 'image/jpeg', '.json': 'application/json', '.ico': 'image/x-icon', '.wasm': 'application/wasm'}
ROOT = os.path.realpath(sys.argv[2])


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def answer(self):
        parts = urllib.parse.urlsplit(self.path)
        length = int(self.headers.get('Content-Length') or 0)
        data = self.rfile.read(length)
        if parts.path == '/log' and 'LOG' in os.environ:
            open(os.environ['LOG'], 'ab').write(data + b'\n')
        path = os.path.realpath(ROOT + urllib.parse.unquote(parts.path))
        if os.path.isdir(path):
            path += '/index.html'
        status, headers, body = 200, {}, b''
        if path.startswith(ROOT) and os.path.isfile(path):
            body = open(path, 'rb').read()
            headers['Content-Type'] = TYPES.get(os.path.splitext(path)[1], 'text/plain')
            if os.path.isfile(path + '.headers'):
                for line in open(path + '.headers'):
                    if ':' in line:
                        k, v = line.split(':', 1)
                        headers[{'content-type': 'Content-Type'}.get(k.lower(), k)] = v.strip()
        else:
            status, body, headers['Content-Type'] = 404, b'<p>not found', 'text/html'
        query = urllib.parse.unquote(parts.query)
        m = re.search(r'status\((\d+)\)', query)
        if m:
            status = int(m.group(1))
        m = re.search(r'sleep=(\d+)', query)
        if m:
            time.sleep(int(m.group(1)) / 1000)
        self.send_response(status)
        for k, v in headers.items():
            self.send_header(k, v)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(body)

    do_GET = do_POST = do_HEAD = answer

    def log_message(self, *args):
        pass


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


Server(('127.0.0.1', int(sys.argv[1])), Handler).serve_forever()
