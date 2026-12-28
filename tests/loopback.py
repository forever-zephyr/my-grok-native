"""Exercise the actual HTTP transport with a disposable server on a GitHub runner."""
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import os
import subprocess
import sys
from threading import Thread


class Fixture(BaseHTTPRequestHandler):
    paths = []

    def respond(self, body, mime):
        self.paths.append(self.path)
        assert not self.headers.get('Authorization') and not self.headers.get('Proxy-Authorization')
        self.send_response(200)
        self.send_header('Content-Type', mime)
        self.end_headers()
        self.wfile.write(body.encode())

    def do_GET(self):
        assert self.path == '/v1/models'
        self.respond('{"data":[{"id":"local"}]}', 'application/json')

    def do_POST(self):
        assert self.path == '/v1/chat/completions'
        request = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        assert request['model'] == 'local' and request['stream'] is True
        if request['messages'][-1]['content'] == 'redirect':
            self.paths.append('redirect')
            self.send_response(307)
            self.send_header('Location', 'http://127.0.0.1:8080/unexpected')
            self.end_headers()
            return
        self.respond('data: {"choices":[{"delta":{"content":"你好"},"finish_reason":"stop"}]}\n\n'
                     'data: [DONE]\n\n', 'text/event-stream')


with HTTPServer(('127.0.0.1', 8080), Fixture) as service:
    Thread(target=service.serve_forever, daemon=True).start()
    try:
        subprocess.run([sys.argv[1], '--fixture'], check=True, timeout=25,
                       env=dict(os.environ, http_proxy='http://127.0.0.1:1', no_proxy=''))
        assert Fixture.paths == ['/v1/models', '/v1/chat/completions', '/v1/chat/completions', 'redirect']
    finally:
        service.shutdown()
